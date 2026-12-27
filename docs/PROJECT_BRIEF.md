# Project brief

The original plan, kept here so work can continue without the PDF. The wording of each task is unchanged; where later
decisions differ, [DEVIATIONS](DEVIATIONS.md) says so. Progress is in [MILESTONES](../MILESTONES.md).

## Goal

A C++ engine that replays a full day of real NASDAQ order data, rebuilds the order book message by message, and backtests
trading strategies with realistic fills. The headline result is the gap between naive and realistic fills for the same strategy.

## How to work

1. One milestone at a time. Don't start the next until every "done when" check passes.
2. Commit after each milestone. Record every number in RESULTS.md with its commit hash.
3. Never change a benchmark or a test just to make it pass. If a number looks too good, it's probably a bug.

## Context and code rules

```text
I am building "lobsim", a portfolio project for quant developer roles: a C++20
engine that replays NASDAQ TotalView-ITCH 5.0 data, rebuilds full-depth order
books, and backtests strategies with queue-position-aware fills and a latency
model. A Python layer (pybind11) runs strategies, metrics and ML signals. A
Spring Boot + Spring AI service answers questions about backtest results.
About me: backend engineer, strong in Java/Spring Boot and distributed systems
(I built a Raft KV store with fault injection). My C++ is basic-to-intermediate
and I am new to market microstructure, so explain C++ performance ideas and
trading concepts the first time you use them.
Repo layout:
- engine/      C++20 core: itch/, book/, backtest/, common/  (CMake, Ninja)
- tests/       GoogleTest unit + property tests
- bench/       Google Benchmark microbenchmarks
- python/      pybind11 module "lobsim", strategies/, research/ notebooks
- assistant/   Spring Boot 3 + Spring AI service (Java 21, Maven)
- data/        ITCH sample files (git-ignored) + download script
- RESULTS.md   every benchmark and backtest result with its commit hash
Rules for your code:
- Correctness first, then speed. Every optimisation needs a benchmark showing
  before/after, and tests must still pass.
- Prices are integers (ITCH uses 4 implied decimals). No floating point for
  prices or quantities in the engine.
- No heap allocation on the hot path after warm-up, from Milestone 3 onwards.
- Clear names, small files, comments explaining WHY, not what.
- Build with -Wall -Wextra -Werror; run tests under AddressSanitizer and
  UndefinedBehaviorSanitizer in a debug build.
- At the end of each milestone, list the files you created and explain how
  they fit together, then list 3 questions an interviewer might ask about it.
```

## Milestone 0: Repo and build setup (1–2 days)

**Goal:** a C++ project that builds, tests and benchmarks with one command each, on Linux (or WSL2 on Windows; perf needs Linux).

```text
Milestone 0: set up the repo skeleton.
1. Create the folder layout from the context block with a short README in each.
2. Top-level CMakeLists.txt for C++20 with presets: debug (with ASan + UBSan),
   release (-O3 -march=native, -g for profiling), and bench.
3. Fetch GoogleTest and Google Benchmark with CMake FetchContent.
4. engine/common/: a Price type (int64 with 4 implied decimals), Qty (uint32),
   OrderId (uint64), Side enum, a Timestamp (nanoseconds since midnight),
   with unit tests for price formatting and parsing.
5. scripts/download_data.sh: downloads one NASDAQ TotalView-ITCH 5.0 sample
   file into data/ and verifies its size; data/ is git-ignored.
6. Makefile shortcuts: make build, make test, make bench, make asan.
7. GitHub Actions: build debug + release, run tests under ASan/UBSan.
8. Add .clang-format and .clang-tidy with sensible defaults.
Explain what each sanitizer catches and why prices must be integers.
```

**Done when:** make test passes, CI is green, and the sample ITCH file (several GB) is downloaded locally.

## Milestone 1: ITCH 5.0 parser (week 1)

**Goal:** read the full day’s binary file and turn every message into a typed C++ struct, quickly and without errors.

```text
Milestone 1: an ITCH 5.0 parser. First explain the file format: message
framing (2-byte length prefix), big-endian integers, 6-byte timestamps, and
what each message type means for an order book.
1. engine/itch/messages.hpp: plain structs for message types
   S (system event), R (stock directory), A and F (add order), E and C
   (executed, C with price), X (partial cancel), D (delete), U (replace),
   P (non-cross trade). Decode big-endian fields explicitly; no
   reinterpret_cast of packed structs (explain why that's unsafe).
2. engine/itch/reader.hpp: memory-map the file (mmap) and iterate messages
   without copying. A visitor/callback interface:
   parser.run(handler) calls handler.on_add(...), on_execute(...), etc.
   Use templates (static dispatch), not virtual functions, and explain why.
3. A stock-locate -> symbol map from R messages, and a filter to process
   one symbol or all symbols.
4. tools/itch_stats: prints message counts by type, number of symbols,
   first/last timestamp, and total parse time + messages/second.
5. Tests: hand-built byte buffers for every message type (encode, then
   decode, compare fields); a truncated-file test; a test that the parser
   never reads past the end of the buffer.
6. Benchmark: parse-only throughput over the full file, reported in
   messages/second, 3 runs, median.
Explain mmap vs read(), and static vs dynamic dispatch.
```

**Done when:** itch_stats processes the full file with counts that make sense (hundreds of millions of messages), all tests pass under ASan, and the parse rate is recorded in RESULTS.md .

## Milestone 2: Order book and validation (week 2–3)

**Goal:** a correct, full-depth order book for every stock, proven against the exchange’s own data. Write the simple version first; speed comes in Milestone 3.

```text
Milestone 2: the order book. Explain price-time priority and how each ITCH
message changes the book before writing code.
1. engine/book/order_book.hpp: a full-depth book for ONE symbol.
   - Price levels per side, each holding a FIFO queue of orders.
   - An OrderId -> Order lookup so execute/cancel/delete are O(1).
   - Operations: add, execute(qty), cancel(qty), delete, replace (= delete +
     add with a new id, losing queue priority; explain why).
   - Queries: best bid/ask, spread, mid, depth at N levels, total size at a
     price, an order's position in its queue (shares ahead of it).
   Start with std::map for price levels; we optimise in Milestone 3.
2. engine/book/book_builder.hpp: an ITCH handler that routes messages to
   one book per stock locate.
3. Validation:
   - Invariant checks after every message in debug builds: book never
     crossed, no negative quantities, every order in the lookup is in a
     queue and vice versa.
   - Execution check: for every E/C message, the executed order must exist
     with enough size, at the expected price.
   - Snapshot check: print top-5 levels for AAPL at 10:00, 12:00 and 15:00 and
     check they look sane (tight spread, sensible sizes).
4. Property test: generate random sequences of add/execute/cancel/delete,
   apply them to the book and to a slow, obviously-correct reference book
   (e.g. a vector of all orders); compare after every step.
5. tools/replay: rebuild books for all symbols over the full day; print
   messages/s and the number of invariant violations (must be 0).
Explain why replace loses queue priority, and what the property test proves.
```

**Done when:** a full-day replay finishes with 0 invariant violations and 0 failed execution checks, and the property test passes 100,000 random sequences. 

**Interview point:** “Every execution in a full day of real data matched an order in my book” is a strong, checkable claim.

## Milestone 3: Performance engineering (week 4)

**Goal:** make the book fast and measure every change. The method matters more than the final number: profile, change one thing, measure again.

```text
Milestone 3: optimise the order book. Explain CPU caches, cache misses and
why heap allocation hurts latency before changing any code.
1. Baseline first: Google Benchmark for add/execute/cancel on a realistic
   book, plus the full-day replay. Record messages/s and per-message latency
   p50/p99/p99.9 (use rdtsc or steady_clock around each message handler,
   store samples in a pre-allocated array, compute percentiles after).
   Run perf stat (cache-misses, branch-misses, instructions per cycle) and
   perf record to find hot spots. Write it all to RESULTS.md.
2. Then apply ONE change at a time, re-run tests + benchmarks after each,
   and add a row to RESULTS.md (change, msgs/s, p50, p99, p99.9, why):
   a. Order objects from a pre-allocated pool (free list), no new/delete.
   b. Replace std::unordered_map for OrderId lookup with an open-addressing
      hash map (or a flat array if ids are dense enough - check the data).
   c. Price levels: replace std::map with an array indexed by price offset
      around the current mid (with a fallback for far-away prices), and
      keep the best bid/ask index cached.
   d. Intrusive doubly linked list for each level's FIFO queue.
   e. Struct layout: hot fields first, check sizeof and alignment, avoid
      false sharing.
   f. Remove branches in the hot path where a profile shows mispredictions.
3. Keep the Milestone 2 std::map book as a reference; the property test
   must compare the fast book against it.
4. A chart (Python, matplotlib) of p99 latency after each change.
For each change, explain why it helped or didn't. If a change makes no
difference, keep the result in RESULTS.md and revert the code.
```

**Done when:** the full-day replay is several times faster than the Milestone 2 baseline, the property test still passes, there are no allocations after warm-up (check with a counting allocator or heaptrack ), and RESULTS.md has a row for every change. 

**Interview point:** be ready to explain the one change that helped most and the one that surprised you.

## Milestone 4: Backtester with queue-aware fills (week 5–6)

**Goal:** an event-driven simulator where a strategy’s orders join the real queue and fill only when the market would really have filled them. This is the core idea of the project.

```text
Milestone 4: the backtester. Explain event-driven backtesting, look-ahead
bias, queue position and latency before writing code.
1. engine/backtest/: a Simulator that replays ITCH for one symbol and calls
   a Strategy interface:
   on_book_update(const BookView&, Timestamp), on_trade(...),
   on_fill(...), on_order_ack(...), on_timer(...).
   Strategies act through an OrderGateway: send_limit, send_market, cancel.
   The strategy only ever sees state up to the current event time.
2. Latency model: an order sent at time t reaches the simulated exchange at
   t + order_latency, and acks/fills reach the strategy after
   t + response_latency. Both configurable (e.g. 0, 10 us, 50 us, 200 us).
   Market data also reaches the strategy with a configurable delay.
3. Fill models, selectable per run:
   a. NAIVE: a limit order fills fully as soon as the market price touches
      it; market orders fill at the best price with no impact.
   b. QUEUE_AWARE: a limit order joins the BACK of its price level with
      shares_ahead = total size at that level on arrival. shares_ahead goes
      down when orders ahead execute (E/C at that price) and, as an option,
      when orders ahead are cancelled (configurable assumption: all cancels
      are ahead of us / proportional / none). The order fills only once
      shares_ahead reaches 0 and further executions happen at that price.
      Market orders walk the book level by level.
   Simulated orders never change the replayed book (state this assumption;
   explain when it breaks: large orders).
4. Fees: maker rebate and taker fee per share, configurable.
5. Output per run: every order, ack, fill (price, qty, time, maker/taker,
   shares_ahead at entry), and position + P&L over time, written as
   Parquet or CSV.
6. Tests: hand-made scenarios with known answers, e.g. an order behind 500
   shares fills only after 500 shares trade; a cancelled order never fills;
   with 50 us latency an order can't react to an event 10 us later.
   A look-ahead test: a strategy that tries to read the next event must fail.
7. Two trivial strategies to test with: "join best bid, sell after N
   seconds" and "cross the spread every minute".
Explain how each fill model can be wrong and which direction it biases P&L.
```

**Done when:** all scenario tests pass, and the same trivial strategy gives clearly different fill rates under NAIVE and QUEUE_AWARE, with the reason visible in the fill logs.

## Milestone 5: Python bindings and metrics (week 7)

**Goal:** researchers write strategies in Python while the engine runs in C++, and every run produces a standard report.

```text
Milestone 5: pybind11 bindings and a metrics report. Explain how pybind11
works, what the GIL is, and the cost of calling Python from C++ per event.
1. python/lobsim module (pybind11, built with scikit-build-core so
   `pip install -e .` works):
   - Simulator config: symbol, date file, fill model, latencies, fees.
   - A Python Strategy base class whose methods C++ calls
     (on_book_update, on_fill, on_timer).
   - BookView exposed read-only: best bid/ask, depth arrays as zero-copy
     NumPy views, my orders and their shares_ahead.
   - run() returns fills, orders and a P&L series as pandas DataFrames.
2. Speed options: let a strategy subscribe to a sampling interval (e.g.
   every 1 ms of market time) instead of every event, and measure the
   events/s with a Python strategy vs the same strategy written in C++.
   Record both in RESULTS.md.
3. python/research/metrics.py: total P&L (gross, fees, net), Sharpe
   (from 1-minute P&L, annualised, with the formula written down), max
   drawdown, number of trades, fill rate, maker/taker split, average
   inventory, time-weighted inventory, and mark-outs: average price
   move against us 100 ms, 1 s and 10 s after each fill.
4. python/research/report.py: one function that saves a PNG dashboard
   (P&L curve, inventory, mark-out curve) and a markdown summary table.
5. Tests: metrics on tiny hand-made fill sets with known answers; the
   Python strategy and an identical C++ strategy give identical fills.
Explain what a mark-out tells you and why Sharpe from one day is weak evidence.
```

**Done when:** pip install -e . works, a 20-line Python strategy runs on a full symbol-day, and the report shows P&L, inventory and mark-outs.

## Milestone 6: Market maker: naive vs realistic fills (week 8)

**Goal:** the project’s headline result. Run one market-making strategy under naive and queue- aware fills at several latencies, and show how much the naive backtest overstates profit.

```text
Milestone 6: an Avellaneda-Stoikov market maker and the main experiment.
Explain the model's intuition first: reservation price shifts away from
the mid as inventory grows; the spread widens with volatility and risk
aversion. Skip the full derivation, but show the two formulas and what
each term does.
1. python/strategies/avellaneda_stoikov.py (and a C++ twin for speed):
   - Estimate volatility from recent mid-price changes (rolling window).
   - Reservation price r = mid - q * gamma * sigma^2 * (T - t), where q is
     inventory; optimal half-spread from the model. Round quotes to the
     tick size; never cross the spread.
   - Inventory limits: stop quoting the side that would increase a large
     position; flatten before the close.
   - Re-quote only when the target price moves by >= 1 tick (explain why:
     cancelling loses queue position).
   - Parameters: gamma, order size, max inventory, requote threshold.
2. A baseline: "always quote at best bid and best ask, size 100".
3. The experiment grid, for 3-5 liquid symbols on the full day:
   fill model {NAIVE, QUEUE_AWARE} x latency {0, 10 us, 50 us, 200 us}
   x strategy {baseline, A-S}. Run in parallel processes.
4. research/experiment.py writes a results table (net P&L, Sharpe, fill
   rate, mark-outs, max inventory) and charts:
   - Net P&L by fill model and latency (grouped bars).
   - Mark-out curves for NAIVE vs QUEUE_AWARE fills.
5. A short write-up, research/FINDINGS.md: how much NAIVE overstates P&L,
   which effect is bigger (queue position or latency), why mark-outs are
   worse under realistic fills (adverse selection), and the limits of the
   study (one day, simulated orders don't move the market, cancel
   assumptions).
Don't tune parameters to make the strategy look profitable. If it loses
under realistic fills, that IS the finding; explain why.
```

**Done when:** FINDINGS.md states the naive-vs-realistic P&L gap with numbers and a clear explanation, backed by the charts. 

**Interview point:** a strategy that “makes money” in a naive backtest and loses with realistic fills is more convincing than a profitable one. It shows you know why backtests lie.

## Milestone 7: ML signal from order book features (week 9)

**Goal:** predict short-term mid-price moves from order book features, then test whether the signal improves the market maker’s P&L after fees on data it never saw.

```text
Milestone 7: an ML signal. Explain order book imbalance and order flow
imbalance (OFI) first, then why random train/test splits are wrong for
time series.
1. Feature extraction in C++ (fast), exported as Parquet, sampled every
   100 ms of market time per symbol:
   - book imbalance at levels 1, 3, 5: (bid_size - ask_size) / total
   - OFI over the last 100 ms, 500 ms, 1 s (Cont-Kukanov-Stoikov definition)
   - spread in ticks, mid-price returns over the last 1 s and 10 s
   - signed trade volume over the last 1 s, realised volatility
   - time of day
   Each feature must use ONLY data up to its timestamp. Add a test that
   shuffles future data and checks features don't change.
2. Label: sign of the mid-price change over the next 500 ms
   (up / down / no change), and the size of the move.
3. python/research/ml/: walk-forward validation. Train on the morning,
   test on the afternoon; if I have more than one day of data, train on
   earlier days and test on later days. Add a gap between train and test
   so overlapping labels can't leak.
4. Models: a naive baseline (always predict "no change"), logistic
   regression on standardised features, then LightGBM. Report accuracy,
   log loss, and accuracy on the moves big enough to trade (> 1 tick).
   Feature importance for LightGBM; coefficients for logistic regression.
5. Use the signal in the market maker: shift the reservation price by
   k * predicted move (k configurable). Re-run the Milestone 6 experiment
   on the TEST period only, queue-aware fills, 50 us latency:
   no signal vs logistic vs LightGBM. Compare net P&L, mark-outs, fill rate.
6. Add the results to FINDINGS.md, including the honest case: if LightGBM
   is no better than logistic regression, or the signal doesn't survive
   fees, say so and explain why.
Explain what leakage would look like in this setup and how each guard
prevents it.
```

**Done when:** you have out-of-sample results for 3 models, a P&L comparison with and without the signal, and a clear explanation of what leakage would look like here.

## Milestone 8: Spring AI research assistant (week 10)

**Goal:** a researcher asks questions in plain English (“compare naive and queue-aware fills for AAPL at 50 µs”) and gets answers built only from real backtest results. This sits off the hot path and never touches the engine’s speed.

```text
Milestone 8: a Spring AI assistant over the backtester. I know Spring Boot
well but I'm new to Spring AI, so explain ChatClient, tool calling and
structured output as you use them.
1. A thin Python API (FastAPI) in python/api/ that wraps the engine:
   POST /backtests (config -> run id, runs async), GET /backtests/{id}
   (status + summary metrics), GET /backtests/{id}/fills?from&to,
   GET /backtests/{id}/pnl?resolution, GET /experiments/{name}
   (the Milestone 6/7 result tables). Read-only except starting runs.
2. assistant/: Spring Boot 3, Java 21, Spring AI.
   - Configure the chat model so the provider is a property
     (Gemini, OpenAI, Anthropic or a local Ollama model).
   - Tools as @Tool methods calling the Python API with RestClient:
     run_backtest(symbol, fill_model, latency_us, strategy, params),
     get_summary(run_id), get_fills(run_id, from, to),
     get_pnl(run_id, resolution), compare_runs(run_ids),
     get_experiment(name).
   - A system prompt: you are a quant research assistant; every number in
     an answer must come from a tool result in this conversation; say
     "I don't have that data" otherwise; never give trading advice.
   - Structured output: answers return a Java record AnswerWithEvidence
     (answer text, list of figures each with its source tool + run id).
   - Guardrails: max 8 tool calls per question, a cap on backtests started
     per question, timeouts on every call.
3. A small REST endpoint POST /ask and a minimal web page to chat.
4. Verification: after the model answers, check in Java that every
   number in AnswerWithEvidence appears in the tool results; flag any
   that don't.
5. Evaluation: 20 questions with known answers from FINDINGS.md
   (e.g. "how much did naive fills overstate A-S P&L for MSFT at 50 us?").
   Report how many it answered correctly and how many numbers failed
   verification.
6. Optional: expose the same tools as an MCP server with Spring AI's MCP
   support so Claude Desktop can use them.
Explain how Spring AI's tool calling maps to the agent loop I built by hand
in my AI On-Call Copilot project, and what the framework hides.
```

**Done when:** asking “why did the market maker lose money at 200 µs?” returns an answer that cites real runs and figures, and the 20-question evaluation is recorded in RESULTS.md .

## Milestone 9: README, resume and interview prep (week 11)

**Goal:** a recruiter gets the point in 60 seconds, an engineer can reproduce your numbers, and you can defend every design choice.

```text
Milestone 9: polish for quant developer applications.
1. README.md: one-paragraph pitch; architecture diagram (Mermaid); the
   headline result first (naive vs queue-aware P&L chart); performance
   table (msgs/s, p50/p99/p99.9) with machine specs; quickstart from a
   clean machine; a "Design decisions" section (integer prices, pools,
   array price levels, static dispatch, cancel assumptions, why Python
   strategies are sampled); a "Limitations" section (one day, no market
   impact, cancel-position assumption, US data only).
2. Reproducibility: one script reproduces every number in RESULTS.md and
   FINDINGS.md from the raw ITCH file.
3. Remove dead code; tests, sanitizers and clang-tidy clean.
4. Act as a quant firm interviewer. Ask me 15 questions about this project,
   from C++ (memory pools, cache misses, why not std::map) to
   microstructure (queue priority, adverse selection, why replace loses
   priority) to research (look-ahead bias, leakage, Sharpe on one day).
   After each of my answers, tell me what a strong answer would add.
```
