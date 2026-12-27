#include <benchmark/benchmark.h>

#include <cstdint>

#include "book/books.hpp"

namespace lobsim::book {
namespace {

// A busy stock: 50 levels a side, 20 orders in each. Everything stays in cache,
// so these are best cases. tools/book_bench measures a real day.
template <typename Books>
struct BusyBook {
    static constexpr OrderId kOrders = 2'000;

    Books books{Capacity{.orders = 100'000, .order_ids = 1'000'000, .far_levels = 1'000}};
    typename Books::Book& book = books.at(1);

    BusyBook() {
        for (OrderId id = 0; id < kOrders; ++id) {
            const bool buy = id % 2 == 0;
            const std::int64_t away = 100 * (1 + static_cast<std::int64_t>(id / 2 % 50));
            book.add(id, buy ? Side::Buy : Side::Sell, Price{1'900'000 + (buy ? -away : away)},
                     1'000'000'000);
        }
    }
};

template <typename Books>
void BM_AddThenDelete(benchmark::State& state) {
    BusyBook<Books> busy;
    OrderId id = busy.kOrders;
    for (auto _ : state) {
        benchmark::DoNotOptimize(busy.book.add(id, Side::Buy, Price{1'899'500}, 100));
        benchmark::DoNotOptimize(busy.book.remove(id));
        id = id + 1 == 1'000'000 ? busy.kOrders : id + 1;
    }
}

template <typename Books>
void BM_ExecutePartially(benchmark::State& state) {
    BusyBook<Books> busy;
    OrderId id = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(busy.book.execute(id, 1));
        id = (id + 7) % busy.kOrders;
    }
}

template <typename Books>
void BM_CancelTheOnlyOrderAtTheBest(benchmark::State& state) {
    BusyBook<Books> busy;
    for (auto _ : state) {
        benchmark::DoNotOptimize(busy.book.add(busy.kOrders, Side::Buy, Price{1'900'000}, 100));
        benchmark::DoNotOptimize(busy.book.remove(busy.kOrders));
        benchmark::DoNotOptimize(busy.book.best_bid());
    }
}

BENCHMARK(BM_AddThenDelete<MapBooks>);
BENCHMARK(BM_AddThenDelete<FastBooks>);
BENCHMARK(BM_ExecutePartially<MapBooks>);
BENCHMARK(BM_ExecutePartially<FastBooks>);
BENCHMARK(BM_CancelTheOnlyOrderAtTheBest<MapBooks>);
BENCHMARK(BM_CancelTheOnlyOrderAtTheBest<FastBooks>);

}  // namespace
}  // namespace lobsim::book
