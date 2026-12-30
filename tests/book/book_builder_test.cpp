#include "book/book_builder.hpp"

#include <gtest/gtest.h>

namespace lobsim::book {
namespace {

constexpr Price kBid{1'900'000};
constexpr Price kAsk{1'900'100};

itch::MessageHeader at(itch::StockLocate locate, std::uint64_t ns = 1) {
    return {.locate = locate, .tracking = 0, .time = Timestamp{ns}};
}
itch::AddOrder add(OrderId id, Side side, Price price, Qty qty, itch::StockLocate locate = 1) {
    itch::AddOrder m;
    m.header = at(locate);
    m.id = id;
    m.side = side;
    m.price = price;
    m.qty = qty;
    return m;
}
itch::ExecuteOrder execute(OrderId id, Qty qty) {
    return {.header = at(1), .id = id, .qty = qty, .match_number = 0};
}
itch::ExecuteOrderWithPrice execute_at(OrderId id, Qty qty, Price price) {
    return {.header = at(1),
            .id = id,
            .qty = qty,
            .match_number = 0,
            .printable = true,
            .price = price};
}

TEST(BookBuilder, KeepsOneBookPerStock) {
    BookBuilder builder;
    builder.on_add(add(1, Side::Buy, kBid, 100, 1));
    builder.on_add(add(2, Side::Buy, kAsk, 200, 7));
    ASSERT_NE(builder.book(1), nullptr);
    ASSERT_NE(builder.book(7), nullptr);
    EXPECT_EQ(builder.book(1)->best_bid(), kBid);
    EXPECT_EQ(builder.book(7)->best_bid(), kAsk);
    EXPECT_EQ(builder.book(3), nullptr);
    EXPECT_EQ(builder.book(9'999), nullptr);
    EXPECT_EQ(builder.order_count(), 2U);
}

TEST(BookBuilder, AppliesEveryMessageType) {
    BookBuilder builder;
    builder.on_add(add(1, Side::Buy, kBid, 100));
    builder.on_execute(execute(1, 10));
    builder.on_execute_with_price(execute_at(1, 20, kBid - Price{100}));
    builder.on_cancel({.header = at(1), .id = 1, .cancelled_qty = 30});
    EXPECT_EQ(builder.book(1)->qty_at(Side::Buy, kBid), 40U);
    builder.on_replace({.header = at(1), .old_id = 1, .new_id = 2, .qty = 5, .price = kAsk});
    EXPECT_EQ(builder.book(1)->best_bid(), kAsk);
    builder.on_delete({.header = at(1), .id = 2});
    EXPECT_EQ(builder.order_count(), 0U);
    builder.check_all();
    EXPECT_TRUE(builder.problems().empty());
    EXPECT_EQ(builder.stats().executions, 2U);
    EXPECT_GT(builder.stats().full_checks, 0U);
}

TEST(BookBuilder, CountsExecutionsThatDoNotMatchTheBook) {
    BookBuilder builder;
    builder.on_execute(execute(1, 10));  // Never added.
    builder.on_add(add(1, Side::Buy, kBid, 100));
    builder.on_execute(execute(1, 101));  // More than it has.
    EXPECT_EQ(builder.stats().failed_executions, 2U);
    EXPECT_EQ(builder.problems().size(), 2U);
}

TEST(BookBuilder, AllowsExecutionsOneTickPastTheDisplayedPriceButNoMore) {
    BookBuilder builder;
    builder.on_add(add(1, Side::Buy, kBid, 100));
    builder.on_add(add(2, Side::Sell, kAsk, 100));
    builder.on_execute_with_price(execute_at(1, 1, kBid + Price{100}));
    builder.on_execute_with_price(execute_at(2, 1, kAsk - Price{100}));
    builder.on_execute_with_price(execute_at(1, 1, kBid - Price{5'000}));  // Better is fine.
    builder.on_execute_with_price(execute_at(2, 1, kAsk));                 // Exactly there too.
    EXPECT_EQ(builder.stats().failed_executions, 0U);
    EXPECT_EQ(builder.stats().past_price, 2U);
    builder.on_execute_with_price(execute_at(1, 1, kBid + Price{101}));
    builder.on_execute_with_price(execute_at(2, 1, kAsk - Price{101}));
    EXPECT_EQ(builder.stats().failed_executions, 2U);
}

TEST(BookBuilder, CountsFailedUpdatesAndCrossedBooks) {
    BookBuilder builder;
    builder.on_delete({.header = at(1), .id = 1});
    EXPECT_EQ(builder.stats().failed_updates, 1U);
    builder.on_add(add(1, Side::Buy, kAsk, 100));
    builder.on_add(add(2, Side::Sell, kAsk, 100));
    EXPECT_EQ(builder.stats().crossed, 1U);
}

TEST(BookBuilder, TickIsSmallerBelowOneDollar) {
    BookBuilder builder;
    builder.on_add(add(1, Side::Buy, Price{5'000}, 100));
    builder.on_execute_with_price(execute_at(1, 1, Price{5'001}));
    EXPECT_EQ(builder.stats().failed_executions, 0U);
    builder.on_execute_with_price(execute_at(1, 1, Price{5'002}));
    EXPECT_EQ(builder.stats().failed_executions, 1U);
}

itch::TradingAction status(char state, std::uint64_t ns) {
    itch::TradingAction m;
    m.header = at(1, ns);
    m.state = state;
    return m;
}

TEST(BookBuilder, AllowsCrossingInAHaltAndBrieflyAfterIt) {
    constexpr std::uint64_t kResume = 1'000'000'000;
    BookBuilder builder;
    builder.on_trading_action(status('H', 1));
    builder.on_add(add(1, Side::Buy, kAsk, 100));
    builder.on_add(add(2, Side::Sell, kAsk, 100));  // Crossed while halted.
    builder.on_trading_action(status('T', kResume));
    const auto execute_part = [&](std::uint64_t ns) {
        itch::ExecuteOrder m = execute(1, 1);
        m.header = at(1, ns);
        builder.on_execute(m);
    };
    execute_part(kResume + 1'000);
    EXPECT_EQ(builder.stats().crossed, 0U);
    EXPECT_EQ(builder.stats().crossed_in_halt, 2U);
    execute_part(kResume + 200'000'000);  // Still crossed long after the auction.
    EXPECT_EQ(builder.stats().crossed, 1U);
}

TEST(BookBuilder, NewCrossingRightAfterAHaltIsStillAViolation) {
    BookBuilder builder;
    builder.on_trading_action(status('H', 1));
    builder.on_add(add(1, Side::Buy, kAsk, 100));
    builder.on_trading_action(status('T', 1));
    builder.on_add(add(2, Side::Sell, kAsk, 100));
    EXPECT_EQ(builder.stats().crossed, 1U);
}

TEST(BookBuilder, CountsExecutionsOutOfTurn) {
    BookBuilder builder;
    builder.on_add(add(1, Side::Buy, kBid, 100));
    builder.on_add(add(2, Side::Buy, kBid, 100));
    builder.on_execute(execute(2, 10));
    EXPECT_EQ(builder.stats().out_of_turn, 1U);
    EXPECT_EQ(builder.stats().failed_executions, 0U);
}

}  // namespace
}  // namespace lobsim::book
