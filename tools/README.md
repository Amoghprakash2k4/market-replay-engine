# tools

Command-line programs built on the engine.

- `itch_stats FILE [SYMBOL]`: message counts by type, number of symbols, first and
  last timestamp, and parse speed. `make stats` runs it on the downloaded file.
- `replay FILE [SYMBOL]`: rebuilds every book over the full day, checks every
  message against them, and prints SYMBOL's book (AAPL by default) at 10:00, 12:00
  and 15:00. Exits with an error if anything is wrong. `make replay` runs it.
