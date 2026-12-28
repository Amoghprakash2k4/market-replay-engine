#include "backtest/exchange.hpp"

#include <gtest/gtest.h>

#include <deque>

#include "market.hpp"

namespace lobsim::backtest {
namespace {

constexpr auto kBuy = Side::Buy;
constexpr auto kSell = Side::Sell;

// An exchange fed by hand, with our orders beside the made-up market.
class Desk {
public:
    explicit Desk(FillModel model = FillModel::QueueAware, CancelRule rule = CancelRule::Exact)
        : exchange_(Config{.fill_model = model, .cancel_rule = rule}) {}

    // Feeds every event added to `market` since the last call.
    void play() {
        for (; next_ < market.events().size(); ++next_) {
            exchange_.on_market(market.events()[next_]);
        }
        for (const Report& report : exchange_.take_reports()) {
            if (const auto* const fill = std::get_if<Fill>(&report)) {
                fills.push_back(*fill);
            } else {
                acks.push_back(std::get<Ack>(report).type);
            }
        }
    }
    const OrderRecord& send(Side side, std::optional<Price> limit, Qty qty) {
        play();
        OrderRecord& order = orders_.emplace_back();
        order.id = orders_.size();
        order.side = side;
        order.limit = limit;
        order.qty = qty;
        exchange_.submit(order, Timestamp{});
        play();
        return order;
    }
    const OrderRecord& limit(Side side, std::int64_t price, Qty qty) {
        return send(side, Market::cents(price), qty);
    }
    void cancel(const OrderRecord& order) {
        play();
        exchange_.cancel(order.id, Timestamp{});
        play();
    }

    Market market;
    std::vector<Fill> fills;
    std::vector<AckType> acks;

private:
    Exchange exchange_;
    std::deque<OrderRecord> orders_;
    std::size_t next_ = 0;
};

TEST(QueueAware, FillsOnlyAfterEveryoneAheadHasTraded) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 500);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    EXPECT_EQ(ours.ahead_at_entry, 500U);
    desk.market.add(2, 2, kBuy, 1000, 300).execute(3, 1, 500);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    desk.market.execute(4, 2, 40);
    desk.play();
    EXPECT_EQ(ours.filled, 40U);
    EXPECT_EQ(ours.status, OrderStatus::Working);
    desk.market.execute(5, 2, 200);
    desk.play();
    EXPECT_EQ(ours.filled, 100U);
    EXPECT_EQ(ours.status, OrderStatus::Filled);
    ASSERT_EQ(desk.fills.size(), 2U);
    EXPECT_EQ(desk.fills.at(1).qty, 60U);
    EXPECT_EQ(desk.fills.at(1).price, Market::cents(1000));
    EXPECT_EQ(desk.fills.at(1).reason, FillReason::Queue);
    EXPECT_EQ(desk.fills.at(1).liquidity, Liquidity::Maker);
    EXPECT_EQ(desk.fills.at(1).ahead_at_entry, 500U);
}

// The worked example in the M4 lesson.
TEST(QueueAware, FollowsTheLessonsExample) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 450).add(1, 2, kBuy, 1000, 50);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.add(2, 3, kBuy, 1000, 80).add(2, 4, kBuy, 1000, 200);
    desk.market.execute(3, 1, 300).remove(4, 2).remove(5, 3).execute(6, 1, 100);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    desk.market.execute(7, 1, 50).execute(7, 4, 70);
    desk.play();
    EXPECT_EQ(ours.filled, 70U);
}

TEST(QueueAware, OnlyDeparturesAheadMoveUsForward) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    // The replacement goes behind us, at the same price.
    desk.market.add(2, 2, kBuy, 1000, 300).cancel(3, 2, 100).cancel(4, 1, 50);
    desk.market.replace(5, 1, 3, 1000, 150).execute(6, 2, 30);
    desk.play();
    EXPECT_EQ(ours.filled, 30U);
}

TEST(QueueAware, AnExecutionOutOfTurnDoesNotFillUs) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.add(2, 2, kBuy, 1000, 300).execute(3, 2, 300);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    desk.cancel(ours);
    EXPECT_EQ(ours.ahead_at_end, 200U);
}

TEST(QueueAware, ATradeAtAWorsePriceMeansOursWentFirst) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1001, 100);
    const OrderRecord& worse = desk.limit(kBuy, 999, 100);
    desk.market.execute(2, 1, 60);
    desk.play();
    EXPECT_EQ(ours.filled, 60U);
    EXPECT_EQ(desk.fills.at(0).price, Market::cents(1001));
    EXPECT_EQ(desk.fills.at(0).reason, FillReason::Through);
    EXPECT_EQ(worse.filled, 0U);
}

TEST(QueueAware, AnIncomingOrderThatCrossesOursFillsIt) {
    Desk desk;
    desk.market.add(1, 1, kSell, 1005, 100);
    const OrderRecord& ours = desk.limit(kBuy, 1002, 100);
    desk.market.add(2, 2, kSell, 1003, 50).add(3, 3, kSell, 1001, 30);
    desk.market.replace(4, 1, 4, 1002, 90);
    desk.play();
    ASSERT_EQ(desk.fills.size(), 2U);
    EXPECT_EQ(desk.fills.at(0).qty, 30U);
    EXPECT_EQ(desk.fills.at(0).reason, FillReason::Incoming);
    // The waiting order's price counts, not the newcomer's.
    EXPECT_EQ(desk.fills.at(0).price, Market::cents(1002));
    EXPECT_EQ(ours.filled, 100U);
}

TEST(QueueAware, SharesFillOnlyOneOfOurOrders) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 500);
    const OrderRecord& back = desk.limit(kBuy, 1001, 100);
    const OrderRecord& front = desk.limit(kBuy, 1002, 100);
    desk.market.execute(2, 1, 130);
    desk.play();
    EXPECT_EQ(front.filled, 100U);  // Better price first, though it came later.
    EXPECT_EQ(back.filled, 30U);
}

TEST(QueueAware, SellsMirrorBuys) {
    Desk desk;
    desk.market.add(1, 1, kSell, 1000, 50).add(1, 2, kSell, 1001, 500);
    const OrderRecord& ours = desk.limit(kSell, 1000, 100);
    const OrderRecord& worse = desk.limit(kSell, 1002, 100);
    desk.market.execute(2, 1, 50).execute(3, 2, 40).add(4, 3, kBuy, 1000, 25);
    desk.play();
    EXPECT_EQ(ours.filled, 65U);
    EXPECT_EQ(worse.filled, 0U);
    EXPECT_EQ(desk.fills.at(0).reason, FillReason::Through);
    EXPECT_EQ(desk.fills.at(1).reason, FillReason::Incoming);
}

TEST(QueueAware, MarketOrdersWalkTheBook) {
    Desk desk;
    desk.market.add(1, 1, kSell, 1002, 100).add(1, 2, kSell, 1003, 200);
    const OrderRecord& ours = desk.send(kBuy, std::nullopt, 250);
    ASSERT_EQ(desk.fills.size(), 2U);
    EXPECT_EQ(desk.fills.at(0).price, Market::cents(1002));
    EXPECT_EQ(desk.fills.at(0).qty, 100U);
    EXPECT_EQ(desk.fills.at(1).price, Market::cents(1003));
    EXPECT_EQ(desk.fills.at(1).qty, 150U);
    EXPECT_EQ(desk.fills.at(1).liquidity, Liquidity::Taker);
    EXPECT_EQ(ours.status, OrderStatus::Filled);

    const OrderRecord& tooBig = desk.send(kBuy, std::nullopt, 1'000);
    EXPECT_EQ(tooBig.filled, 300U);
    EXPECT_EQ(tooBig.status, OrderStatus::Cancelled);
}

TEST(QueueAware, ALimitOrderTakesUpToItsPriceAndThenWaits) {
    Desk desk;
    desk.market.add(1, 1, kSell, 1002, 100).add(1, 2, kSell, 1003, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1002, 250);
    EXPECT_EQ(ours.filled, 100U);
    EXPECT_EQ(ours.status, OrderStatus::Working);
    EXPECT_EQ(ours.ahead_at_entry, 0U);
}

TEST(QueueAware, HiddenTradesAreCountedButDoNotFill) {
    Desk desk;
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.hidden(1, 1001, 10).hidden(2, 1000, 20).hidden(3, 999, 40);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    EXPECT_EQ(ours.hidden_qty, 60U);
}

TEST(QueueAware, AuctionTradesClearTheQueueButDoNotFill) {
    Desk desk;
    desk.market.add(1, 1, kBuy, 1000, 200).add(1, 2, kBuy, 999, 10);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.auction(2, 1, 200, 1000).auction(2, 2, 5, 999);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    desk.cancel(ours);
    EXPECT_EQ(ours.ahead_at_end, 0U);
}

// The table in the M4 lesson: 200 ahead, 300 behind, and 100 cancelled.
TEST(CancelRules, MoveUsByDifferentAmounts) {
    const auto ahead_after = [](CancelRule rule, OrderId cancelled) {
        Desk desk{FillModel::QueueAware, rule};
        desk.market.add(1, 1, kBuy, 1000, 200);
        const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
        desk.market.add(2, 2, kBuy, 1000, 300).cancel(3, cancelled, 100);
        desk.cancel(ours);
        return ours.ahead_at_end;
    };
    EXPECT_EQ(ahead_after(CancelRule::Exact, 1), 100U);
    EXPECT_EQ(ahead_after(CancelRule::Exact, 2), 200U);
    for (const OrderId cancelled : {1U, 2U}) {
        EXPECT_EQ(ahead_after(CancelRule::AllAhead, cancelled), 100U);
        EXPECT_EQ(ahead_after(CancelRule::Proportional, cancelled), 160U);
        EXPECT_EQ(ahead_after(CancelRule::NoneAhead, cancelled), 200U);
    }
}

// 2 shares of 500 cancelled, with 200 ahead: 0.8 of a share, so one.
TEST(CancelRules, SmallCancelsStillCountInABigQueue) {
    Desk desk{FillModel::QueueAware, CancelRule::Proportional};
    desk.market.add(1, 1, kBuy, 1000, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.add(2, 2, kBuy, 1000, 300).cancel(3, 2, 2);
    desk.cancel(ours);
    EXPECT_EQ(ours.ahead_at_end, 199U);
}

TEST(CancelRules, NoGuessLeavesMoreAheadThanTheLevelHolds) {
    Desk desk{FillModel::QueueAware, CancelRule::NoneAhead};
    desk.market.add(1, 1, kBuy, 1000, 200);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.add(2, 2, kBuy, 1000, 50).remove(3, 1);
    desk.cancel(ours);
    EXPECT_EQ(ours.ahead_at_end, 50U);
}

TEST(Naive, FillsCompletelyAtTheFirstTouch) {
    Desk desk{FillModel::Naive};
    desk.market.add(1, 1, kBuy, 1000, 500).add(1, 2, kSell, 1002, 500);
    const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
    desk.market.execute(2, 2, 10);
    desk.play();
    EXPECT_EQ(ours.filled, 0U);
    desk.market.execute(3, 1, 1);
    desk.play();
    EXPECT_EQ(ours.filled, 100U);
    EXPECT_EQ(desk.fills.at(0).reason, FillReason::Touch);
}

TEST(Naive, TradesOnArrivalAtTheBestPriceHoweverThin) {
    Desk desk{FillModel::Naive};
    desk.market.add(1, 1, kSell, 1002, 1).add(1, 2, kSell, 1003, 500);
    desk.send(kBuy, std::nullopt, 250);
    ASSERT_EQ(desk.fills.size(), 1U);
    EXPECT_EQ(desk.fills.at(0).qty, 250U);
    EXPECT_EQ(desk.fills.at(0).price, Market::cents(1002));
}

TEST(Exchange, ACancelledOrderNeverFills) {
    for (const FillModel model : {FillModel::Naive, FillModel::QueueAware}) {
        Desk desk{model};
        desk.market.add(1, 1, kBuy, 1000, 100);
        const OrderRecord& ours = desk.limit(kBuy, 1000, 100);
        desk.cancel(ours);
        desk.market.execute(2, 1, 50).add(3, 2, kSell, 990, 500);
        desk.play();
        EXPECT_EQ(ours.filled, 0U);
        desk.cancel(ours);
        EXPECT_EQ(desk.acks,
                  (std::vector{AckType::Accepted, AckType::Cancelled, AckType::CancelRejected}));
    }
}

TEST(Exchange, RefusesOrdersWhenNotTradingAndCancelsThoseWaiting) {
    Desk desk;
    desk.market.add(1, 1, kSell, 1002, 100);
    const OrderRecord& waiting = desk.limit(kBuy, 1000, 100);
    desk.market.state(2, 'H');
    EXPECT_EQ(desk.limit(kBuy, 1000, 100).status, OrderStatus::Rejected);
    EXPECT_EQ(waiting.status, OrderStatus::Cancelled);
    desk.market.state(3, 'T');
    const OrderRecord& second = desk.limit(kBuy, 1000, 100);
    EXPECT_EQ(second.status, OrderStatus::Working);
    desk.market.system(4, 'M');
    desk.play();
    EXPECT_EQ(second.status, OrderStatus::Cancelled);
    EXPECT_EQ(desk.send(kBuy, std::nullopt, 10).status, OrderStatus::Rejected);
}

TEST(Exchange, RefusesNonsense) {
    Desk desk;
    EXPECT_EQ(desk.limit(kBuy, 1000, 0).status, OrderStatus::Rejected);
    EXPECT_EQ(desk.limit(kBuy, 0, 10).status, OrderStatus::Rejected);
}

TEST(Exchange, StopsOnEventsThatDoNotFitTheBook) {
    Desk desk;
    desk.market.execute(1, 99, 10);
    EXPECT_THROW(desk.play(), std::invalid_argument);
}

}  // namespace
}  // namespace lobsim::backtest
