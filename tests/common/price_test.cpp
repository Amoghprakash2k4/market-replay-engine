#include "common/price.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <random>

namespace lobsim {
namespace {

constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

TEST(PriceFormat, AlwaysShowsFourDecimals) {
    EXPECT_EQ(to_string(Price{0}), "0.0000");
    EXPECT_EQ(to_string(Price{1}), "0.0001");
    EXPECT_EQ(to_string(Price{1'900'000}), "190.0000");
    EXPECT_EQ(to_string(Price{1'902'505}), "190.2505");
}

TEST(PriceFormat, KeepsSignWhenWholePartIsZero) {
    EXPECT_EQ(to_string(Price{-1}), "-0.0001");
    EXPECT_EQ(to_string(Price{-15'000}), "-1.5000");
}

TEST(PriceFormat, HandlesExtremes) {
    EXPECT_EQ(to_string(Price{kMax}), "922337203685477.5807");
    EXPECT_EQ(to_string(Price{kMin}), "-922337203685477.5808");
}

TEST(PriceParse, AcceptsZeroToFourDecimals) {
    EXPECT_EQ(parse_price("190"), Price{1'900'000});
    EXPECT_EQ(parse_price("190.2"), Price{1'902'000});
    EXPECT_EQ(parse_price("190.25"), Price{1'902'500});
    EXPECT_EQ(parse_price("190.2505"), Price{1'902'505});
    EXPECT_EQ(parse_price("-0.0001"), Price{-1});
}

TEST(PriceParse, RejectsMalformedText) {
    for (const char* text : {"", "-", ".", ".5", "5.", "1.2.3", "+1", "--1", " 1", "1 ", "1e3",
                             "1,000", "abc", "1.-5", "$5"}) {
        EXPECT_EQ(parse_price(text), std::nullopt) << '"' << text << '"';
    }
}

TEST(PriceParse, RejectsMorePrecisionThanItCanStore) {
    EXPECT_EQ(parse_price("1.00001"), std::nullopt);
    EXPECT_EQ(parse_price("1.00000"), std::nullopt);
}

TEST(PriceParse, RejectsOverflowExactlyAtTheLimit) {
    EXPECT_EQ(parse_price("922337203685477.5807"), Price{kMax});
    EXPECT_EQ(parse_price("922337203685477.5808"), std::nullopt);
    EXPECT_EQ(parse_price("-922337203685477.5808"), Price{kMin});
    EXPECT_EQ(parse_price("-922337203685477.5809"), std::nullopt);
    EXPECT_EQ(parse_price("922337203685478"), std::nullopt);
    EXPECT_EQ(parse_price("99999999999999999999999999"), std::nullopt);
}

TEST(PriceParse, RoundTripsRandomPrices) {
    std::mt19937_64 rng{42};  // Fixed seed, so a failure is repeatable.
    std::uniform_int_distribution<std::int64_t> any{kMin, kMax};
    for (int i = 0; i < 10'000; ++i) {
        const Price price{any(rng)};
        ASSERT_EQ(parse_price(to_string(price)), price) << price.raw;
    }
}

TEST(Price, ComparesAndSubtractsExactly) {
    const Price bid{1'900'000};
    const Price ask{1'900'100};
    EXPECT_LT(bid, ask);
    EXPECT_EQ(ask - bid, Price{100});
    EXPECT_EQ(bid - ask, Price{-100});
    EXPECT_EQ(bid + Price{100}, ask);
}

// The reason prices are integers, as an executable fact.
TEST(Price, AddsTenCentsExactlyWhereDoubleDoesNot) {
    double as_double = 0.0;
    Price as_price{0};
    for (int i = 0; i < 10; ++i) {
        as_double += 0.1;
        as_price = as_price + Price{1'000};
    }
    EXPECT_NE(as_double, 1.0);
    EXPECT_EQ(as_price, parse_price("1"));
}

}  // namespace
}  // namespace lobsim
