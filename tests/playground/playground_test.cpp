#include <gtest/gtest.h>

#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

#include "book/book_builder.hpp"
#include "demo.hpp"
#include "itch/reader.hpp"
#include "market.hpp"

namespace lobsim::playground {
namespace {

bool contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

std::string at(double seconds) {
    return std::to_string(kOpen + static_cast<std::uint64_t>(seconds * kSecond));
}

// The number after `name` in our JSON, from the first place after `start`.
double number(const std::string& text, const std::string& name, std::size_t start = 0) {
    const std::string field = '"' + name + "\":";
    const std::size_t found = text.find(field, start);
    if (found == std::string::npos) {
        throw std::out_of_range("no " + field);
    }
    const std::size_t digits = text.find_first_not_of('[', found + field.size());
    return std::stod(text.substr(digits));
}

TEST(MarketTest, TheSameSeedGivesTheSameBytes) {
    EXPECT_EQ(make_market(7, 2), make_market(7, 2));
    EXPECT_NE(make_market(7, 2), make_market(8, 2));
}

TEST(MarketTest, EveryMarketPassesTheEnginesChecks) {
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        book::BookBuilder builder;
        const auto feed = make_market(seed, 5);
        EXPECT_EQ(itch::Parser{feed}.run(builder).status, itch::ParseStatus::Complete);
        builder.check_all();
        EXPECT_TRUE(builder.problems().empty()) << "seed " << seed;
        EXPECT_GT(builder.stats().executions, 10U) << "seed " << seed;
    }
}

TEST(MarketTest, ATradeCanEndInTheMiddleOfAQueue) {
    book::OrderBook book;
    Timestamp last{};
    int trades = 0;
    int ended_inside = 0;
    const auto events = backtest::load_day(make_market(1, 10), "DEMO");
    for (std::size_t i = 0; i + 1 < events.size(); ++i) {
        const auto* const now = std::get_if<itch::ExecuteOrder>(&events[i]);
        if (now == nullptr) {
            backtest::update_book(book, events[i]);
            continue;
        }
        const book::Order order = *book.find(now->id);
        backtest::update_book(book, events[i]);
        trades += now->header.time != last ? 1 : 0;
        last = now->header.time;
        if (backtest::time_of(events[i + 1]) != now->header.time &&
            book.qty_at(order.side, order.price) > 0) {
            ++ended_inside;
        }
    }
    EXPECT_GT(ended_inside, trades / 4);
}

TEST(DemoTest, GoingBackInTimeShowsTheSameBookAgain) {
    Demo demo{1, 3};
    const Timestamp early{kOpen + 30 * kSecond};
    const std::string first = demo.view(early);
    EXPECT_NE(demo.view(Timestamp{kOpen + 120 * kSecond}), first);
    EXPECT_EQ(demo.view(early), first);
}

TEST(DemoTest, TheBookIncludesWhatHappensAtThatVeryMoment) {
    Demo demo{1, 3};
    const std::string late = demo.view(Timestamp{kOpen + 120 * kSecond});
    const Timestamp trade{static_cast<std::uint64_t>(number(late, "trades"))};
    const std::string before = demo.view(Timestamp{trade.ns - 1});
    EXPECT_GT(number(demo.view(trade), "messages"), number(before, "messages"));
}

TEST(DemoTest, TheSimpleRuleNeverFillsLaterAndSometimesFillsFirst) {
    int first = 0;
    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        Demo demo{seed, 5};
        const auto bid =
            static_cast<int>(number(demo.view(Timestamp{kOpen + 60 * kSecond}), "bids"));
        const std::string answer = demo.orders(at(60) + " B " + std::to_string(bid) + " 100 0");
        const std::size_t queue = answer.find("\"queue\"");
        const double simple_end = number(answer, "finished");
        const double queue_end = number(answer, "finished", queue);
        if (simple_end == 0) {
            EXPECT_EQ(queue_end, 0) << seed;
        } else if (queue_end == 0 || queue_end > simple_end) {
            ++first;
        } else {
            EXPECT_EQ(queue_end, simple_end) << seed;
        }
    }
    EXPECT_GT(first, 0);
}

TEST(DemoTest, GainsAreAFewCentsAndTheSimpleRuleFillsMore) {
    const std::string answer = Demo{1, 30}.backtest(5000);
    const std::size_t queue = answer.find("\"queue\"");
    EXPECT_GT(number(answer, "complete"), number(answer, "complete", queue));
    EXPECT_GT(number(answer, "mark_outs"), number(answer, "mark_outs", queue));
    EXPECT_LT(std::abs(number(answer, "mark_outs")), 2.0);
    EXPECT_LT(std::abs(number(answer, "mark_outs", queue)), 2.0);
}

TEST(DemoTest, AnOrderThatTradesOnArrivalFillsUnderBothRules) {
    const Demo demo{1, 3};
    const std::string answer = demo.orders(at(60) + " B 510000 100 0");
    const std::size_t queue = answer.find("\"queue\"");
    ASSERT_NE(queue, std::string::npos);
    EXPECT_TRUE(contains(answer.substr(0, queue), R"("status":"filled","filled":100)"));
    EXPECT_TRUE(contains(answer.substr(queue), R"("status":"filled","filled":100)"));
}

TEST(DemoTest, ACancelledOrderFarFromTheMarketNeverFills) {
    const Demo demo{1, 3};
    const std::string answer = demo.orders(at(60) + " B 400000 100 " + at(90));
    EXPECT_FALSE(contains(answer, R"("status":"filled")"));
    EXPECT_TRUE(contains(answer, R"("status":"cancelled","filled":0)"));
    EXPECT_GE(number(answer, "finished"), std::stod(at(90)));
}

TEST(DemoTest, ADamagedRequestIsRefused) {
    const Demo demo{1, 1};
    EXPECT_THROW((void)demo.orders("1 Q 500000 100 0"), std::invalid_argument);
    EXPECT_THROW((void)demo.orders("1 B much 100 0"), std::invalid_argument);
    EXPECT_THROW((void)check_feed(1, 1, "nonsense"), std::invalid_argument);
}

TEST(FeedTest, HealthyFeedsRaiseNoAlarm) {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        EXPECT_TRUE(contains(check_feed(seed, 2, "none"), R"("caught":false)")) << seed;
    }
}

TEST(FeedTest, ACutFeedIsAlwaysNoticed) {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const std::string answer = check_feed(seed, 2, "cut");
        EXPECT_TRUE(contains(answer, R"("caught":true)")) << seed;
        EXPECT_TRUE(contains(answer, R"("stopped":true)")) << seed;
    }
}

TEST(FeedTest, ALostMessageIsGoneAndUsuallyNoticed) {
    int caught = 0;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const std::string answer = check_feed(seed, 2, "lost");
        EXPECT_EQ(number(answer, "messages"), number(check_feed(seed, 2, "none"), "messages") - 1);
        caught += contains(answer, R"("caught":true)") ? 1 : 0;
    }
    EXPECT_GE(caught, 10);
}

// An add that comes twice repeats an order id, and anything else that comes twice uses up
// shares that aren't there, unless only part of an order was executed.
TEST(FeedTest, AMessageSentTwiceIsNearlyAlwaysNoticed) {
    int caught = 0;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        caught += contains(check_feed(seed, 2, "twice"), R"("caught":true)") ? 1 : 0;
    }
    EXPECT_GE(caught, 18);
}

}  // namespace
}  // namespace lobsim::playground
