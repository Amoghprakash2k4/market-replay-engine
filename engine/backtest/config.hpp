#pragma once

#include <chrono>
#include <cstdint>

#include "common/price.hpp"

namespace lobsim::backtest {

// How the simulator decides that a waiting order has traded.
enum class FillModel : std::uint8_t {
    // Completely, as soon as the market touches its price. Wrong on purpose: this
    // is what many simple backtesters do.
    Naive,
    // Only after everyone ahead of it in the queue has traded or left.
    QueueAware,
};

// Where in the queue a cancelled share was. Exact uses the order ids in ITCH. The
// others are the guesses you must make when a feed shows only level totals.
enum class CancelRule : std::uint8_t { Exact, AllAhead, Proportional, NoneAhead };

// Dollars per share, in Price units. A maker's order was waiting; a taker traded
// on arrival. The defaults are typical US figures, not one venue's price list.
struct Fees {
    Price maker_rebate{20};
    Price taker_fee{30};
};

struct Config {
    FillModel fill_model = FillModel::QueueAware;
    CancelRule cancel_rule = CancelRule::Exact;  // Used by QueueAware only.
    // Exchange to strategy, for market data.
    std::chrono::nanoseconds data_latency{0};
    // Strategy to exchange, for orders and cancels.
    std::chrono::nanoseconds order_latency{0};
    // Exchange to strategy, for acks and fills.
    std::chrono::nanoseconds response_latency{0};
    Fees fees{};
    // Zero: on_book_update runs after every change. Otherwise at most once per
    // interval of market time, at a multiple of it, and only if the book changed.
    std::chrono::nanoseconds book_update_interval{0};
    // How often to record position and P&L while the market is open.
    std::chrono::nanoseconds pnl_interval{std::chrono::seconds{1}};
};

}  // namespace lobsim::backtest
