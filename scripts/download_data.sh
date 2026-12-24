#!/usr/bin/env bash
# Downloads one full day of NASDAQ TotalView-ITCH 5.0 data into data/.
# Safe to re-run: resumes partial downloads and skips finished steps.
set -euo pipefail

readonly NAME="12302019.NASDAQ_ITCH50"
readonly URL="https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/${NAME}.gz"
readonly GZ_BYTES=3524013057
# The server can be as slow as 60 KB/s per connection, which would take 16 hours.
readonly PARTS=8
readonly MAX_ATTEMPTS=50

cd "$(dirname "$0")/../data"

size_of() { if [[ -f "$1" ]]; then wc -c < "$1" | tr -d ' '; else echo 0; fi; }

# Fetches bytes [start, end) into a file, continuing from what is already there.
fetch_part() {
    local file="$1" start="$2" end="$3" have attempt
    for ((attempt = 0; attempt < MAX_ATTEMPTS; attempt++)); do
        have="$(size_of "$file")"
        if ((have >= end - start)); then return 0; fi
        if ((attempt > 0)); then sleep 5; fi
        # Not curl --retry: it would restart this range and append bytes twice.
        curl --fail --silent --show-error --location --speed-limit 1000 --speed-time 60 \
            --range "$((start + have))-$((end - 1))" "$URL" >> "$file" || true
    done
    echo "Gave up on $file after $MAX_ATTEMPTS attempts; run this script again to resume." >&2
    return 1
}

if [[ -f "$NAME" ]]; then
    echo "Already have data/$NAME ($(size_of "$NAME") bytes)"
    exit 0
fi

if [[ ! -f "$NAME.gz" ]]; then
    echo "Downloading $GZ_BYTES bytes over $PARTS connections (this can take hours)..."
    # Ctrl-C must stop the background downloads too, or a re-run would have two
    # writers appending to the same part. set -m gives each download its own
    # process group, so the negative PID also kills the curl inside it.
    set -m
    trap 'for pid in $(jobs -p); do kill -- "-$pid" 2>/dev/null || true; done' EXIT
    trap 'exit 130' INT TERM

    pids=()
    files=()
    for ((i = 0; i < PARTS; i++)); do
        files+=("$NAME.gz.part$i")
        fetch_part "$NAME.gz.part$i" $((GZ_BYTES * i / PARTS)) $((GZ_BYTES * (i + 1) / PARTS)) &
        pids+=($!)
    done
    for pid in "${pids[@]}"; do wait "$pid"; done

    cat "${files[@]}" > "$NAME.gz.partial"
    actual="$(size_of "$NAME.gz.partial")"
    if [[ "$actual" != "$GZ_BYTES" ]]; then
        echo "Wrong size: expected $GZ_BYTES bytes, got $actual." >&2
        echo "Delete data/$NAME.gz.part* and run this script again." >&2
        exit 1
    fi
    mv "$NAME.gz.partial" "$NAME.gz"
    rm -f "${files[@]}"
fi

# Decompressed because the parser memory-maps the raw file. gunzip also checks
# the CRC. The temporary name means $NAME only ever exists complete.
echo "Decompressing (about 8 GB)..."
gunzip -c "$NAME.gz" > "$NAME.partial"
mv "$NAME.partial" "$NAME"

echo "Ready: data/$NAME ($(size_of "$NAME") bytes)"
echo "data/$NAME.gz is no longer needed and can be deleted."
