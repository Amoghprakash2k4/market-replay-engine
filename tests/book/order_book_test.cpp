#include "book/order_book.hpp"

#include <gtest/gtest.h>

#include "book/books.hpp"

namespace lobsim::book {
namespace {

constexpr Price kBid{1'900'000};
constexpr Price kAsk{1'900'100};

// Every test runs on the simple book and on the fast one.
template <typename Books>
class OrderBookTest : public testing::Test {
protected:
    Books books;
    typename Books::Book& book = books.at(1);
};
using AllBooks = testing::Types<MapBooks, FastBooks>;
TYPED_TEST_SUITE(OrderBookTest, AllBooks);

TYPED_TEST(OrderBookTest, EmptyBookHasNoPrices) {
    const auto& book = this->book;
    EXPECT_EQ(book.best_bid(), std::nullopt);
    EXPECT_EQ(book.best_ask(), std::nullopt);
    EXPECT_EQ(book.spread(), std::nullopt);
    EXPECT_EQ(book.twice_mid(), std::nullopt);
    EXPECT_TRUE(book.depth(Side::Buy, 5).empty());
    EXPECT_FALSE(book.is_crossed());
}

TYPED_TEST(OrderBookTest, BestPricesAreHighestBidAndLowestAsk) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid - Price{100}, 10);
    book.add(2, Side::Buy, kBid, 10);
    book.add(3, Side::Sell, kAsk + Price{100}, 10);
    book.add(4, Side::Sell, kAsk, 10);
    EXPECT_EQ(book.best_bid(), kBid);
    EXPECT_EQ(book.best_ask(), kAsk);
    EXPECT_EQ(book.spread(), Price{100});
    EXPECT_EQ(book.twice_mid(), Price{3'800'100});
}

TYPED_TEST(OrderBookTest, DepthIsBestFirstAndLimited) {
    auto& book = this->book;
    book.add(1, Side::Buy, Price{100}, 10);
    book.add(2, Side::Buy, Price{300}, 20);
    book.add(3, Side::Buy, Price{200}, 30);
    book.add(4, Side::Buy, Price{300}, 5);
    const std::vector<LevelSummary> expected{{Price{300}, 25, 2}, {Price{200}, 30, 1}};
    EXPECT_EQ(book.depth(Side::Buy, 2), expected);
    EXPECT_EQ(book.qty_at(Side::Buy, Price{300}), 25U);
    EXPECT_EQ(book.qty_at(Side::Sell, Price{300}), 0U);
}

TYPED_TEST(OrderBookTest, SharesAheadCountsOnlyEarlierOrdersAtTheSamePrice) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Buy, kBid, 200);
    book.add(3, Side::Buy, kBid - Price{100}, 999);
    book.add(4, Side::Buy, kBid, 300);
    EXPECT_EQ(book.shares_ahead(1), 0U);
    EXPECT_EQ(book.shares_ahead(2), 100U);
    EXPECT_EQ(book.shares_ahead(4), 300U);
    EXPECT_EQ(book.shares_ahead(99), std::nullopt);
}

TYPED_TEST(OrderBookTest, ExecuteAndPartialCancelKeepQueuePosition) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Buy, kBid, 200);
    EXPECT_EQ(book.execute(1, 40), BookResult::Ok);
    EXPECT_EQ(book.shares_ahead(2), 60U);
    EXPECT_EQ(book.cancel(1, 10), BookResult::Ok);
    EXPECT_EQ(book.shares_ahead(1), 0U);
    EXPECT_EQ(book.shares_ahead(2), 50U);
    EXPECT_EQ(book.execute(1, 50), BookResult::Ok);  // Fully filled, so it leaves.
    EXPECT_FALSE(book.find(1));
    EXPECT_EQ(book.shares_ahead(2), 0U);
}

TYPED_TEST(OrderBookTest, ReplaceAtTheSamePriceGoesToTheBack) {
    auto& book = this->book;
    book.add(1, Side::Sell, kAsk, 100);
    book.add(2, Side::Sell, kAsk, 200);
    EXPECT_EQ(book.replace(1, 3, kAsk, 100), BookResult::Ok);
    EXPECT_FALSE(book.find(1));
    EXPECT_EQ(book.shares_ahead(2), 0U);
    EXPECT_EQ(book.shares_ahead(3), 200U);
    const auto moved = book.find(3);
    if (!moved) {
        FAIL() << "the new order is missing";
    }
    EXPECT_EQ(moved->side, Side::Sell);  // ITCH doesn't repeat the side.
}

TYPED_TEST(OrderBookTest, NextToTradeIsTheFrontOfTheBestLevel) {
    auto& book = this->book;
    book.add(1, Side::Sell, kAsk + Price{100}, 10);
    book.add(2, Side::Sell, kAsk, 10);
    book.add(3, Side::Sell, kAsk, 10);
    EXPECT_TRUE(book.is_next_to_trade(2));
    EXPECT_FALSE(book.is_next_to_trade(3));   // Behind order 2.
    EXPECT_FALSE(book.is_next_to_trade(1));   // Worse price.
    EXPECT_FALSE(book.is_next_to_trade(99));  // Doesn't exist.
}

TYPED_TEST(OrderBookTest, RemovingTheLastOrderRemovesTheLevel) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 100);
    EXPECT_EQ(book.remove(1), BookResult::Ok);
    EXPECT_EQ(book.best_bid(), std::nullopt);
    EXPECT_EQ(book.order_count(), 0U);
}

TYPED_TEST(OrderBookTest, RefusedOperationsChangeNothing) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Buy, kBid, 50);
    EXPECT_EQ(book.add(1, Side::Sell, kAsk, 5), BookResult::DuplicateOrder);
    EXPECT_EQ(book.add(3, Side::Sell, kAsk, 0), BookResult::ZeroQty);
    EXPECT_EQ(book.execute(1, 101), BookResult::NotEnoughQty);
    EXPECT_EQ(book.execute(1, 0), BookResult::ZeroQty);
    EXPECT_EQ(book.execute(9, 1), BookResult::UnknownOrder);
    EXPECT_EQ(book.remove(9), BookResult::UnknownOrder);
    EXPECT_EQ(book.replace(9, 10, kBid, 1), BookResult::UnknownOrder);
    EXPECT_EQ(book.replace(1, 2, kBid, 1), BookResult::DuplicateOrder);
    EXPECT_EQ(book.replace(1, 3, kBid, 0), BookResult::ZeroQty);
    EXPECT_EQ(book.depth(Side::Buy, 5), (std::vector<LevelSummary>{{kBid, 150, 2}}));
    EXPECT_TRUE(book.depth(Side::Sell, 5).empty());
    EXPECT_EQ(book.shares_ahead(2), 100U);
    EXPECT_EQ(book.find_corruption(), "");
}

TYPED_TEST(OrderBookTest, LockedAndCrossedBooksAreBothReported) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Sell, kAsk, 100);
    EXPECT_FALSE(book.is_crossed());
    book.add(3, Side::Buy, kAsk, 100);
    EXPECT_TRUE(book.is_crossed());
    book.remove(3);
    book.add(4, Side::Buy, kAsk + Price{100}, 100);
    EXPECT_TRUE(book.is_crossed());
}

TYPED_TEST(OrderBookTest, LevelTotalsDoNotOverflow32Bits) {
    auto& book = this->book;
    book.add(1, Side::Buy, kBid, 4'000'000'000);
    book.add(2, Side::Buy, kBid, 4'000'000'000);
    EXPECT_EQ(book.qty_at(Side::Buy, kBid), 8'000'000'000U);
}

// The fast books share one lookup, so each must refuse the others' orders.
TYPED_TEST(OrderBookTest, OrdersOfAnotherStockAreUnknown) {
    auto& book = this->book;
    auto& other = this->books.at(2);
    book.add(1, Side::Buy, kBid, 100);
    EXPECT_EQ(other.execute(1, 10), BookResult::UnknownOrder);
    EXPECT_EQ(other.cancel(1, 10), BookResult::UnknownOrder);
    EXPECT_EQ(other.remove(1), BookResult::UnknownOrder);
    EXPECT_EQ(other.replace(1, 2, kBid, 10), BookResult::UnknownOrder);
    EXPECT_FALSE(other.find(1));
    EXPECT_FALSE(other.is_next_to_trade(1));
    EXPECT_EQ(book.qty_at(Side::Buy, kBid), 100U);
}

}  // namespace
}  // namespace lobsim::book
