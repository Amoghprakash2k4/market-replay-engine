# Market Replay & Backtesting Engine

[![CI](https://github.com/Amoghprakash2k4/market-replay-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/Amoghprakash2k4/market-replay-engine/actions/workflows/ci.yml)

### [▶ Try it in your browser](https://amoghprakash2k4.github.io/market-replay-engine/playground/)

Place an order in a live book, watch the shares ahead of you, and damage the data feed to see what the engine notices. It's this C++ code, compiled to WebAssembly, on a made-up market. Nothing to install. ([Website](https://amoghprakash2k4.github.io/market-replay-engine/))

**Most backtests fill an order as soon as the price touches it. In a real market it waits behind everyone who got there first.** This C++20 engine replays every message NASDAQ sent on one day, rebuilds the order book of all
8,906 stocks, and knows how many shares were ahead of you.

The same market maker, on the same day, without delay:

| | Fills when the price touches | Fills when the queue allows | Overstated by |
| --- | --- | --- | --- |
| MSFT | **+$485** | **-$232** | $717 ± 138 |
| INTC | **+$606** | **-$38** | $644 ± 102 |

![Profit through the day of the same strategy with both fill rules](docs/images/maker_day.png)

**The simple rule turns a loss into a profit.** It hands you the good fills that others in the queue really got. [The full story](python/research/FINDINGS.md), including where it doesn't fit.

## In numbers

| | |
| --- | --- |
| Messages replayed | 268,744,780, across 8,906 stocks |
| Exchange executions that didn't match the rebuilt books | **0 of 5,822,741** |
| Rebuilding every book | **9.8 M messages/s**, about 6 times the first version |
| Time per message | p50 42 ns or less (one step of the clock), p99 834 ns, p99.9 2,291 ns |
| Heap allocations after warm-up | **0**, down from 315 million |
| Parsing alone | 88.6 M messages/s |
| Random sequences matching a slow reference book after every step | 100,000 |

Apple M3 Pro, 18 GB, on battery, Apple Clang 21, `-O3 -march=native`. Every number has a commit in [RESULTS.md](RESULTS.md), and `make reproduce` makes them again from the raw file.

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

## Quickstart

Needs Git, CMake 3.25+, Ninja and a C++20 compiler. Python parts need 3.12+.

```
git clone https://github.com/Amoghprakash2k4/market-replay-engine.git
cd market-replay-engine
make test              # build and test: no data needed
make python-test       # the same for Python
make data              # one trading day: 3.5 GB to download, 12 GB of disk while unpacking
make serve             # the website and its playground, on http://localhost:8080
make replay            # rebuild and check every book, about a minute
make reproduce-exact   # check every backtest result in the documents, about 3 minutes
```

## Design decisions

| Decision | Why | What it costs |
| --- | --- | --- |
| Prices are integers | 0.1 has no exact binary form, and books look prices up by equality | The mid can lie between two integers, so the book returns twice the mid |
| Price levels in an array of 512 ticks, others in a map | Most activity is near the best price: arithmetic instead of a tree search | Two structures to keep consistent |
| Orders in a pool, found by one array indexed by order id | No allocation or hashing per message. The biggest gain of all | 1.2 GB, and ids must start near zero |
| Parser and books are templates, not virtual | The compiler can inline the handler | The handler is fixed at compile time |
| Cancels use the real order ids | ITCH says which order left, so our queue position isn't a guess | Feeds without order ids need an assumption: three are built in and compared |
| Python strategies can get fewer book updates | Each call from C++ costs about 0.9 µs, and AAPL makes 1.5 million a day | Seeing less changes what a strategy does |

More, with the alternatives that were rejected: [DESIGN.md](docs/DESIGN.md).

## Limitations

- **One quiet trading day**, 30 December 2019, on one US exchange. Other days may differ.
- **Nobody reacts to our orders**, and they use up nobody's shares. Fine for 100 shares, too kind to large orders.
- **Queue positions are very good, not perfect.** 0.18% of executions hit an order that wasn't first in line, and ITCH doesn't say why.
- **Delays are fixed.** Real ones are worst when the market is busy.
- **It's a replay engine**, not a live trading system. One backtest uses one thread.

The full list: [DEVIATIONS.md](docs/DEVIATIONS.md).

## More results

**How much does the simple rule overstate?** Bids for 100 shares at the best price, 2,304 per stock, each left for 5 seconds:

| Stock | Shares already waiting (median) | Filled if touching is enough | Filled when the queue counts |
| --- | --- | --- | --- |
| AAPL | 200 | 52.0% | **45.4%** |
| INTC | 1,800 | 21.4% | **17.3%** |
| BAC | 12,337 | 14.1% | **10.0%** |
| SIRI | 74,295 | 3.9% | **0.3%** |

**Being late costs money too.** A bid that follows AAPL's best price loses $3,380 with no delay, $5,184 at 50 µs and $10,051 at 1 ms: late cancels get filled just when they shouldn't. This is a test strategy, and is meant to lose money.

**Can the next move be predicted?** Yes, but that isn't the same as earning money. Models trained on the morning called the direction of 74% of MSFT's moves in an afternoon they had never seen. Given to the market maker, the prediction didn't improve
profit by more than luck could explain: it's worth about 0.06 cents, and quotes move in whole cents.

**Can a language model explain the results without inventing numbers?** The [assistant](assistant/README.md) must name a source for every number, and code looks each one up. In a first test it got 17 of 20 questions right and gave no answer to 3. The check can't judge
meaning, though: one later answer quoted a profit from naive fills without saying so.

**The book itself.** AAPL at 12:00, as rebuilt by `make replay`:

```
orders   shares        bid | ask          shares orders
     2      200   290.4500 | 290.4900        100      1
     1      100   290.4400 | 290.5000        700      3
     2      200   290.4300 | 290.5100        110      2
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

`python -m research.backtest FILE SYMBOL join|follow OUTPUT` writes a table and [this picture](docs/images/aapl_join_dashboard.png).

## Reading the code

Start with [`reader.hpp`](engine/itch/reader.hpp), then [`order_book.hpp`](engine/book/order_book.hpp), its fast version [`fast_order_book.cpp`](engine/book/fast_order_book.cpp) with [`price_ladder.hpp`](engine/book/price_ladder.hpp), and
[`exchange.cpp`](engine/backtest/exchange.cpp), which decides when our orders fill.

| Folder | Contents |
| --- | --- |
| `engine/` | C++20 core: `common/`, `itch/`, `book/`, `backtest/`, `signal/` |
| `tests/` | GoogleTest unit and property tests, and the Python tests |
| `bench/`, `tools/` | Microbenchmarks, and command-line programs such as `replay` |
| `python/` | pybind11 module, strategies, metrics, experiments and the HTTP API |
| `assistant/` | Spring Boot + Spring AI service that answers questions about the results |

| Document | Read it for |
| --- | --- |
| [FINDINGS.md](python/research/FINDINGS.md) | The two experiments: fill rules, and predicting the price |
| [RESULTS.md](RESULTS.md) | Every measured number, with its commit, including changes that didn't help |
| [DESIGN.md](docs/DESIGN.md), [DEVIATIONS.md](docs/DEVIATIONS.md) | Why it's built this way; known limits |
| [EXPLANATION.pdf](EXPLANATION.pdf) ([source](docs/EXPLANATION.md)) | How everything works, from scratch, with a walk through the code |
| [Prerequisites](docs/prerequisites) | What to know before each part, for readers new to trading or C++ |
| [INTERVIEW_PREP.pdf](INTERVIEW_PREP.pdf) ([source](docs/INTERVIEW_PREP.md)) | Questions and answers about the project |
| [MILESTONES.md](MILESTONES.md) | What each stage had to prove |

## All commands

| Command | What it does |
| --- | --- |
| `make test` / `make asan` | Tests with the optimised build / under ASan + UBSan |
| `make python-test` / `make assistant-test` | Python tests / Java tests (Java 21+ and Maven, no model needed) |
| `make bench` | Benchmarks. Parsing the full day needs the data |
| `make stats` / `make replay` | Message counts / rebuild and check every book |
| `make reproduce` | Every result and speed in the documents, about 20 minutes |
| `make signal` | Train the models and trade on them, about a minute |
| `make api`, `make assistant` | The two halves of the [assistant](assistant/README.md) |
| `make docs` | Rebuild the PDFs (Node 22+, Chrome and internet) |
| `make format` | Format the code (needs clang-format) |

If `make asan` fails with `asan_init_is_running` on macOS, the compiler is older than the system supports: update the Xcode Command Line Tools.
