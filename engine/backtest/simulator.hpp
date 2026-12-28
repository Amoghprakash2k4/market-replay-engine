#pragma once

#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "backtest/config.hpp"
#include "backtest/market_event.hpp"
#include "backtest/orders.hpp"
#include "backtest/strategy.hpp"

namespace lobsim::backtest {

// Our holdings, in the same integer units as prices.
struct Account {
    std::int64_t position = 0;  // Negative when short.
    Price cash{};               // Before fees.
    Price fees{};               // Paid. Negative if rebates exceed fees.

    void apply(const Fill& fill, const Fees& rates);
    // Profit after fees, valuing the shares at the mid price.
    [[nodiscard]] Price profit(Price twice_mid) const;
};

struct PnlPoint {
    Timestamp time{};
    std::int64_t position = 0;
    Price profit{};
};

struct RunResult {
    std::deque<OrderRecord> orders;  // By id: the first is order 1.
    std::vector<Ack> acks;           // By time at the exchange, as are fills.
    std::vector<Fill> fills;
    std::vector<PnlPoint> pnl;  // One per interval while open, and one at the close.
    Account account{};
    // The last mid price while the market was open, times two. Values what's left.
    Price twice_mid{};

    [[nodiscard]] Price profit() const { return account.profit(twice_mid); }
};

// Replays the events through a simulated exchange with `strategy` trading on it.
// The same inputs always give the same result.
//
// At equal times the market goes first, then its delivery to the strategy, then
// what we sent, in the order it was sent. So we never win a tie.
//
// The run ends with the last market event. Anything still on its way then is
// dropped. Throws std::invalid_argument for a negative latency, an interval that
// isn't positive, or events that are out of order or don't fit the book.
[[nodiscard]] RunResult run_backtest(const Config& config, std::span<const MarketEvent> events,
                                     Strategy& strategy);

struct MidPoint {
    Timestamp time{};
    Price twice_mid{};
};

// Every change of the mid price while the market was open. For judging a strategy
// after a run: a strategy that saw this would be looking ahead.
[[nodiscard]] std::vector<MidPoint> mid_prices(std::span<const MarketEvent> events);

}  // namespace lobsim::backtest
