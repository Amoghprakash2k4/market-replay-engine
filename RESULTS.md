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
| 2026-12-30 | `7693ae4` | `make reproduce`: everything again         | [Same results](#everything-again-milestone-9) |
| 2026-12-30 | pending   | The website's playground                   | [Made-up market, damaged feeds](#the-playground) |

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
| Corrupt books, in 32,306 full checks                              | 0              |
| Orders left in any book at the end of the day                     | 0              |

Three things to know when reading these:

- Books were crossed after 8,649 messages while a stock was halted, or in the
  auction that restarted it (the slowest cleared in 1.2 ms). That is normal: orders
  are accepted but not matched during a halt.
- 10,565 executions (0.18% of `E` messages) hit an order at the best price that was
  not first in its queue, mostly just after the open. ITCH doesn't say why. Queue
  position in the backtester is therefore a very good model, not a perfect one.
- The commit above made 32,297 full checks. Since Milestone 3, the 9 stocks that are announced
  but never used have an empty book, which is checked too.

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

## Everything again (Milestone 9)

Measured 2026-12-30, just before commit `7693ae4`. `make reproduce`: 20 minutes, with the builds, on battery. Results are checked, speeds only shown.

**Results: identical.** All 8 recorded result files, value by value, and 96 of 96 lines of the tables in README, RESULTS and FINDINGS. The first attempt found 88 of 96:
three values were off by one in the last digit in the documents, one was outdated, and four lines were ties that the script rounded differently. [The details](docs/EXPLANATION.md#m9-3).

| Speed | Recorded | Again |
| --- | --- | --- |
| Parse only, median of 3 | 88.6 M messages/s | 87.6 |
| Parse from disk, median of 3 | 16.1 M messages/s | 17.7 |
| Fast book, median of 3 | 9.8 M messages/s | 10.4 |
| Simple book, 1 run | 1.54 M messages/s | 1.66 |
| Fast book: mean / p50 / p99 / p99.9 | 103 / 42 / 834 / 2,291 ns | 107 / 42 / 875 / 2,250 ns |
| Simple book: mean / p50 / p99 / p99.9 | 631 / 500 / 2,416 / 4,041 ns | 655 / 500 / 2,500 / 4,250 ns |
| Allocations after warm-up, fast / simple | 0 / 315,147,829 | the same |
| Replay with every check, fast / simple book | 52.6 / 209 s | 49.7 / 187.7 s |
| `follow` in C++ / Python, all updates | 1.386 / 2.707 s | 1.360 / 2.563 s |

Not repeated: the speeds of M3's intermediate versions, which were never committed one by one; the assistant's questions; and two one-off counts (the slowest auction, 1.2 ms, and the 8 messages near `join`'s decisions).

## Assistant (Milestone 8)

Measured 2026-12-29. Commit: `2f6e580`. `make assistant-eval`: 20 questions with known answers, main model `gemini-helium`, backup `qwen/qwen3.8-27b` on Groq, both on free tiers.

| First full run | |
| --- | --- |
| Right | **17 of 20** (Gemini 5 of 5, Qwen 12 of 12) |
| No answer | 3: free quotas used up (Gemini 20 requests a day, Groq 7,000 input tokens a minute) |
| Listed figures found in the tool results | 70 of 70 |
| Numbers in the text that the check couldn't explain | 15, in 9 answers: 1 real mistake, 10 correct but not listed, 4 false alarms |
| Tool calls, tokens, time | 30, 129,127, 332 s without pauses |

"Right" means that the expected numbers are there and the text contains the expected words. Read by hand, two of the 17 have a wrong side remark: a mark-out 100 times too large (flagged), and rebates called fees (not flagged).

**The three without an answer, asked again** after fixing the false alarms and refusing tables of more than 30 rows: 2 right, 1 wrong. The wrong one, about Tesla, reported a naive-fill profit of $336.70 without saying so; queue-aware without delay, it's -$897.10. The question was also badly made, since it expected "no data". It's corrected for later runs.

- An earlier attempt was stopped after 3 questions, 1 right: Gemini was overloaded, and the backup then, `openai/gpt-oss-120b`, failed every question it got.
- The fixes came after the first run, so the committed version has not been measured on all 20.
- Language models change. This is a measurement of one day. [All answers](python/research/results/assistant).

## ML signal (Milestone 7)

Measured 2026-12-29. Commit: `96d5055`. `make signal`. Models learn from 9:36 to 12:59 and are tested from 13:00 to 15:55, 105,000 moments per stock. Discussion: [FINDINGS.md](python/research/FINDINGS.md), Part 2. All tables: [results/signal](python/research/results/signal).

Log loss on the test, lower is better. The error is one standard error, from 1-minute averages.

| Stock | Baseline | Logistic | LightGBM | Logistic better than baseline by | LightGBM better than logistic by |
| --- | --- | --- | --- | --- | --- |
| AAPL | 0.9953 | 0.9183 | 0.9154 | 0.0770 ± 0.0036 | 0.0029 ± 0.0014 |
| MSFT | 0.5882 | 0.4770 | 0.4710 | 0.1112 ± 0.0039 | 0.0060 ± 0.0010 |
| INTC | 0.1526 | 0.1214 | 0.1275 | 0.0312 ± 0.0011 | -0.0060 ± 0.0009 |
| BAC | 0.0786 | 0.0605 | 0.0651 | 0.0182 ± 0.0011 | -0.0047 ± 0.0009 |
| SIRI | 0.0036 | 0.0043 | 0.0063 | -0.0007 ± 0.0003 | -0.0020 ± 0.0020 |

Accuracy, and the share of real moves whose direction was right:

| Stock | Accuracy: baseline | Logistic | LightGBM | Direction: logistic | LightGBM | Moves over 1 tick | Direction there: logistic | LightGBM |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| AAPL | 61.3% | 61.3% | 60.5% | 60.0% | 60.5% | 13,837 | 60.1% | 62.3% |
| MSFT | 85.3% | 85.3% | 85.3% | 74.2% | 74.3% | 786 | 73.2% | 74.8% |
| INTC | 97.5% | 97.5% | 97.5% | 87.2% | 87.3% | 59 | 62.7% | 67.8% |
| BAC | 98.8% | 98.8% | 98.8% | 94.2% | 94.7% | 23 | 65.2% | 73.9% |
| SIRI | 99.97% | 99.96% | 99.8% | 35 moves only | | 0 | | |

Market maker on the test afternoon, queue-aware, 50 us, strength 1. Dollars after fees. Gains are against no signal.

| Stock | No signal | Logistic | Gain | LightGBM | Gain | True future (cheating) |
| --- | --- | --- | --- | --- | --- | --- |
| AAPL | -693.03 | -652.87 | +40.16 ± 125 | -468.25 | +224.79 ± 148 | +1,208.68 |
| MSFT | -247.23 | -204.71 | +42.52 ± 64 | -207.86 | +39.37 ± 59 | +536.53 |
| INTC | -209.41 | -154.16 | +55.25 ± 31 | -151.42 | +57.99 ± 31 | -4.28 |
| BAC | -44.90 | -86.70 | -41.80 ± 23 | -74.90 | -30.00 ± 21 | -29.44 |
| SIRI | -11.30 | -8.90 | +2.40 ± 4 | -11.20 | +0.10 ± 1 | -2.40 |

Fill rate and mark-out after 10 ms (cents per share, waiting orders), no signal / logistic / LightGBM:

| Stock | Fill rate | Mark-out |
| --- | --- | --- |
| AAPL | 3.7% / 3.2% / 2.7% | -0.51 / -0.51 / -0.52 |
| MSFT | 23.9% / 23.0% / 21.7% | -0.27 / -0.29 / -0.28 |
| INTC | 52.2% / 49.6% / 49.3% | -0.33 / -0.32 / -0.33 |
| BAC | 53.5% / 46.7% / 46.6% | -0.31 / -0.26 / -0.27 |

Not measured: how long a prediction takes to compute, and any other day.

## Market maker experiment (Milestone 6)

Measured 2026-12-28. Commit: `acfd25e`. `python -m research.experiment FILE OUTPUT`: 80 runs, repeatable to the cent. Settings and discussion: [FINDINGS.md](python/research/FINDINGS.md). All runs: [runs.csv](python/research/results/runs.csv).

Profit after fees, in dollars. The error is one standard error of the difference, from its 1-minute changes, assuming independent minutes.

| Stock | Strategy | Delay | Naive | Queue-aware | Naive minus queue-aware |
| --- | --- | --- | --- | --- | --- |
| AAPL | best price | 0 | -12,777.50 | -2,744.82 | -10,032.68 ± 1,219 |
| AAPL | model | 0 | -2,025.20 | -847.48 | -1,177.72 ± 216 |
| MSFT | best price | 0 | +267.80 | -700.42 | +968.22 ± 343 |
| MSFT | model | 0 | +485.40 | -231.81 | +717.21 ± 138 |
| MSFT | model | 10 us | +279.00 | -395.95 | +674.95 ± 139 |
| INTC | best price | 0 | +439.30 | -241.03 | +680.33 ± 183 |
| INTC | model | 0 | +605.50 | -38.23 | +643.73 ± 102 |
| INTC | model | 10 us | +253.00 | -279.56 | +532.57 ± 82 |
| INTC | model | 200 us | -550.20 | -611.46 | +61.26 ± 63 |
| BAC | model | 0 | +45.50 | +6.84 | +38.66 ± 44 |
| SIRI | model | 0 | +6.70 | -3.52 | +10.22 ± 19 |

Per share, naive looks better in 40 of 40 pairs. So do its mark-outs at once, after 10 ms and after 1 s. AAPL's totals go the other way because the naive model trades 5 times as many shares, each at a loss.

With other settings at 10 us (gamma four times smaller or larger, moving at 1 or 2 cents): queue-aware loses in 30 of 30, naive overstates in 24 of 24 outside AAPL.

## Python (Milestone 5)

Measured 2026-12-28. Commit: `d285154`.

### Speed of a Python strategy: AAPL, 1,519,364 events

`python -m research.speed data/12302019.NASDAQ_ITCH50 AAPL --repeat 7`. Median of 7 runs, taken in turns, loading not included.

| Strategy | Book updates | Calls | Seconds | Range | Events/s |
| --- | --- | --- | --- | --- | --- |
| None | all | | 0.388 | 0.376-0.419 | 3.92 M |
| `follow`, C++ | all | 1,512,179 | 1.386 | 1.361-1.504 | 1.10 M |
| `follow`, Python | all | 1,512,179 | 2.707 | 2.630-2.764 | 0.56 M |
| Sum 10 levels per side, Python | all | 1,512,179 | 5.031 | 4.772-5.420 | 0.30 M |
| `follow`, C++ | at most every 1 ms | 603,356 | 1.195 | 1.185-1.370 | 1.27 M |
| `follow`, Python | at most every 1 ms | 603,356 | 1.882 | 1.807-2.059 | 0.81 M |
| Sum 10 levels per side, Python | at most every 1 ms | 603,356 | 2.228 | 2.188-2.520 | 0.68 M |
| Sum 10 levels per side, Python | at most every 100 ms | 168,206 | 0.960 | 0.897-1.053 | 1.58 M |

Python adds about 0.9 us per call to `follow`. Sampling also changes what the strategy does, so compare rows with the same interval.

The same run checks that Python and C++ give identical tables: `join` and `follow`, with no delay and with 50 us.

### Latency: `follow`, queue-aware, after fees

`follow` keeps a bid for 100 shares at the best bid from 9:31 to 15:55, moves it when the price moves, and sells what it buys at once. Meant to lose money.
The delay applies to each leg: data, orders and answers.

| Stock | No delay | 50 us | 1 ms | Fill rate by shares: none / 50 us / 1 ms |
| --- | --- | --- | --- | --- |
| AAPL | -$3,379.82 | -$5,183.95 | -$10,051.25 | 4.0% / 5.1% / 9.2% |
| INTC | -$1,017.25 | -$1,469.41 | -$1,840.88 | 30.8% / 40.2% / 46.3% |
| BAC | -$452.61 | -$542.25 | -$711.79 | 38.7% / 45.2% / 50.0% |
| SIRI | -$17.35 | -$24.72 | -$34.20 | 46.6% / 56.1% / 66.1% (about 100 orders) |

### Mark-outs of filled bids: `join`, no delay

Cents per share the mid moved in our favour, before fees.

| Stock | Fill model | At once | 10 ms | 1 s | 10 s |
| --- | --- | --- | --- | --- | --- |
| AAPL | naive | +0.47 | -0.55 | -1.20 | -1.22 |
| AAPL | queue-aware | **-0.39** | -1.10 | -1.73 | -1.69 |
| INTC | naive | +0.29 | -0.14 | -0.21 | -0.30 |
| INTC | queue-aware | **-0.14** | -0.42 | -0.44 | -0.47 |
| BAC | naive | +0.30 | -0.04 | -0.12 | -0.15 |
| BAC | queue-aware | **-0.13** | -0.40 | -0.44 | -0.38 |

SIRI is left out: 7 queue-aware fills are too few. Everywhere else the naive model starts ahead and the queue-aware one starts behind.

## Backtests (Milestone 4)

Measured 2026-12-27 with `build/release/tools/backtest FILE SYMBOL join|cross`. These are simulation results, so they are exact and repeat to
the cent. Commit: `b21f8ae`.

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

## The playground

Measured 2026-12-30, just before the commit marked "pending" above.

### Is the made-up market like a real one?

100-share bids at the best price, every 10 seconds from 9:31 to 15:59, each kept for 5 seconds. Intel's real day against 5 made-up days
(seeds 2 to 6; the settings were chosen on seed 1). "Still ahead" comes from bids every 40 seconds that were left waiting.

| | INTC, real day | Made up |
| --- | --- | --- |
| Shares ahead on joining, median | 1,800 | 1,300 to 1,500 |
| Of those, still ahead after 5 s / 10 s / 30 s | 77% / 62% / 39% | 68% / 58% / 38% |
| Filled, naive / queue-aware | 21.6% / 17.4% | 23.6% / 17.1% |
| Mark-out at once, naive / queue-aware | +0.30 / -0.14 cents | +0.20 / -0.31 cents |
| Mark-out after 1 s, naive / queue-aware | -0.21 / -0.44 cents | -0.19 / -0.50 cents |

**Where it isn't:** prices flicker about three times as often. After a fill, real prices react within 10 ms; the made-up ones take about a second. And the market maker of
Milestone 6 earns **more** with queue-aware fills here, in 20 of 20 made-up hours (mean +$652 against +$278). On the real day it was the other way round.
So the playground shows queues and fills, and the real day is used for profit.

### One damaged message among about 24,000

200 made-up feeds for each kind of damage, seeds 1 to 200.

| Damage | Noticed |
| --- | --- |
| None | 0 of 200 (no false alarms) |
| Feed cut off | 200 of 200 |
| Message sent twice | 199 of 200 |
| Buy and sell swapped | 196 of 200 |
| Message lost | 147 of 200 |
| Price changed by 10 cents | 105 of 200 |
| One bit flipped | 102 of 200 |
| Number of shares changed by 100 | 12 of 200 |

What gets through leaves a book that could exist. No check on a single feed can notice that. Real systems compare two copies of the feed and count sequence numbers.

### WebAssembly

The browser build and the normal build gave the same text in 124 of 124 answers (`make site-test`).
Rebuilding a book in headless Chrome: about 34 M messages/s, best of 7. **Not comparable with the 9.8 M above:** one stock with about 60 orders fits in the processor's cache, 8,906 stocks don't.
