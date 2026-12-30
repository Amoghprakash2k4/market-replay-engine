.PHONY: build test bench asan data stats replay python python-test signal reproduce reproduce-exact api assistant assistant-test assistant-eval site site-test site-data serve docs format

build:
	cmake --preset release
	cmake --build --preset release

test: build
	ctest --preset release

asan:
	cmake --preset debug
	cmake --build --preset debug
	ASAN_OPTIONS=detect_stack_use_after_return=1 ctest --preset debug

bench:
	cmake --preset bench
	cmake --build --preset bench
	./build/bench/bench/lobsim_bench

data:
	./scripts/download_data.sh

stats: build
	./build/release/tools/itch_stats data/12302019.NASDAQ_ITCH50

replay: build
	./build/release/tools/replay data/12302019.NASDAQ_ITCH50

# Needs Python 3.12 or newer. Run it again after changing C++ code; Python code is used as it is.
python:
	test -d .venv || python3 -m venv .venv
	.venv/bin/pip install -e '.[dev]'

# LightGBM needs an OpenMP library, which macOS lacks. scikit-learn brings one along. Only
# for programs started directly: macOS drops the setting on the way through /bin/sh.
OPENMP = DYLD_FALLBACK_LIBRARY_PATH="$$(ls -d .venv/lib/python3*/site-packages/sklearn/.dylibs 2>/dev/null)"

python-test: python
	$(OPENMP) .venv/bin/python -m pytest

# The Milestone 7 study.
signal: python
	$(OPENMP) .venv/bin/python -m research.ml.study data/12302019.NASDAQ_ITCH50 out/signal

# Checks every number in the documents against the raw file. The second skips the speeds.
reproduce: build python
	cmake --preset bench
	cmake --build --preset bench
	$(OPENMP) .venv/bin/python -m research.reproduce data/12302019.NASDAQ_ITCH50 out/reproduce

reproduce-exact: build python
	$(OPENMP) .venv/bin/python -m research.reproduce data/12302019.NASDAQ_ITCH50 out/reproduce --exact-only

# The Milestone 8 assistant: `make api` in one terminal, `make assistant` in another. The second
# needs the keys in .env. See assistant/README.md.
api: python
	LOBSIM_DATA=data/12302019.NASDAQ_ITCH50 .venv/bin/python -m uvicorn --factory api.app:create_app --port 8000

assistant:
	cd assistant && mvn -q spring-boot:run

assistant-test:
	cd assistant && mvn -B test

# With both running. Costs what 20 questions cost. The pause is for free limits per minute.
PAUSE = 30
assistant-eval:
	.venv/bin/python -m api.evaluate out/assistant --pause $(PAUSE)

# The website's engine: C++ compiled to WebAssembly. Needs Emscripten (emcc) on the PATH.
site:
	emcmake cmake -S . -B build/site -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/site --target engine
	cp build/site/playground/engine.js docs/playground/engine.js

# The published engine must give the same answers as the normal build. Needs only Node.
site-test: build
	node tests/playground/same_answers.mjs docs/playground/engine.js build/release/playground/playground_native

# The recorded results on the website, from the raw file.
site-data: python
	.venv/bin/python -m research.site_data data/12302019.NASDAQ_ITCH50 docs/playground/real_day.js

serve:
	python3 -m http.server 8080 --bind 127.0.0.1 --directory docs

docs:
	node scripts/make_pdfs.mjs

format:
	find engine tests bench tools python playground \( -name '*.hpp' -o -name '*.cpp' \) -exec clang-format -i {} +
	.venv/bin/ruff format python tests/python
