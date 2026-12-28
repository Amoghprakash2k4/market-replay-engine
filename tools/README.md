# tools

Command-line programs built on the engine.

- `backtest FILE SYMBOL join|cross [LATENCY_US] [OUTPUT_DIRECTORY]`: runs a trivial strategy
  once per fill model and compares them. With a directory, writes each run's orders, acks,
  fills and P&L as CSV.
- `itch_stats FILE [SYMBOL]`: message counts by type, number of symbols, first and
  last timestamp, and parse speed. `make stats` runs it on the downloaded file.
- `book_bench FILE map|fast throughput|latency [MEGABYTES]`: times the simple or the fast
  book without checks, on the whole day or its first megabytes, and counts allocations.
- `replay FILE [SYMBOL] [fast|map]`: rebuilds every book over the full day, checks every
  message against them, and prints SYMBOL's book (AAPL by default) at 10:00, 12:00
  and 15:00. Exits with an error if anything is wrong. `make replay` runs it.
