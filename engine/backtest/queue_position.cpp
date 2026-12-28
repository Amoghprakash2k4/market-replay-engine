#include "backtest/queue_position.hpp"

#include <algorithm>

namespace lobsim::backtest {

QueuePosition::QueuePosition(CancelRule rule, const std::vector<book::Order>& queue) : rule_(rule) {
    for (const book::Order& order : queue) {
        ahead_ += order.qty;
        if (rule == CancelRule::Exact) {
            orders_.emplace_back(order.id, order.qty);
        }
    }
}

bool QueuePosition::leave(OrderId id, Qty qty) {
    const auto order = std::ranges::find(orders_, id, &std::pair<OrderId, Qty>::first);
    if (order == orders_.end()) {
        return false;
    }
    ahead_ -= qty;
    order->second -= qty;
    if (order->second == 0) {
        orders_.erase(order);
    }
    return true;
}

std::uint64_t QueuePosition::on_trade(OrderId id, Qty qty, std::uint64_t level_qty) {
    if (rule_ == CancelRule::Exact) {
        // An order behind us can trade while others are still ahead: the exchange
        // does this for 0.18% of executions. We don't claim those shares.
        return leave(id, qty) || ahead_ > 0 ? 0 : qty;
    }
    const std::uint64_t reached_us = qty - std::min<std::uint64_t>(ahead_, qty);
    ahead_ -= qty - reached_us;
    ahead_ = std::min(ahead_, level_qty);
    return reached_us;
}

void QueuePosition::on_cancel(OrderId id, Qty qty, std::uint64_t level_qty) {
    switch (rule_) {
        case CancelRule::Exact:
            leave(id, qty);
            return;
        case CancelRule::AllAhead:
            ahead_ -= std::min<std::uint64_t>(ahead_, qty);
            break;
        case CancelRule::Proportional: {
            // Rounded to the nearest share. Rounding down would ignore every small
            // cancel in a big queue.
            const std::uint64_t before = level_qty + qty;
            ahead_ -= std::min(ahead_, (qty * ahead_ + before / 2) / before);
            break;
        }
        case CancelRule::NoneAhead:
            break;
    }
    // Even a wrong guess can't leave more ahead of us than the level holds.
    ahead_ = std::min(ahead_, level_qty);
}

}  // namespace lobsim::backtest
