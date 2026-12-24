#include "common/types.hpp"

#include <gtest/gtest.h>

namespace lobsim {
namespace {

TEST(Side, OppositeSwapsSides) {
    EXPECT_EQ(opposite(Side::Buy), Side::Sell);
    EXPECT_EQ(opposite(Side::Sell), Side::Buy);
}

TEST(Types, HaveWireFormatWidths) {
    EXPECT_EQ(sizeof(Qty), 4U);
    EXPECT_EQ(sizeof(OrderId), 8U);
    EXPECT_EQ(sizeof(Side), 1U);
}

}  // namespace
}  // namespace lobsim
