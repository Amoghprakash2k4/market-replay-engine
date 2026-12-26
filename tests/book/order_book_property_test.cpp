#include <gtest/gtest.h>

#include <cstddef>
#include <random>

#include "book/order_book.hpp"
#include "reference_book.hpp"

namespace lobsim::book {
namespace {

// Few ids, prices and sizes, so that sequences constantly hit the interesting
// cases: shared levels, emptied levels, exact fills, reused and unknown ids.
class RandomOperations {
public:
    explicit RandomOperations(unsigned seed) : rng_(seed) {}

    void step(OrderBook& book, ReferenceBook& reference) {
        const OrderId id = pick(1, 20);
        const Side side = pick(0, 1) == 0 ? Side::Buy : Side::Sell;
        const Price price{100 + static_cast<std::int64_t>(pick(0, 5))};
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

    std::mt19937 rng_;
};

void expect_same(const OrderBook& book, const ReferenceBook& reference) {
    constexpr std::size_t kAllLevels = 1'000;
    const auto bids = reference.depth(Side::Buy);
    const auto asks = reference.depth(Side::Sell);
    ASSERT_EQ(book.depth(Side::Buy, kAllLevels), bids);
    ASSERT_EQ(book.depth(Side::Sell, kAllLevels), asks);
    ASSERT_EQ(book.best_bid(), bids.empty() ? std::nullopt : std::optional{bids[0].price});
    ASSERT_EQ(book.best_ask(), asks.empty() ? std::nullopt : std::optional{asks[0].price});
    ASSERT_EQ(book.order_count(), reference.orders().size());
    for (const Order& expected : reference.orders()) {
        const Order* const order = book.find(expected.id);
        ASSERT_NE(order, nullptr);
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

TEST_P(OrderBookProperty, MatchesReferenceBookAfterEveryStep) {
    for (unsigned i = 0; i < kSequencesPerPart; ++i) {
        const unsigned seed = GetParam() * kSequencesPerPart + i;
        OrderBook book;
        ReferenceBook reference;
        RandomOperations operations{seed};
        for (int step = 0; step < kStepsPerSequence; ++step) {
            operations.step(book, reference);
            expect_same(book, reference);
            if (HasFatalFailure()) {
                FAIL() << "seed " << seed << ", step " << step;
            }
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Parts, OrderBookProperty, testing::Range(0U, kParts));

}  // namespace
}  // namespace lobsim::book
