#include "book/order_book.hpp"

#include <iterator>

namespace lobsim::book {

BookResult OrderBook::add(OrderId id, Side side, Price price, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    if (lookup_.contains(id)) {
        return BookResult::DuplicateOrder;
    }
    const auto level = levels(side).try_emplace(price).first;
    std::list<Order>& queue = level->second.queue;
    queue.push_back({.id = id, .side = side, .price = price, .qty = qty});
    level->second.qty += qty;
    lookup_.emplace(id, Location{.level = level, .order = std::prev(queue.end())});
    return BookResult::Ok;
}

BookResult OrderBook::reduce(OrderId id, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const auto entry = lookup_.find(id);
    if (entry == lookup_.end()) {
        return BookResult::UnknownOrder;
    }
    Order& order = *entry->second.order;
    if (qty > order.qty) {
        return BookResult::NotEnoughQty;
    }
    if (qty == order.qty) {
        erase(entry);
        return BookResult::Ok;
    }
    order.qty -= qty;
    entry->second.level->second.qty -= qty;
    return BookResult::Ok;
}

BookResult OrderBook::remove(OrderId id) {
    const auto entry = lookup_.find(id);
    if (entry == lookup_.end()) {
        return BookResult::UnknownOrder;
    }
    erase(entry);
    return BookResult::Ok;
}

BookResult OrderBook::replace(OrderId old_id, OrderId new_id, Price price, Qty qty) {
    // Check everything first, so a refused replace doesn't lose the old order.
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const auto entry = lookup_.find(old_id);
    if (entry == lookup_.end()) {
        return BookResult::UnknownOrder;
    }
    if (lookup_.contains(new_id)) {
        return BookResult::DuplicateOrder;
    }
    const Side side = entry->second.order->side;
    erase(entry);
    return add(new_id, side, price, qty);
}

void OrderBook::erase(Lookup::iterator entry) {
    const Location location = entry->second;
    const Side side = location.order->side;
    Level& level = location.level->second;
    level.qty -= location.order->qty;
    level.queue.erase(location.order);
    if (level.queue.empty()) {
        levels(side).erase(location.level);
    }
    lookup_.erase(entry);
}

std::optional<Price> OrderBook::best_bid() const {
    return bids_.empty() ? std::nullopt : std::optional{bids_.rbegin()->first};
}

std::optional<Price> OrderBook::best_ask() const {
    return asks_.empty() ? std::nullopt : std::optional{asks_.begin()->first};
}

std::optional<Price> OrderBook::spread() const {
    if (bids_.empty() || asks_.empty()) {
        return std::nullopt;
    }
    return asks_.begin()->first - bids_.rbegin()->first;
}

std::optional<Price> OrderBook::twice_mid() const {
    if (bids_.empty() || asks_.empty()) {
        return std::nullopt;
    }
    return asks_.begin()->first + bids_.rbegin()->first;
}

std::vector<LevelSummary> OrderBook::depth(Side side, std::size_t max_levels) const {
    std::vector<LevelSummary> out;
    const auto collect = [&](auto first, auto last) {
        for (; first != last && out.size() < max_levels; ++first) {
            out.push_back({.price = first->first,
                           .qty = first->second.qty,
                           .orders = first->second.queue.size()});
        }
    };
    if (side == Side::Buy) {
        collect(bids_.rbegin(), bids_.rend());
    } else {
        collect(asks_.begin(), asks_.end());
    }
    return out;
}

std::uint64_t OrderBook::qty_at(Side side, Price price) const {
    const auto level = levels(side).find(price);
    return level == levels(side).end() ? 0 : level->second.qty;
}

std::vector<Order> OrderBook::queue(Side side, Price price) const {
    const auto level = levels(side).find(price);
    if (level == levels(side).end()) {
        return {};
    }
    return {level->second.queue.begin(), level->second.queue.end()};
}

const Order* OrderBook::find(OrderId id) const {
    const auto entry = lookup_.find(id);
    return entry == lookup_.end() ? nullptr : &*entry->second.order;
}

std::optional<std::uint64_t> OrderBook::shares_ahead(OrderId id) const {
    const auto entry = lookup_.find(id);
    if (entry == lookup_.end()) {
        return std::nullopt;
    }
    std::uint64_t ahead = 0;
    for (const Order& order : entry->second.level->second.queue) {
        if (order.id == id) {
            break;
        }
        ahead += order.qty;
    }
    return ahead;
}

bool OrderBook::is_next_to_trade(OrderId id) const {
    const Order* const order = find(id);
    if (order == nullptr) {
        return false;
    }
    const Level& best = order->side == Side::Buy ? bids_.rbegin()->second : asks_.begin()->second;
    return best.queue.front().id == id;
}

bool OrderBook::is_crossed() const {
    return !bids_.empty() && !asks_.empty() && bids_.rbegin()->first >= asks_.begin()->first;
}

std::string_view OrderBook::find_corruption() const {
    std::size_t orders_seen = 0;
    for (const Side side : {Side::Buy, Side::Sell}) {
        if (const std::string_view problem = find_corruption(side, orders_seen); !problem.empty()) {
            return problem;
        }
    }
    // Every queued order was found in the lookup, so equal counts mean the
    // lookup has no entry without a queued order.
    return orders_seen == lookup_.size() ? "" : "lookup has an order that is in no queue";
}

std::string_view OrderBook::find_corruption(Side side, std::size_t& orders_seen) const {
    for (const auto& [price, level] : levels(side)) {
        if (level.queue.empty()) {
            return "empty price level";
        }
        std::uint64_t total = 0;
        for (const Order& order : level.queue) {
            if (order.qty == 0) {
                return "order with no shares";
            }
            if (order.side != side || order.price != price) {
                return "order in the wrong level";
            }
            if (find(order.id) != &order) {
                return "queued order missing from the lookup";
            }
            total += order.qty;
            ++orders_seen;
        }
        if (total != level.qty) {
            return "level total doesn't match its orders";
        }
    }
    return "";
}

}  // namespace lobsim::book
