#include "common/price.hpp"

#include <benchmark/benchmark.h>

#include <string_view>

namespace lobsim {
namespace {

// Neither function is on the hot path. These exist to prove the benchmark
// setup works before Milestone 1 adds benchmarks that matter.

// DoNotOptimize stops the compiler from precomputing the input or deleting
// work whose result is unused.
void BM_ParsePrice(benchmark::State& state) {
    std::string_view text = "190.2505";
    for (auto _ : state) {
        benchmark::DoNotOptimize(text);
        benchmark::DoNotOptimize(parse_price(text));
    }
}
BENCHMARK(BM_ParsePrice);

void BM_FormatPrice(benchmark::State& state) {
    Price price{1'902'505};
    for (auto _ : state) {
        benchmark::DoNotOptimize(price);
        benchmark::DoNotOptimize(to_string(price));
    }
}
BENCHMARK(BM_FormatPrice);

}  // namespace
}  // namespace lobsim
