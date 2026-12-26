#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "book/order_book.hpp"

namespace lobsim::book {

// The slow, obviously-correct book: every live order in one vector, in the order
// they joined their queues. No lookup, no levels, no cached totals, so it can't
// share a bookkeeping bug with OrderBook.
class ReferenceBook {
public:
    BookResult add(OrderId id, Side side, Price price, Qty qty) {
        if (qty == 0) {
            return BookResult::ZeroQty;
        }
        if (find(id) != nullptr) {
            return BookResult::DuplicateOrder;
        }
        orders_.push_back({.id = id, .side = side, .price = price, .qty = qty});
        return BookResult::Ok;
    }

    BookResult reduce(OrderId id, Qty qty) {
        if (qty == 0) {
            return BookResult::ZeroQty;
        }
        for (Order& order : orders_) {
            if (order.id == id) {
                if (qty > order.qty) {
                    return BookResult::NotEnoughQty;
                }
                order.qty -= qty;
                std::erase_if(orders_, [](const Order& o) { return o.qty == 0; });
                return BookResult::Ok;
            }
        }
        return BookResult::UnknownOrder;
    }

    BookResult remove(OrderId id) {
        return std::erase_if(orders_, [id](const Order& o) { return o.id == id; }) == 1
                   ? BookResult::Ok
                   : BookResult::UnknownOrder;
    }

    BookResult replace(OrderId old_id, OrderId new_id, Price price, Qty qty) {
        if (qty == 0) {
            return BookResult::ZeroQty;
        }
        const Order* const old = find(old_id);
        if (old == nullptr) {
            return BookResult::UnknownOrder;
        }
        if (find(new_id) != nullptr) {
            return BookResult::DuplicateOrder;
        }
        const Side side = old->side;
        remove(old_id);
        return add(new_id, side, price, qty);
    }

    [[nodiscard]] const std::vector<Order>& orders() const { return orders_; }

    [[nodiscard]] const Order* find(OrderId id) const {
        const auto it = std::ranges::find(orders_, id, &Order::id);
        return it == orders_.end() ? nullptr : &*it;
    }

    // Best first.
    [[nodiscard]] std::vector<LevelSummary> depth(Side side) const {
        std::map<Price, LevelSummary> levels;
        for (const Order& order : orders_) {
            if (order.side == side) {
                LevelSummary& level = levels[order.price];
                level.price = order.price;
                level.qty += order.qty;
                ++level.orders;
            }
        }
        std::vector<LevelSummary> out;
        out.reserve(levels.size());
        for (const auto& [price, level] : levels) {
            out.push_back(level);
        }
        if (side == Side::Buy) {
            std::ranges::reverse(out);
        }
        return out;
    }

    [[nodiscard]] std::uint64_t shares_ahead(const Order& target) const {
        std::uint64_t ahead = 0;
        for (const Order& order : orders_) {
            if (order.id == target.id) {
                break;
            }
            if (order.side == target.side && order.price == target.price) {
                ahead += order.qty;
            }
        }
        return ahead;
    }

private:
    std::vector<Order> orders_;
};

}  // namespace lobsim::book
