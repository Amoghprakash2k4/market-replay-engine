#include "book/order_book.hpp"

#include <gtest/gtest.h>

namespace lobsim::book {
namespace {

constexpr Price kBid{1'900'000};
constexpr Price kAsk{1'900'100};

TEST(OrderBook, EmptyBookHasNoPrices) {
    const OrderBook book;
    EXPECT_EQ(book.best_bid(), std::nullopt);
    EXPECT_EQ(book.best_ask(), std::nullopt);
    EXPECT_EQ(book.spread(), std::nullopt);
    EXPECT_EQ(book.twice_mid(), std::nullopt);
    EXPECT_TRUE(book.depth(Side::Buy, 5).empty());
    EXPECT_FALSE(book.is_crossed());
}

TEST(OrderBook, BestPricesAreHighestBidAndLowestAsk) {
    OrderBook book;
    book.add(1, Side::Buy, kBid - Price{100}, 10);
    book.add(2, Side::Buy, kBid, 10);
    book.add(3, Side::Sell, kAsk + Price{100}, 10);
    book.add(4, Side::Sell, kAsk, 10);
    EXPECT_EQ(book.best_bid(), kBid);
    EXPECT_EQ(book.best_ask(), kAsk);
    EXPECT_EQ(book.spread(), Price{100});
    EXPECT_EQ(book.twice_mid(), Price{3'800'100});
}

TEST(OrderBook, DepthIsBestFirstAndLimited) {
    OrderBook book;
    book.add(1, Side::Buy, Price{100}, 10);
    book.add(2, Side::Buy, Price{300}, 20);
    book.add(3, Side::Buy, Price{200}, 30);
    book.add(4, Side::Buy, Price{300}, 5);
    const std::vector<LevelSummary> expected{{Price{300}, 25, 2}, {Price{200}, 30, 1}};
    EXPECT_EQ(book.depth(Side::Buy, 2), expected);
    EXPECT_EQ(book.qty_at(Side::Buy, Price{300}), 25U);
    EXPECT_EQ(book.qty_at(Side::Sell, Price{300}), 0U);
}

TEST(OrderBook, SharesAheadCountsOnlyEarlierOrdersAtTheSamePrice) {
    OrderBook book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Buy, kBid, 200);
    book.add(3, Side::Buy, kBid - Price{100}, 999);
    book.add(4, Side::Buy, kBid, 300);
    EXPECT_EQ(book.shares_ahead(1), 0U);
    EXPECT_EQ(book.shares_ahead(2), 100U);
    EXPECT_EQ(book.shares_ahead(4), 300U);
    EXPECT_EQ(book.shares_ahead(99), std::nullopt);
}

TEST(OrderBook, ExecuteAndPartialCancelKeepQueuePosition) {
    OrderBook book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Buy, kBid, 200);
    EXPECT_EQ(book.execute(1, 40), BookResult::Ok);
    EXPECT_EQ(book.shares_ahead(2), 60U);
    EXPECT_EQ(book.cancel(1, 10), BookResult::Ok);
    EXPECT_EQ(book.shares_ahead(1), 0U);
    EXPECT_EQ(book.shares_ahead(2), 50U);
    EXPECT_EQ(book.execute(1, 50), BookResult::Ok);  // Fully filled, so it leaves.
    EXPECT_EQ(book.find(1), nullptr);
    EXPECT_EQ(book.shares_ahead(2), 0U);
}

TEST(OrderBook, ReplaceAtTheSamePriceGoesToTheBack) {
    OrderBook book;
    book.add(1, Side::Sell, kAsk, 100);
    book.add(2, Side::Sell, kAsk, 200);
    EXPECT_EQ(book.replace(1, 3, kAsk, 100), BookResult::Ok);
    EXPECT_EQ(book.find(1), nullptr);
    EXPECT_EQ(book.shares_ahead(2), 0U);
    EXPECT_EQ(book.shares_ahead(3), 200U);
    ASSERT_NE(book.find(3), nullptr);
    EXPECT_EQ(book.find(3)->side, Side::Sell);  // ITCH doesn't repeat the side.
}

TEST(OrderBook, NextToTradeIsTheFrontOfTheBestLevel) {
    OrderBook book;
    book.add(1, Side::Sell, kAsk + Price{100}, 10);
    book.add(2, Side::Sell, kAsk, 10);
    book.add(3, Side::Sell, kAsk, 10);
    EXPECT_TRUE(book.is_next_to_trade(2));
    EXPECT_FALSE(book.is_next_to_trade(3));   // Behind order 2.
    EXPECT_FALSE(book.is_next_to_trade(1));   // Worse price.
    EXPECT_FALSE(book.is_next_to_trade(99));  // Doesn't exist.
}

TEST(OrderBook, RemovingTheLastOrderRemovesTheLevel) {
    OrderBook book;
    book.add(1, Side::Buy, kBid, 100);
    EXPECT_EQ(book.remove(1), BookResult::Ok);
    EXPECT_EQ(book.best_bid(), std::nullopt);
    EXPECT_EQ(book.order_count(), 0U);
}

TEST(OrderBook, RefusedOperationsChangeNothing) {
    OrderBook book;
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

TEST(OrderBook, LockedAndCrossedBooksAreBothReported) {
    OrderBook book;
    book.add(1, Side::Buy, kBid, 100);
    book.add(2, Side::Sell, kAsk, 100);
    EXPECT_FALSE(book.is_crossed());
    book.add(3, Side::Buy, kAsk, 100);
    EXPECT_TRUE(book.is_crossed());
    book.remove(3);
    book.add(4, Side::Buy, kAsk + Price{100}, 100);
    EXPECT_TRUE(book.is_crossed());
}

TEST(OrderBook, LevelTotalsDoNotOverflow32Bits) {
    OrderBook book;
    book.add(1, Side::Buy, kBid, 4'000'000'000);
    book.add(2, Side::Buy, kBid, 4'000'000'000);
    EXPECT_EQ(book.qty_at(Side::Buy, kBid), 8'000'000'000U);
}

}  // namespace
}  // namespace lobsim::book
