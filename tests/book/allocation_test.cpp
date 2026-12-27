// A separate program, because it replaces operator new for everything in it.
#include "common/allocation_counter.hpp"

#include <gtest/gtest.h>

#include <random>

#include "book/books.hpp"

namespace lobsim::book {
namespace {

// Adds, trades, replaces and deletes near a price that wanders, as in a real
// day, with a few orders far from the market. Returns the number of allocations.
template <typename Book>
std::uint64_t trade(Book& book, std::mt19937& rng, OrderId& next_id, int steps) {
    constexpr OrderId kLive = 500;
    const std::uint64_t before = allocation_count();
    for (int step = 0; step < steps; ++step) {
        const std::int64_t mid = 1'900'000 + 100 * (step / 50 % 2'000);
        const bool buy = rng() % 2 == 0;
        const std::int64_t away = rng() % 50 == 0 ? 500'000 : 100 * (1 + rng() % 20);
        const Price price{buy ? mid - away : mid + away};
        const OrderId id = next_id++;
        book.add(id, buy ? Side::Buy : Side::Sell, price, 100);
        if (id > kLive) {
            const OrderId old = id - kLive;
            if (old % 10 == 0) {
                book.execute(old, 40);
            }
            if (old % 7 == 0) {
                book.replace(old, next_id++, price, 50);
            } else {
                book.remove(old);
            }
        }
    }
    return allocation_count() - before;
}

TEST(Allocations, FastBookMakesNoneAfterWarmUp) {
    FastBooks books{{.orders = 100'000, .order_ids = 1'000'000, .far_levels = 1'000}};
    auto& book = books.at(1);
    std::mt19937 rng{1};
    OrderId next_id = 1;
    trade(book, rng, next_id, 200'000);
    EXPECT_EQ(trade(book, rng, next_id, 200'000), 0U);
}

// Shows that the counter works, and why the fast book exists.
TEST(Allocations, SimpleBookKeepsAllocating) {
    MapBooks books;
    auto& book = books.at(1);
    std::mt19937 rng{1};
    OrderId next_id = 1;
    trade(book, rng, next_id, 1'000);
    EXPECT_GT(trade(book, rng, next_id, 1'000), 1'000U);
}

}  // namespace
}  // namespace lobsim::book
