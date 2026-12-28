#include "backtest/exchange.hpp"

#include <algorithm>
#include <limits>

namespace lobsim::backtest {

namespace {

// Whether an order on `side` at `a` trades before one at `b`.
bool better(Side side, Price a, Price b) {
    return side == Side::Buy ? a > b : a < b;
}

// Whether a limit order on `side` accepts a trade at `price`.
bool accepts(Side side, Price limit, Price price) {
    return !better(side, price, limit);
}

}  // namespace

void Exchange::on_market(const MarketEvent& event) {
    const Timestamp now = time_of(event);
    // What the event does to our orders depends on the order it names, so look that
    // up before the book changes. A copy, because the change may destroy it.
    const auto existing = [&](OrderId id) {
        const book::Order* const order = book_.find(id);
        return order == nullptr ? book::Order{} : *order;
    };
    std::visit(
        Overloaded{
            [&](const itch::SystemEvent& m) {
                if (m.code == 'Q') {
                    in_hours_ = true;
                } else if (m.code == 'M') {
                    in_hours_ = false;
                    cancel_all(now);
                }
            },
            [&](const itch::TradingAction& m) {
                trading_ = m.state == 'T';
                if (!trading_) {
                    cancel_all(now);
                }
            },
            [&](const itch::AddOrder& m) {
                update_book(book_, event);
                on_arrival({.id = m.id, .side = m.side, .price = m.price, .qty = m.qty}, now);
            },
            [&](const itch::ExecuteOrder& m) {
                const book::Order order = existing(m.id);
                update_book(book_, event);
                on_execution(order, m.qty, order.price, false, now);
            },
            [&](const itch::ExecuteOrderWithPrice& m) {
                const book::Order order = existing(m.id);
                update_book(book_, event);
                on_execution(order, m.qty, m.price, !m.printable, now);
            },
            [&](const itch::CancelOrder& m) {
                const book::Order order = existing(m.id);
                update_book(book_, event);
                on_departure(order, m.cancelled_qty);
            },
            [&](const itch::DeleteOrder& m) {
                const book::Order order = existing(m.id);
                update_book(book_, event);
                on_departure(order, order.qty);
            },
            [&](const itch::ReplaceOrder& m) {
                const book::Order order = existing(m.old_id);
                update_book(book_, itch::DeleteOrder{.header = m.header, .id = m.old_id});
                on_departure(order, order.qty);
                update_book(book_, itch::AddOrder{.header = m.header,
                                                  .id = m.new_id,
                                                  .side = order.side,
                                                  .qty = m.qty,
                                                  .symbol = {},
                                                  .price = m.price,
                                                  .participant = {}});
                on_arrival({.id = m.new_id, .side = order.side, .price = m.price, .qty = m.qty},
                           now);
            },
            [&](const itch::NonCrossTrade& m) { on_hidden_trade(m); },
        },
        event);
}

void Exchange::on_execution(const book::Order& order, Qty qty, Price trade_price, bool auction,
                            Timestamp now) {
    if (auction) {
        // We take no part in auctions, but those ahead of us that did are gone.
        on_departure(order, qty);
    } else if (config_.fill_model == FillModel::Naive) {
        touch(Side::Buy, trade_price, now);
        touch(Side::Sell, trade_price, now);
    } else {
        offer(order.side, order.price, order.id, qty, FillReason::Through, now);
    }
}

void Exchange::on_departure(const book::Order& order, Qty qty) {
    for (Resting& r : resting_) {
        if (r.order->side == order.side && r.price == order.price) {
            r.queue.on_cancel(order.id, qty, book_.qty_at(order.side, order.price));
        }
    }
}

void Exchange::on_arrival(const book::Order& order, Timestamp now) {
    // It would have met our orders on the other side before joining the book.
    const Side ours = opposite(order.side);
    if (config_.fill_model == FillModel::Naive) {
        touch(ours, order.price, now);
    } else {
        offer(ours, order.price, order.id, order.qty, FillReason::Incoming, now);
    }
}

void Exchange::on_hidden_trade(const itch::NonCrossTrade& trade) {
    // ITCH doesn't say which side was hidden, so nobody can tell whether the shares
    // would have come to us. The queue model doesn't count on them.
    for (const Resting& r : resting_) {
        if (accepts(r.order->side, r.price, trade.price)) {
            r.order->hidden_qty += trade.qty;
        }
    }
    if (config_.fill_model == FillModel::Naive) {
        touch(Side::Buy, trade.price, trade.header.time);
        touch(Side::Sell, trade.price, trade.header.time);
    }
}

void Exchange::offer(Side side, Price price, OrderId id, Qty qty, FillReason beyond,
                     Timestamp now) {
    std::uint64_t left = qty;
    for (Resting& r : resting_) {
        OrderRecord& order = *r.order;
        if (order.side != side || !accepts(side, r.price, price)) {
            continue;
        }
        const std::uint64_t reached = r.queue.on_trade(id, qty, book_.qty_at(side, r.price));
        // Shares that one of our orders took can't also fill the next.
        const auto taken =
            static_cast<Qty>(std::min({reached, left, std::uint64_t{order.remaining()}}));
        if (taken > 0) {
            const bool same = r.price == price && beyond == FillReason::Through;
            fill(order, r.price, taken, Liquidity::Maker, same ? FillReason::Queue : beyond, now);
            left -= taken;
        }
    }
    remove_filled();
}

void Exchange::touch(Side side, Price price, Timestamp now) {
    for (const Resting& r : resting_) {
        if (r.order->side == side && accepts(side, r.price, price)) {
            fill(*r.order, r.price, r.order->remaining(), Liquidity::Maker, FillReason::Touch, now);
        }
    }
    remove_filled();
}

void Exchange::submit(OrderRecord& order, Timestamp now) {
    order.arrived = now;
    if (!is_open() || order.qty == 0 || (order.limit && *order.limit <= Price{0})) {
        finish(order, OrderStatus::Rejected, now);
        acknowledge(order, AckType::Rejected, now);
        return;
    }
    order.status = OrderStatus::Working;
    acknowledge(order, AckType::Accepted, now);
    take(order, now);
    if (order.remaining() == 0) {
        return;
    }
    if (order.limit) {
        rest(order, *order.limit);
    } else {
        finish(order, OrderStatus::Cancelled, now);
        acknowledge(order, AckType::Cancelled, now);
    }
}

void Exchange::take(OrderRecord& order, Timestamp now) {
    const Side other = opposite(order.side);
    const bool naive = config_.fill_model == FillModel::Naive;
    // The naive model believes the best level has as many shares as we want.
    const std::size_t levels = naive ? 1 : std::numeric_limits<std::size_t>::max();
    for (const book::LevelSummary& level : book_.depth(other, levels)) {
        if (order.remaining() == 0 ||
            (order.limit && !accepts(order.side, *order.limit, level.price))) {
            return;
        }
        const Qty qty =
            naive ? order.remaining()
                  : static_cast<Qty>(std::min<std::uint64_t>(level.qty, order.remaining()));
        fill(order, level.price, qty, Liquidity::Taker, FillReason::Took, now);
    }
}

void Exchange::rest(OrderRecord& order, Price price) {
    QueuePosition queue{config_.cancel_rule, book_.queue(order.side, price)};
    order.ahead_at_entry = queue.ahead();
    const auto behind = std::ranges::find_if(resting_, [&](const Resting& r) {
        return r.order->side == order.side && better(order.side, price, r.price);
    });
    resting_.insert(behind, {.order = &order, .price = price, .queue = std::move(queue)});
}

void Exchange::cancel(OurOrderId id, Timestamp now) {
    const auto found =
        std::ranges::find_if(resting_, [&](const Resting& r) { return r.order->id == id; });
    if (found == resting_.end()) {
        // Already filled, cancelled or refused: the cancel lost the race.
        reports_.emplace_back(Ack{.id = id, .type = AckType::CancelRejected, .time = now});
        return;
    }
    OrderRecord& order = *found->order;
    order.ahead_at_end = found->queue.ahead();
    resting_.erase(found);
    finish(order, OrderStatus::Cancelled, now);
    acknowledge(order, AckType::Cancelled, now);
}

void Exchange::cancel_all(Timestamp now) {
    while (!resting_.empty()) {
        cancel(resting_.front().order->id, now);
    }
}

void Exchange::fill(OrderRecord& order, Price price, Qty qty, Liquidity liquidity,
                    FillReason reason, Timestamp now) {
    order.filled += qty;
    reports_.emplace_back(Fill{.order = order.id,
                               .time = now,
                               .side = order.side,
                               .price = price,
                               .qty = qty,
                               .liquidity = liquidity,
                               .reason = reason,
                               .ahead_at_entry = order.ahead_at_entry});
    if (order.remaining() == 0) {
        finish(order, OrderStatus::Filled, now);
    }
}

void Exchange::finish(OrderRecord& order, OrderStatus status, Timestamp now) {
    order.status = status;
    order.finished = now;
}

void Exchange::acknowledge(const OrderRecord& order, AckType type, Timestamp now) {
    reports_.emplace_back(Ack{.id = order.id, .type = type, .time = now});
}

void Exchange::remove_filled() {
    std::erase_if(resting_, [](const Resting& r) { return r.order->remaining() == 0; });
}

}  // namespace lobsim::backtest
