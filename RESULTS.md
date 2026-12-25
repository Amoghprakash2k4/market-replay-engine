# Results

Every benchmark and backtest number, with the commit that produced it.

Machine: Apple M3 Pro, 18 GB memory, macOS 27.2.1, Apple Clang 21, `-O3 -march=native`,
on battery power. Data: `12302019.NASDAQ_ITCH50`, 268,744,780 messages, 8.25 GB.

| Date       | Commit    | What was measured                          | Result                        |
| ---------- | --------- | ------------------------------------------ | ----------------------------- |
| 2026-12-25 | `60b954d` | Parse only, full day, median of 3          | 88.6 M messages/s (3.04 s)    |
| 2026-12-25 | `60b954d` | Parse from disk, full day, median of 3     | 16.1 M messages/s (16.7 s)    |

"Parse only" copies the day into memory in 256 MB chunks and times just the parser,
which decodes every message; the handler only sums the numeric fields. "From disk"
includes loading the file, which did not fit in free memory, so it mostly measures
the SSD at about 0.5 GB/s. Reproduce both with `make bench`.
