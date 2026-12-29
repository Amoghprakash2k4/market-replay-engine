# Market Replay & Backtesting Engine (lobsim)

A C++20 engine that replays a full day of NASDAQ TotalView-ITCH 5.0 data,
rebuilds the order book message by message, and backtests strategies with
queue-position-aware fills and a latency model.

**The question behind it:** most backtests assume an order fills as soon as the price touches it. In a real market it waits
behind everyone who got there first. Rebuilding the exact book makes it possible to know who was ahead, and to measure how much the
simple assumption overstates profit.

**Status:** Milestones 0 to 8 of 9 are done: the parser, the order book, making it fast, the backtester, Python strategies with reports, the market maker experiment, and the ML signal. An
assistant answers questions about them. Polishing is left. See [MILESTONES.md](MILESTONES.md).

## The main finding

The same market maker, on the same day, without delay. Only the rule for fills differs:

| | Fills when the price touches | Fills when the queue allows | Overstated by |
| --- | --- | --- | --- |
| MSFT | **+$485** | **-$232** | $717 ± 138 |
| INTC | **+$606** | **-$38** | $644 ± 102 |

**A profit becomes a loss.** The queue takes away the good fills and leaves the bad ones. Per share, the simple model looks better in all 40 comparisons across 5 stocks, 2 strategies and 4 delays. It's one day of data, and not every total goes
the same way: [FINDINGS.md](python/research/FINDINGS.md) has the full story, including where it doesn't fit.

![Profit after fees by stock, strategy, fill model and delay](docs/images/maker_profit.png)

**Can the next move be predicted?** Yes, but that isn't the same as earning money. Models trained on the morning called the direction of 74% of MSFT's moves in an afternoon they had never seen. Given to the market maker, the prediction didn't improve profit by
more than luck could explain: it's worth about 0.06 cents, and quotes move in whole cents. LightGBM was no clear improvement on logistic regression.

**Can a language model explain the results without inventing numbers?** The [assistant](assistant/README.md) must name a source for every number, and code looks each one up. In a first test it got 17 of 20 questions right and gave no answer to 3. All 70 listed figures
were real. The check can't judge meaning, though: one answer quoted a profit from naive fills without saying so.

## Results so far

One full trading day, 30 December 2019, on an Apple M3 Pro. Method and commits: [RESULTS.md](RESULTS.md).

| | |
| --- | --- |
| Messages replayed | 268,744,780, across 8,906 stocks |
| Exchange executions that didn't match the rebuilt books | **0 of 5,822,741** |
| Random sequences matching a slow reference book after every step | 100,000 |
| Parsing alone | 88.6 M messages/s |
| Rebuilding every book | **9.8 M messages/s**, about 6 times the first version |
| Slowest 1% of messages take longer than | 834 ns, down from 2,416 ns |
| Heap allocations after warm-up | 0, down from 315 million |

Every change that led there, including those that didn't help, is in [RESULTS.md](RESULTS.md).

**How much does the simple assumption overstate?** Bids for 100 shares at the best price, 2,304 per stock, each left for 5 seconds:

| Stock | Shares already waiting (median) | Filled if touching is enough | Filled when the queue counts |
| --- | --- | --- | --- |
| AAPL | 200 | 52.0% | **45.4%** |
| INTC | 1,800 | 21.4% | **17.3%** |
| BAC | 12,337 | 14.1% | **10.0%** |
| SIRI | 74,295 | 3.9% | **0.3%** |

The honest fills are also worse ones: AAPL lost 3.68 cents per share against 2.97, because waiting orders fill most easily when the price is about to move against them.

**Being late costs money too.** A bid that follows AAPL's best price loses $3,380 with no delay, $5,184 at 50 µs and $10,051 at 1 ms: late cancels get filled just when they shouldn't.

These are simple test strategies, and are meant to lose money. What matters is the difference between the rows.

AAPL's book at 12:00, as rebuilt by `make replay`:

```
orders   shares        bid | ask          shares orders
     2      200   290.4500 | 290.4900        100      1
     1      100   290.4400 | 290.5000        700      3
     2      200   290.4300 | 290.5100        110      2
```

## How it works

```mermaid
flowchart LR
    F[("ITCH file<br/>8.25 GB")] --> P["Parser<br/>memory-mapped,<br/>no copying"]
    P --> B["BookBuilder<br/>one book per stock,<br/>checks every message"]
    B --> O["FastOrderBook<br/>array of price levels,<br/>FIFO queues, no allocation"]
    P --> T["Backtester<br/>queue position, latency, fees"]
    T <--> Y["Python strategies<br/>and reports"]
    Y --> M["Market maker<br/>experiment"]
    M --> S["ML signal"]
    S --> Z["Assistant<br/>checks its own numbers"]
```

## A strategy in Python

```python
import lobsim
from lobsim import SECOND, Side, Strategy, at


class BuyOnce(Strategy):
    def on_start(self, gateway, book):
        self.gateway, self.book = gateway, book
        gateway.set_timer(at("10:00"))

    def on_timer(self, now):
        self.gateway.send_limit(Side.BUY, self.book.best_bid, 100)

    def on_fill(self, fill):
        print(f"bought {fill.qty} after {(fill.time - at('10:00')) / SECOND:.3f} s")


day = lobsim.Day("data/12302019.NASDAQ_ITCH50", "AAPL")
result = lobsim.run(day, BuyOnce(), lobsim.Config(order_latency_ns=50_000))
print(result.orders)
```

`python -m research.backtest FILE SYMBOL join|follow OUTPUT` writes a table and this picture. The bottom chart shows how far the price moves after each fill:

![Report for a simple strategy on AAPL](docs/images/aapl_join_dashboard.png)

## Documents

| Document | Read it for |
| --- | --- |
| [EXPLANATION.pdf](EXPLANATION.pdf) ([source](docs/EXPLANATION.md)) | How everything works, from scratch, with real examples |
| [Prerequisites](docs/prerequisites) | A short PDF to read before each milestone, added as the project reaches it |
| [FINDINGS.md](python/research/FINDINGS.md) | How much a simple backtest overstates a market maker, and whether predicting the price helps |
| [DESIGN.md](docs/DESIGN.md) | Why it's built this way, and what was rejected |
| [DEVIATIONS.md](docs/DEVIATIONS.md) | Known limits and departures from the plan |
| [MILESTONES.md](MILESTONES.md) | What each stage had to prove, and what's next |
| [INTERVIEW_PREP.pdf](INTERVIEW_PREP.pdf) ([source](docs/INTERVIEW_PREP.md)) | Questions and answers about the project |

To read the code, start with [`reader.hpp`](engine/itch/reader.hpp), then [`order_book.hpp`](engine/book/order_book.hpp), its fast version
[`fast_order_book.cpp`](engine/book/fast_order_book.cpp) with [`price_ladder.hpp`](engine/book/price_ladder.hpp), and
[`book_builder.cpp`](engine/book/book_builder.cpp).

## Quickstart

Needs CMake 3.25+, Ninja, Git and a C++20 compiler. The first build downloads
GoogleTest and Google Benchmark.

| Command      | What it does                                                 |
| ------------ | ------------------------------------------------------------ |
| `make build` | Release build: `-O3 -march=native`, with debug symbols       |
| `make test`  | Release build, then unit tests                               |
| `make asan`  | Debug build, then unit tests under ASan + UBSan              |
| `make bench` | Build and run the benchmarks                                 |
| `make data`  | Download one trading day into `data/` (3.5 GB, 8 GB unpacked) |
| `make stats` | Print message counts for the downloaded day                   |
| `make replay`| Rebuild and check every order book for the downloaded day     |
| `make python`| Create `.venv` and install the Python module (3.12+)         |
| `make python-test` | The same, then the Python tests                        |
| `make signal` | Train the models and trade on them, about a minute (needs the day) |
| `make api`, `make assistant` | Ask questions about the results: see [assistant/](assistant/README.md) |
| `make assistant-test` | The assistant's tests (needs Java 21+ and Maven, no model) |
| `make docs`  | Rebuild the PDFs (needs Node 22+, Chrome and internet)       |
| `make format`| Format the C++ code (needs clang-format)                     |

If `make asan` fails with `asan_init_is_running` on macOS, the compiler is older
than the operating system supports. Update the Xcode Command Line Tools.

## Layout

| Folder       | Contents                                             |
| ------------ | ---------------------------------------------------- |
| `engine/`    | C++20 core: `common/`, `itch/`, `book/`, `backtest/`, `signal/` |
| `tests/`     | GoogleTest unit and property tests                   |
| `bench/`     | Google Benchmark microbenchmarks                     |
| `tools/`     | Command-line programs, such as `itch_stats`          |
| `python/`    | pybind11 module, strategies, metrics, reports and the HTTP API |
| `assistant/` | Spring Boot + Spring AI service that answers questions about the results |
| `data/`      | ITCH sample files (git-ignored)                      |
| `docs/`      | Learning notes, design, prerequisites, interview prep |
| `RESULTS.md` | Every measured number, with its commit hash          |
