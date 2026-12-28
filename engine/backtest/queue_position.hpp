#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "backtest/config.hpp"
#include "book/order_book.hpp"

namespace lobsim::backtest {

// How many shares stand between one of our orders and its first fill.
//
// Every call describes a change to the level our order waits in, after the change
// was made. `level_qty` is the level's new total.
class QueuePosition {
public:
    QueuePosition() = default;
    // Joins the back, behind everyone in `queue`.
    QueuePosition(CancelRule rule, const std::vector<book::Order>& queue);

    [[nodiscard]] std::uint64_t ahead() const noexcept { return ahead_; }

    // `qty` of order `id` traded, at our price or a worse one. Returns how many of
    // those shares would have reached us.
    [[nodiscard]] std::uint64_t on_trade(OrderId id, Qty qty, std::uint64_t level_qty);
    // `qty` of order `id` left our level without trading.
    void on_cancel(OrderId id, Qty qty, std::uint64_t level_qty);

private:
    // Exact rule only. Returns false if the order isn't ahead of us.
    bool leave(OrderId id, Qty qty);

    CancelRule rule_ = CancelRule::Exact;
    std::uint64_t ahead_ = 0;
    // Exact rule only: the orders ahead and what is left of each.
    std::vector<std::pair<OrderId, Qty>> orders_;
};

}  // namespace lobsim::backtest
