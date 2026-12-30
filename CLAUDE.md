# CLAUDE.md: pick up where we left off

Read this first in every new session. Then read [MILESTONES.md](MILESTONES.md) for the next checklist and
[docs/PROJECT_BRIEF.md](docs/PROJECT_BRIEF.md) for that milestone's exact tasks.

## What this is
lobsim: a C++20 engine that replays a day of NASDAQ ITCH 5.0, rebuilds every order book, and backtests strategies
with queue-aware fills and latency. A portfolio project for quant developer roles, and a **learning project**: the owner
must be able to defend every line in an interview.

## Status (2026-12-30)
- **M0 to M9 done**, plus a website with a playground. 183 C++ tests pass in release and under ASan + UBSan, 115 Python tests and 51 Java tests. Numbers are in [RESULTS.md](RESULTS.md).
- M3 is commit `07bf6a2`. M1 to M3 are pushed.
- M4 is commit `b21f8ae`, M5 is `d285154`, M6 is `acfd25e`, M7 is `96d5055`. All are pushed. For a new milestone, write "pending" where its hash belongs until it is committed.
- M8 is commit `2f6e580`, pushed.
- M9 is commit `7693ae4`, pushed. `make reproduce` matched every result on 2026-12-30.
- The website (https://amoghprakash2k4.github.io/market-replay-engine/) is `docs/`, served by GitHub Pages from `main`. Its commit: `797bf56`, pushed. The owner has to switch Pages on once.
- **Every milestone is done. Left: the mock interview** (15 questions in INTERVIEW_PREP). Ask one at a time, and after each answer say what a strong answer would add. Start with the owner's 60-second pitch.
- M1 to M3 pass in Linux CI since `355c200`.

## Open, optional
1. The assistant, not measured: the prompt could demand that answers name the fill model and delay, and say that fees below zero are earned. Then run
   all 20 questions again, and publish both scores. Gemini's free tier allows about 7 questions a day.
2. More days of data; a threaded pipeline (parser and books on different threads), measured.
3. The API keys are in `.env` (ignored by git). Never print or read that file.

## How the owner wants to work
- Backend engineer: strong in Java and Spring Boot, basic to intermediate C++, new to trading. Explain each C++ performance idea
  and trading term the first time, in plain words, ideally with a Java comparison and a real example from the data.
- One milestone at a time. Start the next only when the owner says so.
- Never change a test or benchmark just to make it pass. Explain the failure from the data first.
- Measure, don't guess. Every number needs a commit in RESULTS.md. Mark what wasn't measured.
- **Commit or push only when asked.** The GitHub repo is public.
- **Commits have one author, the owner's GitHub account** (set in this repo's git config). No co-author lines and no AI attribution.

## At the end of each milestone
1. Every "done when" check passes, in both builds. Plant a few bugs in a scratch copy and confirm the tests catch them.
2. Update RESULTS.md, MILESTONES.md, DESIGN.md, DEVIATIONS.md, the README status, and the status above.
3. Add a chapter to `docs/EXPLANATION.md`: words first, ideas with real examples and diagrams, tests, results, what it doesn't
   do, then a **code walkthrough** (the real functions, `file:line`, examples worked by hand, diagrams, "what would go wrong if"), then study
   questions with answers. The owner wants the depth of the Raft project's notes. After code changes, check the line numbers. Add questions to `docs/INTERVIEW_PREP.md`, claiming only what's built.
4. Write the prerequisites for the **next** milestone only, using what was learned: source in `docs/sources/prerequisites/M<n>.md`, plus a
   line in `scripts/make_pdfs.mjs`. Give the owner the PDF. The owner wants PDFs, and not files for later milestones in advance.
   Each one is a **full lesson from zero** (what ITCH is, big-endian worked by hand), not a summary; follow M1's depth.
5. Run `make docs` to rebuild the PDFs. Update the subtitles in `scripts/make_pdfs.mjs`.
6. Tell the owner the files added, how they fit together, and 3 interview questions.

## Documents
| File | For |
|---|---|
| `README.md` | Visitors |
| `MILESTONES.md` | Status and checklists |
| `RESULTS.md` | Every measured number, with commit |
| `docs/EXPLANATION.md` | The owner's learning notes, one chapter per milestone |
| `docs/prerequisites/M0..M9.pdf` | What to learn before each milestone, PDFs only; sources in `docs/sources/prerequisites/` |
| `docs/INTERVIEW_PREP.md` | Questions and answers |
| `docs/DESIGN.md`, `docs/DEVIATIONS.md` | Decisions; departures from the plan and limits |
| `docs/PROJECT_BRIEF.md` | The original plan |

PDFs are generated from the Markdown. Edit the `.md`, never the PDF.

## Code map
```
engine/common/   Price, Qty, OrderId, Side, Timestamp
engine/itch/     MappedFile -> Parser (template) -> handler callbacks; decode.hpp, messages.hpp, symbols.hpp
engine/book/     FastOrderBook = PriceLadder + Pool + OrderIndex, sharing BookStorage; OrderBook (simple referee);
                 MapBooks / FastBooks (one book per stock); BookBuilder (all checks, BuildStats)
engine/backtest/ run_backtest = Simulation (clock, delays) -> Exchange (fill rules) -> QueuePosition; Strategy + OrderGateway; one stock
engine/signal/   features: rows every 100 ms from events strictly before; no labels here
assistant/       Spring Boot: Assistant -> BacktestTools (limits, Evidence) -> BacktestApi; NumberCheck; static/index.html
python/api/      FastAPI over research/: app, runs (one folder per run in out/runs), experiments (tables of M6, M7), evaluate (20 questions)
python/          bindings.cpp (trampoline) -> lobsim/ (run, tables) -> research/ (metrics, report, backtest, speed, experiment, reproduce, FINDINGS.md, results/) and research/ml/ (dataset, models, evaluate, study); strategies/ has twins of C++ ones
tools/           itch_stats, replay, book_bench, backtest
playground/      market (made-up ITCH bytes) -> demo (JSON answers) -> web.cpp (WebAssembly) and native.cpp (same answers, for the test)
docs/playground/ the page: app.js draws, engine.js and real_day.js are generated
tests/           mirrors engine/; allocation_test.cpp is its own program (it replaces operator new); python/ is pytest, itch_file.py writes made-up ITCH files; tests/book/reference_book.hpp is the slow referee
bench/           price and full-day parse benchmarks
```

## Commands
```
make test      release build + tests
make asan      debug build + tests under sanitizers (about 85 s)
make bench     benchmarks (full-day parse needs the data file)
make stats     message counts, about 16 s
make replay    rebuild and check every book, about 1 minute; exits non-zero on any violation
make python-test   install the Python module into .venv and test it; needed again after every C++ change
make signal    train the models and trade on them, about 1 minute
make api / make assistant   the two halves of the assistant, one terminal each; make assistant-test needs no model
make reproduce checks every number in the documents, about 20 minutes, nothing else running; make reproduce-exact leaves out the speeds, 3 minutes
make site      compile the page's engine; needs Emscripten's emcc on the PATH. Run it after changing engine/ or playground/
make site-test the page's engine against the normal build; make serve shows the site on port 8080; make site-data rewrites real_day.js
make docs      rebuild the PDFs (Node 22+, Chrome, internet)
```

## Gotchas
- `data/12302019.NASDAQ_ITCH50` (8.25 GB) is git-ignored and slow to download again. Don't delete it.
- Books of different stocks share one id lookup, so every order records its owner. Don't remove that check.
- Don't use `alignas(32)` or more on anything in the far-level map: libc++'s pool then frees in linear time.
- Never run two timings at once, and compare variants in the same session: runs differ by 10 to 20%.
- `NullHandler` callbacks aren't virtual on purpose. Never call through `NullHandler&`.
- `BookBuilder` fully checks a book after every change in debug and every 10,000th in release (`NDEBUG` decides).
- Crossed books during a halt are normal, and `C` trades up to one tick past the displayed price are too. Evidence: EXPLANATION, M2 section 8.
- From-disk speeds measure the SSD, since the file doesn't fit in free memory.
- `steady_clock` on the owner's Mac has 42 ns steps and costs about 24 ns a read.
- If `make asan` fails with `asan_init_is_running`, the Xcode Command Line Tools are older than macOS.
- Linux CI uses GCC 13, which is stricter than Clang. Struct fields need `= x` or `{}` for designated initialisers. To check before pushing, run
  the presets in an ubuntu:24.04 Docker container with `ASAN_OPTIONS=detect_stack_use_after_return=0`.
- Time in a backtest only moves in `Simulation::advance`, which records P&L that is due first.
- What a strategy sees must be delayed too: `open_orders` and `shares_ahead` go through `receive_queue_news`, never straight from `Exchange`.
- `market_maker.cpp` and `strategies/market_maker.py` must stay identical, including the order of floating-point operations.
- The experiment's settings were fixed before seeing profits. Never tune them.
- LightGBM on the Mac needs scikit-learn's OpenMP library: use the make targets, or set `DYLD_FALLBACK_LIBRARY_PATH` as the Makefile does and run
  `.venv/bin/python -m pytest`. `.venv/bin/pytest` goes through /bin/sh, which drops the setting.
- Give LightGBM labels 0, 1, 2: version 4.7 doesn't translate others in `eval_y`, and stops too early.
- `signal_delay_ns` must be at least the data latency. Nothing enforces that.
- `spring.http.clients.*` timeouts also apply to Ollama, so `BacktestApi` sets its own.
- Spring AI runs tools only if the model's options are `ToolCallingChatOptions`. A fake model needs them too.
- Timers stop while the Mac sleeps. Use `caffeinate -i` for long runs.
- `pybind11_add_module` needs NO_EXTRAS: its strip step breaks on the parentheses in this path.
- ASan with Python on the Mac: build with LOBSIM_SANITIZE and LOBSIM_BUILD_PYTHON, then run the framework's own binary (`Python.app/Contents/MacOS/Python`, not the
  venv's) with `DYLD_INSERT_LIBRARIES` set to `libclang_rt.asan_osx_dynamic.dylib`, `PYTHONMALLOC=malloc`, and the venv's site-packages in `PYTHONPATH`.
- clang-format and clang-tidy aren't installed; use a Python venv in a temporary folder. clang-tidy needs
  `-p build/release --extra-arg=-isysroot --extra-arg=$(xcrun --show-sdk-path)`.
- `reproduce.py` looks up table lines in README, RESULTS and FINDINGS. After editing a table there, run its tests.
- clang-tidy on `bench/` needs `-p build/bench`. If a header is missing, its other warnings are false.
- The made-up market's settings match INTC's queues, never profit. After changing them, measure the table in RESULTS, "The playground", again.
- The project path contains spaces and a curly apostrophe. Quote it.
