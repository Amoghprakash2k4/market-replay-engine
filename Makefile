.PHONY: build test bench asan data format

build:
	cmake --preset release
	cmake --build --preset release

test: build
	ctest --preset release

asan:
	cmake --preset debug
	cmake --build --preset debug
	ctest --preset debug

bench:
	cmake --preset bench
	cmake --build --preset bench
	./build/bench/bench/lobsim_bench

data:
	./scripts/download_data.sh

format:
	find engine tests bench \( -name '*.hpp' -o -name '*.cpp' \) -exec clang-format -i {} +
