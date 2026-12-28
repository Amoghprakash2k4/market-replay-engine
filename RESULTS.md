# Results

Every benchmark and backtest number, with the commit that produced it.

Machine: Apple M3 Pro, 18 GB memory, macOS 27.2.1, Apple Clang 21, `-O3 -march=native`,
on battery power. Data: `12302019.NASDAQ_ITCH50`, 268,744,780 messages, 8.25 GB.

| Date       | Commit    | What was measured                          | Result                        |
| ---------- | --------- | ------------------------------------------ | ----------------------------- |
| 2026-12-25 | `60b954d` | Parse only, full day, median of 3          | 88.6 M messages/s (3.04 s)    |
| 2026-12-25 | `60b954d` | Parse from disk, full day, median of 3     | 16.1 M messages/s (16.7 s)    |
| 2026-12-26 | `861cd35` | Rebuild and check all books, full day, 1 run | 1.3 M messages/s (204 s)    |
| 2026-12-27 | `07bf6a2` | Simple book, no checks, full day, 1 run    | 1.54 M messages/s (174.6 s)   |
| 2026-12-27 | `07bf6a2` | **Fast book, no checks, full day, median of 3** | **9.8 M messages/s (27.4 s)** |
| 2026-12-27 | `07bf6a2` | Rebuild and check with the fast book, 1 run | 5.1 M messages/s (52.6 s)    |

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

## Order book performance (Milestone 3)

The M3 rows were measured just before the code was committed as `07bf6a2`. All of this section is from 2026-12-27, on battery, with
`build/release/tools/book_bench`. It copies the file into memory with the clock stopped, so the disk isn't timed.
Parsing is included in messages/s but not in the time per message.

### Before and after, full day

| | Simple book (M2) | Fast book (M3) | |
| --- | --- | --- | --- |
| Messages/s | 1.54 M | 9.8 M (runs: 9.5, 9.8, 10.9) | about 6x |
| Mean per message | 631 ns | 103 ns | |
| p50 | 500 ns | 42 ns, one clock step | |
| p99 | 2,416 ns | 834 ns | 2.9x |
| p99.9 | 4,041 ns | 2,291 ns | 1.8x |
| Heap allocations after warm-up | 315,147,829 | **0** | |
| Replay with every check on | 209 s | 52.6 s | 4.0x |

Both books printed the same output for the full day, apart from the replay time: same counts, same AAPL snapshots.
An earlier session with near-identical code gave 8.2 to 8.8 M messages/s, so expect about 10% between sessions.

### One change at a time

First 1.5 GB of the day (51.7 M messages, past the open). Median of 3 throughput runs (2 for the baseline), then one latency run.

![p99 after each change](docs/images/p99_by_change.png)

| Change | M msgs/s | p50 | p99 | p99.9 | Kept | Why it did or didn't help |
| --- | --- | --- | --- | --- | --- | --- |
| M2 book, no checks | 1.7 | 417 | 2,625 | 5,792 | | Profile: about a quarter of the time in `malloc` and `free` |
| Container nodes from a memory pool | 2.7 | 209 | 2,042 | 3,958 | yes | No general allocator per message: 56.5 M allocations became 28 |
| Queue links inside the orders, one shared id table | 2.6 | 208 | 2,208 | 3,875 | yes | **No gain.** Kept only because the later changes refer to orders by slot number |
| Id lookup: open-addressing hash table, ids scattered | 3.6 | 208 | 1,750 | 3,250 | replaced later | One array instead of a node per entry |
| ... ids stored in order | 2.3 | 84 | 4,791 | 47,375 | no | Long runs of taken places that searches must walk |
| ... scattered in groups of 8 | 3.5 | 167 | 1,750 | 2,833 | no | Meant to keep neighbours together; the groups clustered |
| ... scattered in groups of 32 | 2.2 | 250 | 2,292 | 4,167 | no | The same, worse |
| Price levels in an array of 512 ticks | 5.3 | 125 | 1,083 | 2,500 | yes | Arithmetic instead of a tree search. The biggest cut in p99 |
| ... 128 ticks | 4.7 | 166 | 1,459 | 2,583 | no | More levels fall back to the map |
| ... 2,048 ticks | 5.4 | 166 | 1,125 | 4,458 | no | No reliable gain, four times the memory |
| Id lookup: one array place per id | 9.3 | 42 | 917 | 2,125 | yes | No hashing or searching, and orders added together sit together. **Biggest gain; costs 1.2 GB** |
| Levels padded to 32 bytes | 10.3 | 42 | 875 | 1,958 | no | Within noise: 11.1 for the unpadded version in the same session |
| Orders of 40 bytes instead of 32 | 8.9 | 42 | 917 | 2,084 | no | Within noise: runs of 8.8 to 11.1 |
| Memory for far price levels set aside up front | 9.0 | 42 | 1,000 | 2,209 | yes | Not for speed: it removed the last 3 allocations |
| Branch tuning | | | | | not tried | This Mac can't show mispredicted branches, so there was no evidence to act on |

### Single operations, everything in cache

Google Benchmark, median of 5: `make bench`.

| | Simple book | Fast book |
| --- | --- | --- |
| Add an order, then delete it | 51.7 ns | 12.0 ns |
| Execute part of an order | 4.8 ns | 4.4 ns |
| Add and delete the only order at the best price, then read the best | 70.4 ns | 17.3 ns |

### Reading these numbers

- `steady_clock` here moves in steps of about 42 ns and costs about 24 ns to read. A p50 of 42 ns means "one step or less". p99 is
  reliable to about one step.
- There are no cache-miss or branch counts: `perf` needs Linux. Explanations that mention the cache are inferred from timings.
- Runs differ by 10 to 20%, so smaller differences are called noise.
- The first 256 MB, up to just after the open, counts as warm-up for the allocation figure.

## Backtests (Milestone 4)

Measured 2026-12-27 with `build/release/tools/backtest FILE SYMBOL join|cross`. These are simulation results, so they are exact and repeat to
the cent. Commit: pending.

**These strategies are test tools and are meant to lose money.** `join` places a bid for 100 shares at the best bid every 10 seconds from 9:31 to
15:55, waits 5 seconds, cancels what is left, and sells what it got with a market order. `cross` buys 100 shares with a market
order, sells them a minute later, and so on. Fees: a maker earns 0.20 cents a share, a taker pays 0.30.

### Naive against queue-aware: `join`, 2,304 bids per stock, no latency

| Stock | Shares ahead of us on arrival (median) | Naive: bids filled | Queue-aware: bids filled | Naive overstates by |
| --- | --- | --- | --- | --- |
| AAPL | 200 | 52.0% | 45.4% | 1.15x |
| INTC | 1,800 | 21.4% | 17.3% | 1.24x |
| BAC | 12,337 | 14.1% | 10.0% | 1.41x |
| SIRI | 74,295 | 3.9% | 0.3% | 13x |

The longer the queue, the more the naive model overstates. SIRI's queue-aware figure rests on only 7 filled bids.

| Stock | Naive: result per share bought, after fees | Queue-aware |
| --- | --- | --- |
| AAPL | -2.97 cents | -3.68 cents |
| INTC | -0.84 | -1.03 |
| BAC | -0.74 | -1.01 |
| SIRI | -0.18 | -1.10 (7 fills) |

The honest fills are fewer **and** worse: they come mostly when the price is about to fall. The naive *total* is lower for INTC, BAC
and SIRI only because every trade of this strategy loses money and the naive model makes more trades.

### How wrong are the guesses about cancels?

Bids filled completely, `join`. "Exact" uses ITCH's order ids; the others see only level totals.

| Stock | None ahead | **Exact** | Proportional | All ahead |
| --- | --- | --- | --- | --- |
| AAPL | 45.1% | **45.4%** | 45.5% | 46.3% |
| INTC | 17.2% | **17.3%** | 17.4% | 17.9% |
| BAC | 9.9% | **10.0%** | 10.2% | 11.2% |

"Proportional" is within 0.2 points. "All ahead" overstates by up to 1.2 points. Bids here live only 5 seconds; longer ones would see more cancels.

### Other runs, AAPL

| Run | Result |
| --- | --- |
| `cross`, naive / queue-aware | -$505.20 / -$556.05. Walking the book costs $50.85 over 384 orders |
| `join`, 50 us each way | The same as with no latency, to the cent |
| `join`, 1 ms each way | -$3,892.40 against -$3,892.16 |

Latency hardly matters **for this strategy**, because it acts at fixed times and races nobody: only 8 AAPL messages all day fell within 50 us of
its decision times, and none moved the best bid. A strategy that reacts to prices should be affected; M6 will test one.
