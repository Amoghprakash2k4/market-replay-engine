# Results

Every benchmark and backtest number, with the commit that produced it.

Machine: Apple M3 Pro, 18 GB memory, macOS 27.2.1, Apple Clang 21, `-O3 -march=native`,
on battery power. Data: `12302019.NASDAQ_ITCH50`, 268,744,780 messages, 8.25 GB.

| Date       | Commit    | What was measured                          | Result                        |
| ---------- | --------- | ------------------------------------------ | ----------------------------- |
| 2026-12-25 | `60b954d` | Parse only, full day, median of 3          | 88.6 M messages/s (3.04 s)    |
| 2026-12-25 | `60b954d` | Parse from disk, full day, median of 3     | 16.1 M messages/s (16.7 s)    |
| 2026-12-26 | `861cd35` | Rebuild and check all books, full day, 1 run | 1.3 M messages/s (204 s)    |

"Parse only" copies the day into memory in 256 MB chunks and times just the parser,
which decodes every message; the handler only sums the numeric fields. "From disk"
includes loading the file, which did not fit in free memory, so it mostly measures
the SSD at about 0.5 GB/s. Reproduce both with `make bench`.

## Order book validation (`861cd35`, `make replay`)

| Check over the full day                                           | Result         |
| ----------------------------------------------------------------- | -------------- |
| Executions with no matching order, too few shares, or a bad price | 0 of 5,822,741 |
| Cancels, deletes, replaces and adds the book refused              | 0              |
| Books crossed during normal trading                               | 0              |
| Corrupt books, in 32,297 full checks                              | 0              |
| Orders left in any book at the end of the day                     | 0              |

Two things to know when reading these:

- Books were crossed after 8,649 messages while a stock was halted, or in the
  auction that restarted it (the slowest cleared in 1.2 ms). That is normal: orders
  are accepted but not matched during a halt.
- 10,565 executions (0.18% of `E` messages) hit an order at the best price that was
  not first in its queue, mostly just after the open. ITCH doesn't say why. Queue
  position in the backtester is therefore a very good model, not a perfect one.

"Bad price" means more than one tick worse than displayed. One tick is allowed because
95,739 of the 99,917 `C` messages trade within a cent past the displayed price, which
fits orders that Nasdaq displays a tick away from the price they accept.
