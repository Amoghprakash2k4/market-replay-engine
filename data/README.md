# data

NASDAQ TotalView-ITCH 5.0 sample files. Everything here except this file is
git-ignored.

`make data` downloads `12302019.NASDAQ_ITCH50.gz` (30 December 2019), checks its
exact size, and unpacks it. Nasdaq lists an MD5 file for it, but that link returned
a 404 in December 2026, so the contents are checked by gzip's own CRC instead.
