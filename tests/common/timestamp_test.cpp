#include "common/timestamp.hpp"

#include <gtest/gtest.h>

namespace lobsim {
namespace {

TEST(Timestamp, FormatsAsTimeOfDay) {
    EXPECT_EQ(to_string(Timestamp{0}), "00:00:00.000000000");
    EXPECT_EQ(to_string(Timestamp{34'200'000'000'000}), "09:30:00.000000000");
    EXPECT_EQ(to_string(Timestamp{57'599'999'999'999}), "15:59:59.999999999");
    EXPECT_EQ(to_string(Timestamp{1}), "00:00:00.000000001");
}

TEST(Timestamp, OrdersByTime) {
    EXPECT_LT(Timestamp{1}, Timestamp{2});
}

}  // namespace
}  // namespace lobsim
