.PHONY: build test bench asan data stats replay python python-test signal docs format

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

docs:
	node scripts/make_pdfs.mjs

format:
	find engine tests bench tools python \( -name '*.hpp' -o -name '*.cpp' \) -exec clang-format -i {} +
	.venv/bin/ruff format python tests/python
