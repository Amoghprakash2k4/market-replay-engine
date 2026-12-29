#include "backtest/market_maker.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <random>
#include <string>

#include "backtest/simulator.hpp"
#include "market.hpp"

namespace lobsim::backtest {
namespace {

using namespace std::chrono_literals;

constexpr auto kBuy = Side::Buy;
constexpr auto kSell = Side::Sell;
constexpr std::uint64_t kSecond = 1'000'000'000;

// The example worked by hand in the M6 lesson: three lots, then none, then one short.
TEST(ModelQuotes, MatchTheLesson) {
    const ModelQuotes three = model_quotes(29'047, 3, 0.001, 0.25, 3'600, 1);
    EXPECT_NEAR(three.bid, 29'042.85, 0.001);
    EXPECT_NEAR(three.ask, 29'045.75, 0.001);
    const ModelQuotes none = model_quotes(29'047, 0, 0.001, 0.25, 3'600, 1);
    EXPECT_NEAR(none.bid, 29'045.55, 0.001);
    EXPECT_NEAR(none.ask, 29'048.45, 0.001);
    const ModelQuotes one_short = model_quotes(29'047, -1, 0.001, 0.25, 3'600, 1);
    EXPECT_NEAR(one_short.bid, 29'046.45, 0.001);
}

TEST(ModelQuotes, WithoutRiskSitAtTheUsualSpread) {
    const ModelQuotes quotes = model_quotes(1'000, 5, 0.00004, 0, 3'600, 1.5);
    EXPECT_NEAR(quotes.bid, 998.5, 0.001);
    EXPECT_NEAR(quotes.ask, 1'001.5, 0.001);
}

// (side, price in cents, status) of each order.
std::vector<std::string> orders_of(const RunResult& result) {
    std::vector<std::string> out;
    out.reserve(result.orders.size());
    for (const OrderRecord& o : result.orders) {
        out.push_back((o.side == kBuy ? "buy " : "sell ") +
                      (o.limit ? std::to_string(o.limit->raw / 100) : "market") +
                      (o.status == OrderStatus::Filled ? " filled" : " cancelled"));
    }
    return out;
}

TEST(QuoteBest, MovesOnlyTheSideWhoseBestPriceMoved) {
    Market market;
    market.add(10, 1, kBuy, 1000, 100).add(20, 2, kSell, 1003, 100);
    market.add(200, 3, kBuy, 1001, 100).add(300, 4, kBuy, 999, 100);
    market.system(10 * kSecond, 'M');
    QuoteBest maker{{.start = Timestamp{100}, .end = Timestamp{5 * kSecond}}};
    const RunResult result = run_backtest({}, market.events(), maker);
    EXPECT_EQ(orders_of(result),
              (std::vector<std::string>{"buy 1000 cancelled", "sell 1003 cancelled",
                                        "buy 1001 cancelled"}));
}

TEST(QuoteBest, KeepsItsPlaceForMovesBelowTheThreshold) {
    Market market;
    market.add(10, 1, kBuy, 1000, 100).add(20, 2, kSell, 1010, 100);
    market.add(200, 3, kBuy, 1001, 100).add(300, 4, kBuy, 1002, 100).add(400, 5, kBuy, 990, 1);
    market.system(10 * kSecond, 'M');
    QuoteBest maker{{.start = Timestamp{100}, .end = Timestamp{5 * kSecond}, .requote_ticks = 2}};
    const RunResult result = run_backtest({}, market.events(), maker);
    EXPECT_EQ(orders_of(result),
              (std::vector<std::string>{"buy 1000 cancelled", "sell 1010 cancelled",
                                        "buy 1002 cancelled"}));
}

// Sellers keep hitting our bid. At the limit it stops bidding, and at the end sells all.
TEST(QuoteBest, StopsAtThePositionLimitAndEndsFlat) {
    Market market;
    market.add(10, 100, kBuy, 1000, 100).add(20, 2, kSell, 1003, 100);
    market.add(30, 3, kBuy, 900, 1'000);  // Enough to sell everything to at the end.
    for (std::uint64_t i = 1; i <= 20; ++i) {
        // The one ahead of us trades, then we do, then a new one joins.
        market.execute(i * 1'000, 99 + i, 100).add(i * 1'000, 200 + i, kSell, 1000, 100);
        market.remove(i * 1'000 + 10, 200 + i).add(i * 1'000 + 500, 100 + i, kBuy, 1000, 100);
        market.add(i * 1'000 + 600, 300 + i, kBuy, 900, 1);
    }
    market.system(10 * kSecond, 'M');
    QuoteBest maker{{.start = Timestamp{100}, .end = Timestamp{kSecond}, .max_position = 300}};
    const RunResult result = run_backtest({}, market.events(), maker);
    std::int64_t position = 0;
    std::int64_t largest = 0;
    for (const Fill& fill : result.fills) {
        position += fill.side == kBuy ? fill.qty : -static_cast<std::int64_t>(fill.qty);
        largest = std::max(largest, position);
    }
    EXPECT_EQ(largest, 300);
    EXPECT_EQ(position, 0);
    EXPECT_FALSE(result.orders.back().limit);
    EXPECT_EQ(result.orders.back().qty, 300U);
}

// Every half second new quotes arrive near a wandering mid, and the old ones go a little
// later, so neither side is ever empty. A second order joins behind each quote, and
// behind ours. When both trade, some of that would have been our fill.
std::vector<MarketEvent> wandering_market(unsigned seed) {
    std::mt19937 rng{seed};
    Market market;
    std::int64_t mid = 1000;
    OrderId id = 1;
    struct Quote {
        OrderId first = 0;
        OrderId second = 0;
        std::int64_t price = 0;
    };
    Quote bid;
    Quote ask;
    const auto leave = [&](std::uint64_t now, const Quote& quote) {
        if (rng() % 3 == 0) {
            market.execute(now, quote.first, 100).execute(now, quote.second, 100);
        } else {
            market.remove(now, quote.first).remove(now, quote.second);
        }
    };
    for (std::uint64_t step = 1; step < 600; ++step) {
        const std::uint64_t now = step * kSecond / 2;
        const Quote old_bid = bid;
        const Quote old_ask = ask;
        mid += static_cast<std::int64_t>(rng() % 3) - 1;
        const auto away = static_cast<std::int64_t>(1 + rng() % 2);
        bid = {.first = id, .second = id + 1, .price = mid - away};
        ask = {.first = id + 2, .second = id + 3, .price = mid + away};
        id += 4;
        market.add(now, bid.first, kBuy, bid.price, 100);
        market.add(now, ask.first, kSell, ask.price, 100);
        if (step > 1) {
            leave(now + kSecond / 10, old_bid);
            leave(now + kSecond / 10, old_ask);
        }
        market.add(now + kSecond / 4, bid.second, kBuy, bid.price, 100);
        market.add(now + kSecond / 4, ask.second, kSell, ask.price, 100);
    }
    return market.system(300 * kSecond, 'M').events();
}

// Whatever happens and however late: never past the limit, never a quote that crosses the
// book it was looking at, flat at the end.
TEST(MarketMakers, KeepTheirPromisesOnRandomMarkets) {
    const MakerSettings settings{
        .start = Timestamp{60 * kSecond}, .end = Timestamp{250 * kSecond}, .max_position = 300};
    for (unsigned seed = 1; seed <= 20; ++seed) {
        const std::vector<MarketEvent> day = wandering_market(seed);
        for (const auto delay : {0ns, 200'000ns, 50'000'000ns}) {
            QuoteBest best{settings};
            AvellanedaStoikov model{settings, 0.001, 50s};
            for (Strategy* const maker : std::initializer_list<Strategy*>{&best, &model}) {
                const Config config{
                    .data_latency = delay, .order_latency = delay, .response_latency = delay};
                const RunResult result = run_backtest(config, day, *maker);
                std::int64_t position = 0;
                for (const Fill& fill : result.fills) {
                    position += fill.side == kBuy ? fill.qty : -static_cast<std::int64_t>(fill.qty);
                    ASSERT_LE(std::abs(position), 300);
                    if (delay == 0ns && fill.time < settings.end) {
                        ASSERT_EQ(fill.liquidity, Liquidity::Maker);
                    }
                }
                EXPECT_GT(result.fills.size(), 10U);
                EXPECT_EQ(result.account.position, 0);
                for (const OrderRecord& order : result.orders) {
                    ASSERT_GE(order.sent, settings.start);
                }
                // Nothing remembered: a second run is the same.
                EXPECT_EQ(run_backtest(config, day, *maker).profit(), result.profit());
            }
        }
    }
}

// The day is cut off while the makers hold shares and have orders out.
TEST(MarketMakers, StartAfreshInEveryRun) {
    const MakerSettings settings{.start = Timestamp{60 * kSecond}, .end = Timestamp{250 * kSecond}};
    std::size_t ended_holding = 0;
    for (unsigned seed = 1; seed <= 5; ++seed) {
        std::vector<MarketEvent> day = wandering_market(seed);
        day.resize(day.size() / 2);
        QuoteBest best{settings};
        AvellanedaStoikov model{settings, 0.001, 50s};
        for (Strategy* const maker : std::initializer_list<Strategy*>{&best, &model}) {
            const RunResult first = run_backtest({}, day, *maker);
            const RunResult second = run_backtest({}, day, *maker);
            ended_holding += first.account.position != 0 ? 1 : 0;
            EXPECT_EQ(second.orders.size(), first.orders.size());
            EXPECT_EQ(second.profit(), first.profit());
        }
    }
    EXPECT_GT(ended_holding, 5U);
}

// Its idea of volatility must not come from an earlier day. The second day's market
// appears only just before the start, too late to replace old measurements.
TEST(AvellanedaStoikov, ForgetsTheDayBefore) {
    Market late;
    late.add(58 * kSecond, 1, kBuy, 1000, 100).add(58 * kSecond, 2, kSell, 1003, 100);
    late.add(61 * kSecond, 3, kBuy, 900, 1).system(90 * kSecond, 'M');
    const MakerSettings settings{.start = Timestamp{60 * kSecond}, .end = Timestamp{80 * kSecond}};
    AvellanedaStoikov fresh{settings, 0.2, 50s};
    AvellanedaStoikov used{settings, 0.2, 50s};
    static_cast<void>(run_backtest({}, wandering_market(1), used));
    const std::vector<std::string> expected = orders_of(run_backtest({}, late.events(), fresh));
    EXPECT_FALSE(expected.empty());
    EXPECT_EQ(orders_of(run_backtest({}, late.events(), used)), expected);
}

// Holding 100 the wrong way and very afraid, the model would quote through the other side
// of the market. It must stop one cent before it.
TEST(AvellanedaStoikov, NeverQuotesAtTheOtherSide) {
    for (const Side held : {kBuy, kSell}) {
        Market market;
        market.add(10, 1, kBuy, 1000, 100).add(20, 2, kSell, 1001, 100);
        for (std::uint64_t s = 0; s < 20; ++s) {
            const std::uint64_t now = s * kSecond + kSecond / 2;
            s % 2 == 0 ? market.add(now, 100 + s, kSell, 999, 1) : market.remove(now, 99 + s);
        }
        // Someone trades at any price, with us too.
        const std::uint64_t then = 20 * kSecond + 100;
        market.add(then, 50, opposite(held), held == kBuy ? 950 : 1050, 1'000).remove(then, 50);
        market.add(then + 200, 51, kBuy, 900, 1).system(90 * kSecond, 'M');
        AvellanedaStoikov maker{
            {.start = Timestamp{20 * kSecond}, .end = Timestamp{80 * kSecond}}, 0.05, 10s};
        const RunResult result = run_backtest({}, market.events(), maker);
        ASSERT_FALSE(result.fills.empty());
        ASSERT_EQ(result.fills.at(0).side, held);
        Price highest_bid = Market::cents(0);
        Price lowest_ask = Market::cents(9'999);
        for (const OrderRecord& order : result.orders) {
            if (order.limit && order.side == kBuy) {
                highest_bid = std::max(highest_bid, *order.limit);
            } else if (order.limit) {
                lowest_ask = std::min(lowest_ask, *order.limit);
            }
        }
        if (held == kSell) {
            EXPECT_EQ(highest_bid, Market::cents(1000));
        } else {
            EXPECT_EQ(lowest_ask, Market::cents(1001));
        }
    }
}

// Bid 1000, ask 1003. Expecting a rise of one cent moves both quotes up by one, when the
// prediction has arrived and not before; an expected fall moves them down.
TEST(AvellanedaStoikov, FollowsItsSignalWhenItArrives) {
    Market market;
    market.add(10, 1, kBuy, 1000, 100).add(20, 2, kSell, 1003, 100).system(90 * kSecond, 'M');
    const std::uint64_t up = 30 * kSecond + kSecond / 2;
    const auto signal =
        std::make_shared<const Signal>(Signal{.times = {Timestamp{up}, Timestamp{up + 3 * kSecond}},
                                              .moves = {1.0, -1.0},
                                              .delay = std::chrono::nanoseconds{700}});
    const MakerSettings settings{.start = Timestamp{20 * kSecond}, .end = Timestamp{80 * kSecond}};
    AvellanedaStoikov maker{settings, 1e-9, 10s, signal};
    for (int run = 0; run < 2; ++run) {  // A second run must start from the first prediction.
        const RunResult result = run_backtest({}, market.events(), maker);
        EXPECT_EQ(orders_of(result),
                  (std::vector<std::string>{"buy 1000 cancelled", "sell 1003 cancelled",
                                            "buy 1001 cancelled", "sell 1004 cancelled",
                                            "buy 999 cancelled", "sell 1002 cancelled"}));
        // The old quote is cancelled at once. The new one follows at the next book update
        // or whole second, as always.
        EXPECT_EQ(result.orders.at(0).finished.ns, up + 700);
        EXPECT_EQ(result.orders.at(2).finished.ns, up + 3 * kSecond + 700);
    }
}

TEST(AvellanedaStoikov, RejectsABadSignal) {
    const auto make = [](Signal signal) {
        const AvellanedaStoikov maker{{}, 1, 1s, std::make_shared<const Signal>(std::move(signal))};
    };
    const std::vector<Timestamp> times{Timestamp{1}, Timestamp{2}};
    EXPECT_NO_THROW(make({.times = times, .moves = {0, 0}}));
    EXPECT_THROW(make({.times = times, .moves = {0}}), std::invalid_argument);
    EXPECT_THROW(make({.times = {Timestamp{2}, Timestamp{2}}, .moves = {0, 0}}),
                 std::invalid_argument);
    EXPECT_THROW(make({.times = times, .moves = {0, std::nan("")}}), std::invalid_argument);
    EXPECT_THROW(make({.times = times, .moves = {0, 0}, .delay = std::chrono::nanoseconds{-1}}),
                 std::invalid_argument);
}

// Long 100, the model asks less than it would holding nothing, so it sells sooner.
TEST(AvellanedaStoikov, LeansAwayFromWhatItHolds) {
    const auto first_ask_after = [](bool sell_to_us) {
        Market market;
        market.add(10, 1, kBuy, 1000, 100).add(20, 2, kSell, 1010, 100);
        // The mid jumps by a cent and back each second: a variance of 1.
        for (std::uint64_t s = 0; s < 20; ++s) {
            const std::uint64_t now = s * kSecond + kSecond / 2;
            s % 2 == 0 ? market.add(now, 100 + s, kBuy, 1002, 100) : market.remove(now, 99 + s);
        }
        if (sell_to_us) {
            market.add(20 * kSecond + 100, 50, kSell, 990, 100).remove(20 * kSecond + 200, 50);
        }
        market.add(20 * kSecond + 300, 51, kBuy, 900, 1).system(90 * kSecond, 'M');
        AvellanedaStoikov maker{
            {.start = Timestamp{20 * kSecond}, .end = Timestamp{80 * kSecond}}, 0.05, 10s};
        const RunResult result = run_backtest({}, market.events(), maker);
        Price ask{};
        for (const OrderRecord& order : result.orders) {
            if (order.side == kSell && order.limit && order.sent.ns < 21 * kSecond) {
                ask = *order.limit;
            }
        }
        EXPECT_EQ(result.fills.empty(), !sell_to_us);
        return ask;
    };
    // The lean is 0.05 x 1 x 60 s = 3 cents.
    EXPECT_EQ(first_ask_after(false) - first_ask_after(true), Market::cents(3));
}

}  // namespace
}  // namespace lobsim::backtest
