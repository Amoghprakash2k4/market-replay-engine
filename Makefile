.PHONY: build test bench asan data stats replay docs format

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

docs:
	node scripts/make_pdfs.mjs

format:
	find engine tests bench tools \( -name '*.hpp' -o -name '*.cpp' \) -exec clang-format -i {} +
