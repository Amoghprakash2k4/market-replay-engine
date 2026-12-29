#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <vector>

#include "backtest/market_event.hpp"

namespace lobsim::signal {

// What the market looked like just before `time`: it knows of every event earlier than
// that moment and of none at or after it. A window of 1 s covers [time - 1 s, time).
struct FeatureRow {
    Timestamp time;
    // False if a side of the book is empty, trading is halted, or less than 10 s of
    // history exist. The rest is then zero.
    bool valid = false;
    Price twice_mid{};

    // (bid shares - ask shares) / (both), over the best 1, 3 and 5 levels. From -1 to 1.
    double imbalance_1 = 0;
    double imbalance_3 = 0;
    double imbalance_5 = 0;
    // Order flow imbalance at the best prices (Cont, Kukanov and Stoikov), in shares.
    std::int64_t ofi_100ms = 0;
    std::int64_t ofi_500ms = 0;
    std::int64_t ofi_1s = 0;
    double spread_ticks = 0;
    // Change of the mid price, in cents.
    double return_1s = 0;
    double return_10s = 0;
    // Shares bought at the ask minus shares sold at the bid. No hidden trades: ITCH
    // doesn't tell who started them.
    std::int64_t signed_volume_1s = 0;
    // Square root of the summed squared changes of the mid, in cents.
    double volatility_10s = 0;
};

// The best price and the shares there, on both sides.
struct TopOfBook {
    Price bid;
    Price ask;
    std::int64_t bid_qty = 0;
    std::int64_t ask_qty = 0;
};

// What one change adds to the order flow imbalance: above zero for more demand or less
// supply.
[[nodiscard]] std::int64_t order_flow(const TopOfBook& before, const TopOfBook& after);

// One row every `interval` from `start` up to and including `end`.
[[nodiscard]] std::vector<FeatureRow> extract_features(
    std::span<const backtest::MarketEvent> events, Timestamp start, Timestamp end,
    std::chrono::nanoseconds interval);

}  // namespace lobsim::signal
