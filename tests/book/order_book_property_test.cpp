#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <random>

#include "book/books.hpp"
#include "reference_book.hpp"

namespace lobsim::book {
namespace {

// Few ids, prices and sizes, so that sequences constantly hit the interesting
// cases: shared levels, emptied levels, exact fills, reused and unknown ids.
class RandomOperations {
public:
    // Odd seeds use widely spread prices, even ones only six neighbouring prices.
    explicit RandomOperations(unsigned seed) : rng_(seed), wide_(seed % 2 == 1) {}

    template <typename Book>
    void step(Book& book, ReferenceBook& reference) {
        const OrderId id = pick(1, 20);
        const Side side = pick(0, 1) == 0 ? Side::Buy : Side::Sell;
        const Price price{pick_price()};
        const Qty qty = pick(0, 10);
        switch (pick(0, 7)) {
            case 0:
            case 1:
            case 2:
                ASSERT_EQ(book.add(id, side, price, qty), reference.add(id, side, price, qty));
                break;
            case 3:
                ASSERT_EQ(book.execute(id, qty), reference.reduce(id, qty));
                break;
            case 4:
                ASSERT_EQ(book.cancel(id, qty), reference.reduce(id, qty));
                break;
            case 5:
                ASSERT_EQ(book.remove(id), reference.remove(id));
                break;
            default: {
                const OrderId new_id = pick(1, 20);
                ASSERT_EQ(book.replace(id, new_id, price, qty),
                          reference.replace(id, new_id, price, qty));
                break;
            }
        }
    }

private:
    unsigned pick(unsigned low, unsigned high) {
        return std::uniform_int_distribution<unsigned>{low, high}(rng_);
    }

    // Aims at the places where the fast book treats prices differently: the tick
    // change at $1, prices between ticks, and jumps past the edge of its window.
    std::int64_t pick_price() {
        if (!wide_) {
            return 100 + pick(0, 5);
        }
        switch (pick(0, 5)) {
            case 0:
                return 9'997 + pick(0, 5);
            case 1:
                return 10'000 + 100 * std::int64_t{pick(0, 3)} + 50;
            case 2:
                return 1'000'000 * std::int64_t{pick(1, 3)};
            case 3:
                return 9'000 + pick(0, 1'000);
            default:
                return 10'000 + 100 * std::int64_t{pick(0, 1'200)};
        }
    }

    std::mt19937 rng_;
    bool wide_;
};

template <typename Book>
void expect_same(const Book& book, const ReferenceBook& reference) {
    constexpr std::size_t kAllLevels = 1'000;
    const auto bids = reference.depth(Side::Buy);
    const auto asks = reference.depth(Side::Sell);
    ASSERT_EQ(book.depth(Side::Buy, kAllLevels), bids);
    ASSERT_EQ(book.depth(Side::Sell, kAllLevels), asks);
    ASSERT_EQ(book.best_bid(), bids.empty() ? std::nullopt : std::optional{bids[0].price});
    ASSERT_EQ(book.best_ask(), asks.empty() ? std::nullopt : std::optional{asks[0].price});
    ASSERT_EQ(book.order_count(), reference.orders().size());
    for (const Order& expected : reference.orders()) {
        const auto order = book.find(expected.id);
        if (!order) {
            FAIL() << "order " << expected.id << " is missing";
        }
        ASSERT_EQ(order->side, expected.side);
        ASSERT_EQ(order->price, expected.price);
        ASSERT_EQ(order->qty, expected.qty);
        // Checking this for every order pins down the exact queue order.
        const std::uint64_t ahead = reference.shares_ahead(expected);
        ASSERT_EQ(book.shares_ahead(expected.id), ahead);
        const Price best = expected.side == Side::Buy ? bids[0].price : asks[0].price;
        ASSERT_EQ(book.is_next_to_trade(expected.id), ahead == 0 && expected.price == best);
    }
    ASSERT_EQ(book.find_corruption(), "");
}

// 100,000 sequences in all, split into parts that ctest runs in parallel.
constexpr unsigned kParts = 10;
constexpr unsigned kSequencesPerPart = 10'000;
constexpr int kStepsPerSequence = 40;

class OrderBookProperty : public testing::TestWithParam<unsigned> {};

template <typename Books>
void check_sequences(unsigned part) {
    for (unsigned i = 0; i < kSequencesPerPart; ++i) {
        const unsigned seed = part * kSequencesPerPart + i;
        Books books;
        auto& book = books.at(1);
        ReferenceBook reference;
        RandomOperations operations{seed};
        for (int step = 0; step < kStepsPerSequence; ++step) {
            operations.step(book, reference);
            expect_same(book, reference);
            if (testing::Test::HasFatalFailure()) {
                FAIL() << "seed " << seed << ", step " << step;
            }
        }
    }
}

TEST_P(OrderBookProperty, SimpleBookMatchesReferenceAfterEveryStep) {
    check_sequences<MapBooks>(GetParam());
}
TEST_P(OrderBookProperty, FastBookMatchesReferenceAfterEveryStep) {
    check_sequences<FastBooks>(GetParam());
}

INSTANTIATE_TEST_SUITE_P(Parts, OrderBookProperty, testing::Range(0U, kParts));

}  // namespace
}  // namespace lobsim::book
