.PHONY: build test bench asan data stats replay python python-test docs format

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

python-test: python
	.venv/bin/pytest

docs:
	node scripts/make_pdfs.mjs

format:
	find engine tests bench tools python \( -name '*.hpp' -o -name '*.cpp' \) -exec clang-format -i {} +
	.venv/bin/ruff format python tests/python
