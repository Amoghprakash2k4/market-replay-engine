#include "signal/features.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <random>

#include "../backtest/market.hpp"

namespace lobsim::signal {
namespace {

using namespace std::chrono_literals;
using backtest::Market;
using backtest::MarketEvent;

constexpr auto kBuy = Side::Buy;
constexpr auto kSell = Side::Sell;
constexpr std::uint64_t kMs = 1'000'000;
constexpr std::uint64_t kSecond = 1'000 * kMs;

FeatureRow row_at(const Market& market, std::uint64_t ns) {
    return extract_features(market.events(), Timestamp{ns}, Timestamp{ns}, 1s).at(0);
}

// The three steps worked by hand in the M7 lesson: +300, +300 and +100.
TEST(OrderFlow, MatchesTheLesson) {
    const TopOfBook start{
        .bid = Price{355'300}, .ask = Price{355'400}, .bid_qty = 500, .ask_qty = 400};
    TopOfBook one = start;
    one.bid_qty = 800;
    TopOfBook two = one;
    two.ask_qty = 100;
    TopOfBook three = two;
    three.ask = Price{355'500};
    three.ask_qty = 600;
    EXPECT_EQ(order_flow(start, one), 300);
    EXPECT_EQ(order_flow(one, two), 300);
    EXPECT_EQ(order_flow(two, three), 100);
    // The other way round everything has the opposite sign.
    EXPECT_EQ(order_flow(one, start), -300);
    EXPECT_EQ(order_flow(three, two), -100);
}

TEST(OrderFlow, CountsANewBidPriceInFull) {
    const TopOfBook low{.bid = Price{100}, .ask = Price{900}, .bid_qty = 70, .ask_qty = 5};
    const TopOfBook high{.bid = Price{200}, .ask = Price{900}, .bid_qty = 30, .ask_qty = 5};
    EXPECT_EQ(order_flow(low, high), 30);
    EXPECT_EQ(order_flow(high, low), -30);
}

// Bids 300 at 10.00 and 100 at 9.99, asks 100 at 10.02 and 500 at 10.03.
Market quiet_market() {
    Market market;
    market.add(1, 1, kBuy, 1000, 300).add(2, 2, kBuy, 999, 100);
    market.add(3, 3, kSell, 1002, 100).add(4, 4, kSell, 1003, 500);
    return market;
}

TEST(Features, WorkedByHand) {
    Market market = quiet_market();
    // Someone buys 40 from the offer, then someone sells 50 to the bid.
    market.execute(20 * kSecond, 3, 40).execute(20 * kSecond + 300 * kMs, 1, 50);
    // A better bid: the mid goes from 10.01 to 10.015.
    market.add(20 * kSecond + 850 * kMs, 5, kBuy, 1001, 200);
    const FeatureRow row = row_at(market, 20 * kSecond + 900 * kMs);
    ASSERT_TRUE(row.valid);
    EXPECT_EQ(row.twice_mid, Market::cents(2003));
    EXPECT_DOUBLE_EQ(row.imbalance_1, (200.0 - 60) / 260);
    EXPECT_DOUBLE_EQ(row.imbalance_3, (550.0 - 560) / 1110);
    EXPECT_DOUBLE_EQ(row.imbalance_5, row.imbalance_3);
    EXPECT_EQ(row.ofi_100ms, 200);
    EXPECT_EQ(row.ofi_500ms, 200);
    EXPECT_EQ(row.ofi_1s, 200 - 50 + 40);
    EXPECT_DOUBLE_EQ(row.spread_ticks, 1);
    EXPECT_DOUBLE_EQ(row.return_1s, 0.5);
    EXPECT_DOUBLE_EQ(row.return_10s, 0.5);
    EXPECT_EQ(row.signed_volume_1s, 40 - 50);
    EXPECT_DOUBLE_EQ(row.volatility_10s, 0.5);
}

TEST(Features, ImbalanceCountsOnlyItsLevels) {
    Market market;
    for (std::uint64_t i = 0; i < 6; ++i) {
        const auto away = static_cast<std::int64_t>(i);
        market.add(i, 1 + i, kBuy, 1000 - away, 100);
        market.add(i, 11 + i, kSell, 1001 + away, i < 1 ? 100 : (i < 3 ? 200 : 400));
    }
    const FeatureRow row = row_at(market, 20 * kSecond);
    EXPECT_DOUBLE_EQ(row.imbalance_1, 0);
    EXPECT_DOUBLE_EQ(row.imbalance_3, (300.0 - 500) / 800);
    EXPECT_DOUBLE_EQ(row.imbalance_5, (500.0 - 1300) / 1800);
}

TEST(Features, AWindowStartsInsideAndEndsBefore) {
    Market market = quiet_market();
    market.add(20 * kSecond, 5, kBuy, 1000, 70);
    EXPECT_EQ(row_at(market, 20 * kSecond).ofi_1s, 0);  // Not yet known.
    EXPECT_EQ(row_at(market, 20 * kSecond + 1).ofi_1s, 70);
    EXPECT_EQ(row_at(market, 21 * kSecond).ofi_1s, 70);  // Exactly 1 s old: just inside.
    EXPECT_EQ(row_at(market, 21 * kSecond + 1).ofi_1s, 0);
}

TEST(Features, NeedTenSecondsOfAnOpenTwoSidedMarket) {
    Market market = quiet_market();  // Both sides from 3 ns.
    EXPECT_FALSE(row_at(market, 10 * kSecond).valid);
    EXPECT_TRUE(row_at(market, 10 * kSecond + 3).valid);
    market.state(20 * kSecond, 'H').state(30 * kSecond, 'T');
    EXPECT_FALSE(row_at(market, 25 * kSecond).valid);
    EXPECT_FALSE(row_at(market, 39 * kSecond).valid);
    EXPECT_TRUE(row_at(market, 41 * kSecond).valid);
    // An empty side starts the wait again.
    market.remove(50 * kSecond, 3).remove(50 * kSecond, 4);
    market.add(51 * kSecond, 5, kSell, 1002, 10);
    EXPECT_FALSE(row_at(market, 50 * kSecond + 1).valid);
    EXPECT_FALSE(row_at(market, 60 * kSecond).valid);
    EXPECT_TRUE(row_at(market, 62 * kSecond).valid);
}

TEST(Features, IgnoreHiddenAndAuctionTrades) {
    Market market = quiet_market();
    market.hidden(20 * kSecond, 1001, 500).auction(20 * kSecond + 1, 3, 40, 1002);
    EXPECT_EQ(row_at(market, 20 * kSecond + 2).signed_volume_1s, 0);
}

TEST(Features, RejectBadTimes) {
    const Market market;
    EXPECT_THROW(static_cast<void>(extract_features(market.events(), {}, {}, 0s)),
                 std::invalid_argument);
    EXPECT_THROW(
        static_cast<void>(extract_features(market.events(), Timestamp{2}, Timestamp{1}, 1s)),
        std::invalid_argument);
}

// Orders come, trade and go at random times, always with a far-away order on each side so
// that the market stays two-sided.
Market random_market(unsigned seed, std::uint64_t seconds) {
    std::mt19937 rng{seed};
    Market market;
    market.add(1, 1, kBuy, 900, 100).add(2, 2, kSell, 1100, 100);
    struct Resting {
        Side side = kBuy;
        std::int64_t price = 0;
        Qty qty = 0;
    };
    std::map<OrderId, Resting> live;
    std::int64_t mid = 1000;
    OrderId next = 3;
    for (std::uint64_t now = 10; now < seconds * kSecond; now += rng() % (40 * kMs)) {
        if (rng() % 10 == 0) {
            mid += static_cast<std::int64_t>(rng() % 3) - 1;
        }
        std::erase_if(live, [&](const auto& entry) {
            const auto& [id, order] = entry;
            const bool crossed = order.side == kBuy ? order.price >= mid : order.price <= mid;
            if (crossed) {
                market.execute(now, id, order.qty);
            }
            return crossed;
        });
        if (live.size() < 12 || rng() % 2 == 0) {
            const Side side = rng() % 2 == 0 ? kBuy : kSell;
            const auto away = static_cast<std::int64_t>(1 + rng() % 4);
            const Resting order{.side = side,
                                .price = side == kBuy ? mid - away : mid + away,
                                .qty = static_cast<Qty>(100 * (1 + rng() % 5))};
            market.add(now, next, order.side, order.price, order.qty);
            live.emplace(next++, order);
        } else {
            const auto chosen = std::next(live.begin(), static_cast<long>(rng() % live.size()));
            market.remove(now, chosen->first);
            live.erase(chosen);
        }
    }
    return market;
}

void expect_same(const FeatureRow& a, const FeatureRow& b) {
    ASSERT_EQ(a.time, b.time);
    ASSERT_EQ(a.valid, b.valid);
    ASSERT_EQ(a.twice_mid, b.twice_mid);
    ASSERT_EQ(a.imbalance_1, b.imbalance_1);
    ASSERT_EQ(a.imbalance_3, b.imbalance_3);
    ASSERT_EQ(a.imbalance_5, b.imbalance_5);
    ASSERT_EQ(a.ofi_100ms, b.ofi_100ms);
    ASSERT_EQ(a.ofi_500ms, b.ofi_500ms);
    ASSERT_EQ(a.ofi_1s, b.ofi_1s);
    ASSERT_EQ(a.spread_ticks, b.spread_ticks);
    ASSERT_EQ(a.return_1s, b.return_1s);
    ASSERT_EQ(a.return_10s, b.return_10s);
    ASSERT_EQ(a.signed_volume_1s, b.signed_volume_1s);
    ASSERT_EQ(a.volatility_10s, b.volatility_10s);
}

// The leakage test. Two markets are the same until a moment, and different from that very
// nanosecond on. Nothing up to and including that moment may differ.
TEST(FeaturesProperty, NeverDependOnTheFuture) {
    std::size_t later_rows_differ = 0;
    for (unsigned seed = 1; seed <= 10; ++seed) {
        const std::vector<MarketEvent> day = random_market(seed, 40).events();
        const std::size_t cut = day.size() * 3 / 4;
        // A sample exactly at the first changed event is the hardest case.
        const Timestamp moment = backtest::time_of(day[cut]);
        std::vector<MarketEvent> changed(day.begin(), day.begin() + static_cast<long>(cut));
        while (!changed.empty() && backtest::time_of(changed.back()) == moment) {
            changed.pop_back();
        }
        Market other;
        for (std::uint64_t i = 0; i < 200; ++i) {
            other.add(moment.ns + i * kMs, 1'000'000 + i, i % 2 == 0 ? kBuy : kSell,
                      i % 2 == 0 ? 950 : 1050, 7'777);
        }
        // Without its opening message.
        changed.insert(changed.end(), other.events().begin() + 1, other.events().end());
        for (const auto interval : {100ms, 7ms}) {
            const auto step =
                static_cast<std::uint64_t>(std::chrono::nanoseconds{interval}.count());
            const Timestamp first{moment.ns - 100 * step};
            const auto a = extract_features(day, first, moment, interval);
            const auto b = extract_features(changed, first, moment, interval);
            ASSERT_EQ(a.size(), 101U);
            ASSERT_EQ(a.back().time, moment);
            for (std::size_t i = 0; i < a.size(); ++i) {
                ASSERT_NO_FATAL_FAILURE(expect_same(a[i], b[i])) << "seed " << seed;
            }
        }
        const Timestamp later{moment.ns + kSecond / 2};
        later_rows_differ += extract_features(day, later, later, 1s).at(0).ofi_1s !=
                                     extract_features(changed, later, later, 1s).at(0).ofi_1s
                                 ? 1
                                 : 0;
    }
    EXPECT_GT(later_rows_differ, 5U);  // Otherwise the futures weren't different.
}

// Windows summed bit by bit must match the obvious way: from the rows themselves.
TEST(FeaturesProperty, WindowsAddUp) {
    for (unsigned seed = 1; seed <= 5; ++seed) {
        const Market market = random_market(seed, 60);
        const auto rows = extract_features(market.events(), Timestamp{15 * kSecond},
                                           Timestamp{55 * kSecond}, 100ms);
        ASSERT_EQ(rows.size(), 401U);
        for (std::size_t i = 100; i < rows.size(); ++i) {
            ASSERT_TRUE(rows[i].valid);
            std::int64_t half_second = 0;
            std::int64_t second = 0;
            for (std::size_t back = 0; back < 10; ++back) {
                half_second += back < 5 ? rows[i - back].ofi_100ms : 0;
                second += rows[i - back].ofi_100ms;
            }
            ASSERT_EQ(rows[i].ofi_500ms, half_second);
            ASSERT_EQ(rows[i].ofi_1s, second);
            const auto change = [&](std::size_t steps) {
                return static_cast<double>(rows[i].twice_mid.raw - rows[i - steps].twice_mid.raw) /
                       200;
            };
            ASSERT_DOUBLE_EQ(rows[i].return_1s, change(10));
            ASSERT_DOUBLE_EQ(rows[i].return_10s, change(100));
            ASSERT_GE(rows[i].volatility_10s * 1.0001,
                      std::abs(rows[i].return_10s) / std::sqrt(10'000));
        }
    }
}

}  // namespace
}  // namespace lobsim::signal
