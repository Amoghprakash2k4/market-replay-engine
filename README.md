# Market Replay & Backtesting Engine (lobsim)

A C++20 engine that replays a full day of NASDAQ TotalView-ITCH 5.0 data,
rebuilds the order book message by message, and backtests strategies with
queue-position-aware fills and a latency model.

**Status:** Milestone 2 (order book). It rebuilds every book over a full day of 268.7
million messages, and all 5.8 million executions match an order in the book; details
are in `RESULTS.md`. The backtester, Python layer and assistant are not built yet.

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
| `make format`| Format the C++ code (needs clang-format)                     |

If `make asan` fails with `asan_init_is_running` on macOS, the compiler is older
than the operating system supports. Update the Xcode Command Line Tools.

## Layout

| Folder       | Contents                                             |
| ------------ | ---------------------------------------------------- |
| `engine/`    | C++20 core: `common/`, `itch/`, `book/`, `backtest/` |
| `tests/`     | GoogleTest unit and property tests                   |
| `bench/`     | Google Benchmark microbenchmarks                     |
| `tools/`     | Command-line programs, such as `itch_stats`          |
| `python/`    | pybind11 module, strategies and research             |
| `assistant/` | Spring Boot + Spring AI service                      |
| `data/`      | ITCH sample files (git-ignored)                      |
| `RESULTS.md` | Every measured number, with its commit hash          |
