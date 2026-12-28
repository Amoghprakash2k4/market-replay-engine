#include "backtest/simulator.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <functional>
#include <random>
#include <sstream>
#include <string>

#include "backtest/results.hpp"
#include "backtest/strategies.hpp"
#include "market.hpp"

namespace lobsim::backtest {
namespace {

using namespace std::chrono_literals;

constexpr auto kBuy = Side::Buy;
constexpr auto kSell = Side::Sell;

// Writes down everything it is told, and acts when `act` says so.
class Recorder : public Strategy {
public:
    void on_start(OrderGateway& gateway, const BookView& book) override {
        gateway_ = &gateway;
        book_ = &book;
        for (const std::uint64_t time : timers) {
            gateway.set_timer(Timestamp{time});
        }
    }
    void on_book_update(const BookView& book, Timestamp now) override {
        note("book " + price(book.best_bid()) + "/" + price(book.best_ask()), now);
        if (on_book) {
            on_book(*gateway_, book);
        }
    }
    void on_trade(const MarketTrade& t) override {
        note("trade " + std::to_string(t.qty) + (t.hidden ? " hidden" : ""), gateway_->now());
    }
    void on_fill(const Fill& f) override { note("fill " + std::to_string(f.qty), gateway_->now()); }
    void on_order_ack(const Ack& ack) override {
        note("ack " + std::to_string(static_cast<int>(ack.type)), gateway_->now());
    }
    void on_timer(Timestamp now) override {
        note("timer", now);
        if (on_time) {
            on_time(*gateway_, *book_);
        }
    }

    std::vector<std::uint64_t> timers;
    std::function<void(OrderGateway&, const BookView&)> on_book;
    std::function<void(OrderGateway&, const BookView&)> on_time;
    std::vector<std::string> log;

private:
    static std::string price(std::optional<Price> p) { return p ? to_string(*p) : "-"; }
    void note(const std::string& what, Timestamp now) {
        log.push_back(std::to_string(now.ns) + " " + what);
    }

    OrderGateway* gateway_ = nullptr;
    const BookView* book_ = nullptr;
};

TEST(Simulator, EveryLegOfTheTripTakesItsOwnTime) {
    Market market;
    market.add(100, 1, kSell, 1001, 500).system(10'000, 'S');
    Recorder strategy;
    strategy.on_book = [](OrderGateway& gateway, const BookView&) {
        gateway.send_market(kBuy, 10);
    };
    const RunResult result =
        run_backtest({.data_latency = 7ns, .order_latency = 20ns, .response_latency = 300ns},
                     market.events(), strategy);
    EXPECT_EQ(strategy.log,
              (std::vector<std::string>{"107 book -/10.0100", "427 ack 0", "427 fill 10"}));
    ASSERT_EQ(result.orders.size(), 1U);
    EXPECT_EQ(result.orders.at(0).sent.ns, 107U);
    EXPECT_EQ(result.orders.at(0).arrived.ns, 127U);
    EXPECT_EQ(result.fills.at(0).time.ns, 127U);
}

// The offer at 10.01 is gone 10 us after it appears. With a delay of 50 us we can
// see it, but not catch it.
TEST(Simulator, LatencyMakesUsMissWhatIsGone) {
    Market market;
    market.add(1'000, 1, kSell, 1001, 100).remove(11'000, 1);
    market.add(11'000, 2, kSell, 1009, 100).system(1'000'000, 'S');
    const auto paid = [&](std::chrono::nanoseconds latency) {
        Recorder strategy;
        bool sent = false;
        strategy.on_book = [&](OrderGateway& gateway, const BookView&) {
            if (!sent) {
                gateway.send_market(kBuy, 100);
                sent = true;
            }
        };
        return run_backtest({.order_latency = latency}, market.events(), strategy)
            .fills.at(0)
            .price;
    };
    EXPECT_EQ(paid(0us), Market::cents(1001));
    EXPECT_EQ(paid(5us), Market::cents(1001));
    EXPECT_EQ(paid(50us), Market::cents(1009));
}

TEST(Simulator, ACancelCanLoseTheRace) {
    Market market;
    market.add(10, 1, kBuy, 1000, 100).add(200, 2, kBuy, 999, 1);
    market.execute(230, 1, 100).add(240, 3, kSell, 1000, 100).system(10'000, 'S');
    const auto filled = [&](std::chrono::nanoseconds latency) {
        Recorder strategy;
        strategy.timers = {20, 210};
        OurOrderId id = 0;
        strategy.on_time = [&](OrderGateway& gateway, const BookView&) {
            if (id == 0) {
                id = gateway.send_limit(kBuy, Market::cents(1000), 100);
            } else {
                gateway.cancel(id);
            }
        };
        return run_backtest({.order_latency = latency}, market.events(), strategy)
            .orders.at(0)
            .filled;
    };
    EXPECT_EQ(filled(10ns), 0U);
    EXPECT_EQ(filled(50ns), 100U);
}

TEST(Simulator, WeNeverWinATie) {
    Market market;
    // Both arrive at 100: the market's order must be ahead of ours.
    market.add(10, 1, kBuy, 999, 1).add(100, 2, kBuy, 1000, 300).system(10'000, 'S');
    Recorder strategy;
    strategy.timers = {50};
    strategy.on_time = [](OrderGateway& gateway, const BookView&) {
        gateway.send_limit(kBuy, Market::cents(1000), 100);
    };
    const RunResult result = run_backtest({.order_latency = 50ns}, market.events(), strategy);
    EXPECT_EQ(result.orders.at(0).ahead_at_entry, 300U);
}

// A strategy that keeps the book it was given and looks at it later still finds
// only what has reached it by then.
TEST(LookAhead, TheBookNeverShowsWhatHasNotArrived) {
    Market market;
    market.add(100, 1, kSell, 1001, 100).remove(200, 1).add(200, 2, kSell, 1050, 100);
    market.system(10'000, 'S');
    Recorder strategy;
    strategy.timers = {199, 249, 251};
    std::vector<std::optional<Price>> seen;
    strategy.on_time = [&](OrderGateway&, const BookView& book) {
        seen.push_back(book.best_ask());
    };
    static_cast<void>(run_backtest({.data_latency = 50ns}, market.events(), strategy));
    EXPECT_EQ(seen, (std::vector<std::optional<Price>>{Market::cents(1001), Market::cents(1001),
                                                       Market::cents(1050)}));
}

TEST(LookAhead, ATimerInThePastDoesNotTurnBackTime) {
    Market market;
    market.add(100, 1, kSell, 1001, 100).system(10'000, 'S');
    Recorder strategy;
    strategy.timers = {500};
    bool asked = false;
    strategy.on_time = [&](OrderGateway& gateway, const BookView&) {
        if (!asked) {
            asked = true;
            gateway.set_timer(Timestamp{1});
        }
    };
    static_cast<void>(run_backtest({}, market.events(), strategy));
    EXPECT_EQ(strategy.log.back(), "500 timer");
    EXPECT_EQ(strategy.log.size(), 3U);
}

// A random market around 10.00, and a strategy that trades at random in it.
std::vector<MarketEvent> random_market(unsigned seed, int steps) {
    std::mt19937 rng{seed};
    Market market;
    std::vector<OrderId> live;
    for (int step = 1; step <= steps; ++step) {
        const auto now = static_cast<std::uint64_t>(step) * 100;
        const auto id = static_cast<OrderId>(step);
        if (live.size() < 20 || rng() % 2 == 0) {
            const bool buy = rng() % 2 == 0;
            const auto away = static_cast<std::int64_t>(1 + rng() % 5);
            market.add(now, id, buy ? kBuy : kSell, buy ? 1000 - away : 1000 + away, 100);
            live.push_back(id);
        } else {
            const auto picked = live.begin() + static_cast<std::ptrdiff_t>(rng() % live.size());
            rng() % 2 == 0 ? market.execute(now, *picked, 100) : market.remove(now, *picked);
            live.erase(picked);
        }
    }
    return market.events();
}

std::vector<std::string> random_trading(const std::vector<MarketEvent>& events) {
    std::mt19937 rng{7};
    Recorder strategy;
    strategy.on_book = [&](OrderGateway& gateway, const BookView& book) {
        const Side side = rng() % 2 == 0 ? kBuy : kSell;
        const auto price = side == kBuy ? book.best_bid() : book.best_ask();
        if (price && rng() % 3 == 0) {
            gateway.cancel(gateway.send_limit(side, *price, 50) / 2 + 1);
        }
    };
    static_cast<void>(
        run_backtest({.data_latency = 150ns, .order_latency = 250ns, .response_latency = 50ns},
                     events, strategy));
    return strategy.log;
}

// The strongest look-ahead check: two days that differ only after some moment must
// look identical to the strategy, and make it act identically, until then.
TEST(LookAhead, ChangingTheFutureDoesNotChangeThePast) {
    const std::vector<MarketEvent> day = random_market(1, 3'000);
    std::vector<MarketEvent> other(day.begin(), day.begin() + 1'500);
    const std::vector<std::string> full = random_trading(day);
    other.push_back(itch::SystemEvent{.header = {.time = Timestamp{10'000'000}}, .code = 'M'});
    const std::vector<std::string> cut = random_trading(other);
    const std::uint64_t last_shared = time_of(day[1'499]).ns;
    std::size_t compared = 0;
    for (; compared < cut.size() && std::stoull(cut[compared]) <= last_shared; ++compared) {
        ASSERT_EQ(cut[compared], full.at(compared));
    }
    EXPECT_GT(compared, 1'500U);
}

TEST(Simulator, TheSameInputGivesTheSameResult) {
    const std::vector<MarketEvent> day = random_market(2, 3'000);
    EXPECT_EQ(random_trading(day), random_trading(day));
}

TEST(Simulator, RefusesBadInput) {
    Recorder strategy;
    Market market;
    EXPECT_THROW(static_cast<void>(run_backtest({.order_latency = -1ns}, {}, strategy)),
                 std::invalid_argument);
    EXPECT_THROW(static_cast<void>(run_backtest({.pnl_interval = 0ns}, {}, strategy)),
                 std::invalid_argument);
    market.system(100, 'S').system(99, 'S');
    EXPECT_THROW(static_cast<void>(run_backtest({}, market.events(), strategy)),
                 std::invalid_argument);
}

// The worked example in the M4 lesson, first without fees.
TEST(Account, ValuesWhatIsHeldAtTheMidPrice) {
    Account account;
    const Fill buy{.side = kBuy, .price = Market::cents(19'000), .qty = 100};
    const Fill sell{
        .side = kSell, .price = Market::cents(19'005), .qty = 60, .liquidity = Liquidity::Taker};
    account.apply(buy, {.maker_rebate = Price{0}, .taker_fee = Price{0}});
    account.apply(sell, {.maker_rebate = Price{0}, .taker_fee = Price{0}});
    const Price twice_mid{3'800'400};
    EXPECT_EQ(account.position, 40);
    EXPECT_EQ(account.profit(twice_mid), Price{38'000});  // $3.80

    Account with_fees;
    with_fees.apply(buy, {.maker_rebate = Price{20}, .taker_fee = Price{30}});
    with_fees.apply(sell, {.maker_rebate = Price{20}, .taker_fee = Price{30}});
    EXPECT_EQ(with_fees.fees, Price{-200});  // 60 x 30 paid, 100 x 20 received.
    EXPECT_EQ(with_fees.profit(twice_mid), Price{38'000 + 200});
}

// Bids of 100 behind 500 shares, of which 200 trade: the naive model fills us, the
// queue model doesn't. Then both sell what they have.
TEST(Strategies, JoinBestBidFillsOnlyInTheNaiveModel) {
    Market market;
    market.add(10, 1, kBuy, 1000, 500).add(10, 2, kSell, 1002, 500);
    market.execute(150, 1, 200).system(10'000, 'M');
    const auto run = [&](FillModel model) {
        JoinBestBid strategy{
            {.start = Timestamp{100}, .end = Timestamp{200}, .every = 1'000ns}, 500ns, 100};
        return run_backtest({.fill_model = model}, market.events(), strategy);
    };
    const RunResult naive = run(FillModel::Naive);
    ASSERT_EQ(naive.fills.size(), 2U);
    EXPECT_EQ(naive.fills.at(0).reason, FillReason::Touch);
    EXPECT_EQ(naive.fills.at(1).side, kSell);
    EXPECT_EQ(naive.account.position, 0);

    const RunResult queue = run(FillModel::QueueAware);
    EXPECT_TRUE(queue.fills.empty());
    ASSERT_EQ(queue.orders.size(), 1U);
    EXPECT_EQ(queue.orders.at(0).status, OrderStatus::Cancelled);
    EXPECT_EQ(queue.orders.at(0).ahead_at_entry, 500U);
    EXPECT_EQ(queue.orders.at(0).ahead_at_end, 300U);
}

TEST(Strategies, CrossSpreadPaysTheSpreadEachRoundTrip) {
    Market market;
    market.add(10, 1, kBuy, 1000, 500).add(10, 2, kSell, 1002, 500).system(10'000, 'M');
    CrossSpread strategy{{.start = Timestamp{100}, .end = Timestamp{1'500}, .every = 1'000ns}, 100};
    const Config free{.fees = {.maker_rebate = Price{0}, .taker_fee = Price{0}}};
    const RunResult result = run_backtest(free, market.events(), strategy);
    EXPECT_EQ(result.fills.size(), 2U);
    EXPECT_EQ(result.account.position, 0);
    EXPECT_EQ(result.profit(), Price{-20'000});
}

TEST(Results, WritesOneRowPerRecord) {
    Market market;
    market.add(10, 1, kBuy, 1000, 500).add(10, 2, kSell, 1002, 500).system(3'000, 'M');
    CrossSpread strategy{{.start = Timestamp{100}, .end = Timestamp{1'500}, .every = 1'000ns}, 100};
    const RunResult result = run_backtest({.pnl_interval = 1'000ns}, market.events(), strategy);
    const std::filesystem::path directory =
        std::filesystem::path{testing::TempDir()} /
        ("lobsim_results_" + std::to_string(std::random_device{}()));
    write_csv(result, directory);
    const auto read = [&](const char* name) {
        const std::ifstream in{directory / name};
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    };
    EXPECT_EQ(read("fills.csv"),
              "time_ns,order,side,price,qty,liquidity,reason,ahead_at_entry\n"
              "100,1,buy,10.0200,100,taker,took,0\n"
              "1100,2,sell,10.0000,100,taker,took,0\n");
    EXPECT_EQ(read("acks.csv"), "time_ns,order,type\n100,1,accepted\n1100,2,accepted\n");
    // At the open, every microsecond, and at the close. $2 of spread, 60c of fees.
    EXPECT_EQ(read("pnl.csv"),
              "time_ns,position,profit\n0,0,0.0000\n1000,100,-1.3000\n"
              "2000,0,-2.6000\n3000,0,-2.6000\n");
    EXPECT_NE(read("orders.csv").find("1,buy,market,,100,100,filled,100,100,100,0,0,0\n"),
              std::string::npos);
    std::filesystem::remove_all(directory);
}

}  // namespace
}  // namespace lobsim::backtest
