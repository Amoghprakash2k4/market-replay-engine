#include "book/fast_order_book.hpp"

namespace lobsim::book {

Slot FastOrderBook::slot_of(OrderId id) const {
    const Slot slot = storage_.index.find(id);
    // The lookup is shared, so the order might belong to another stock.
    return slot != kNoSlot && storage_.orders[slot].owner == owner_ ? slot : kNoSlot;
}

BookResult FastOrderBook::add(OrderId id, Side side, Price price, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const Slot slot = storage_.orders.take();
    if (!storage_.index.insert(id, slot)) {
        storage_.orders.give_back(slot);
        return BookResult::DuplicateOrder;
    }
    FastLevel& level = levels(side).open(price);
    storage_.orders[slot] = {.id = id,
                             .price = price,
                             .qty = qty,
                             .next = kNoSlot,
                             .prev = level.back,
                             .owner = owner_,
                             .side = side};
    if (level.back == kNoSlot) {
        level.front = slot;
    } else {
        storage_.orders[level.back].next = slot;
    }
    level.back = slot;
    level.qty += qty;
    ++level.orders;
    ++order_count_;
    return BookResult::Ok;
}

BookResult FastOrderBook::reduce(OrderId id, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const Slot slot = slot_of(id);
    if (slot == kNoSlot) {
        return BookResult::UnknownOrder;
    }
    QueuedOrder& order = storage_.orders[slot];
    if (qty > order.qty) {
        return BookResult::NotEnoughQty;
    }
    if (qty == order.qty) {
        erase(slot);
        return BookResult::Ok;
    }
    order.qty -= qty;
    levels(order.side).at(order.price).qty -= qty;
    return BookResult::Ok;
}

BookResult FastOrderBook::remove(OrderId id) {
    const Slot slot = slot_of(id);
    if (slot == kNoSlot) {
        return BookResult::UnknownOrder;
    }
    erase(slot);
    return BookResult::Ok;
}

BookResult FastOrderBook::replace(OrderId old_id, OrderId new_id, Price price, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const Slot slot = slot_of(old_id);
    if (slot == kNoSlot) {
        return BookResult::UnknownOrder;
    }
    if (storage_.index.find(new_id) != kNoSlot) {
        return BookResult::DuplicateOrder;
    }
    const Side side = storage_.orders[slot].side;
    erase(slot);
    return add(new_id, side, price, qty);
}

void FastOrderBook::erase(Slot slot) {
    const QueuedOrder& order = storage_.orders[slot];
    PriceLadder& ladder = levels(order.side);
    FastLevel& level = ladder.at(order.price);
    (order.prev == kNoSlot ? level.front : storage_.orders[order.prev].next) = order.next;
    (order.next == kNoSlot ? level.back : storage_.orders[order.next].prev) = order.prev;
    level.qty -= order.qty;
    if (--level.orders == 0) {
        ladder.close(order.price);
    }
    storage_.index.erase(order.id);
    storage_.orders.give_back(slot);
    --order_count_;
}

std::optional<Price> FastOrderBook::best_bid() const {
    return bids_.empty() ? std::nullopt : std::optional{bids_.best()};
}

std::optional<Price> FastOrderBook::best_ask() const {
    return asks_.empty() ? std::nullopt : std::optional{asks_.best()};
}

std::optional<Price> FastOrderBook::spread() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    return bid && ask ? std::optional{*ask - *bid} : std::nullopt;
}

std::optional<Price> FastOrderBook::twice_mid() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    return bid && ask ? std::optional{*ask + *bid} : std::nullopt;
}

std::vector<LevelSummary> FastOrderBook::depth(Side side, std::size_t max_levels) const {
    std::vector<LevelSummary> out;
    if (max_levels > 0) {
        levels(side).visit([&](Price price, const FastLevel& level) {
            out.push_back({.price = price, .qty = level.qty, .orders = level.orders});
            return out.size() < max_levels;
        });
    }
    return out;
}

std::uint64_t FastOrderBook::qty_at(Side side, Price price) const {
    const FastLevel* const level = levels(side).find(price);
    return level == nullptr ? 0 : level->qty;
}

std::optional<Order> FastOrderBook::find(OrderId id) const {
    const Slot slot = slot_of(id);
    if (slot == kNoSlot) {
        return std::nullopt;
    }
    const QueuedOrder& order = storage_.orders[slot];
    return Order{.id = order.id, .side = order.side, .price = order.price, .qty = order.qty};
}

std::optional<std::uint64_t> FastOrderBook::shares_ahead(OrderId id) const {
    const Slot slot = slot_of(id);
    if (slot == kNoSlot) {
        return std::nullopt;
    }
    std::uint64_t ahead = 0;
    for (Slot s = storage_.orders[slot].prev; s != kNoSlot; s = storage_.orders[s].prev) {
        ahead += storage_.orders[s].qty;
    }
    return ahead;
}

bool FastOrderBook::is_next_to_trade(OrderId id) const {
    const Slot slot = slot_of(id);
    if (slot == kNoSlot) {
        return false;
    }
    const QueuedOrder& order = storage_.orders[slot];
    return order.prev == kNoSlot &&
           order.price == (order.side == Side::Buy ? best_bid() : best_ask());
}

bool FastOrderBook::is_crossed() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    return bid && ask && *bid >= *ask;
}

std::string_view FastOrderBook::find_corruption() const {
    std::size_t orders_seen = 0;
    for (const Side side : {Side::Buy, Side::Sell}) {
        if (const std::string_view problem = find_corruption(side, orders_seen); !problem.empty()) {
            return problem;
        }
    }
    return orders_seen == order_count_ ? "" : "order count doesn't match the queues";
}

std::string_view FastOrderBook::find_corruption(Side side, std::size_t& orders_seen) const {
    std::string_view problem = levels(side).find_corruption();
    if (!problem.empty()) {
        return problem;
    }
    levels(side).visit([&](Price price, const FastLevel& level) {
        problem = find_corruption(side, price, level);
        orders_seen += level.orders;
        return problem.empty();
    });
    return problem;
}

std::string_view FastOrderBook::find_corruption(Side side, Price price,
                                                const FastLevel& level) const {
    std::uint64_t total = 0;
    std::uint32_t count = 0;
    Slot previous = kNoSlot;
    for (Slot slot = level.front; slot != kNoSlot; slot = storage_.orders[slot].next) {
        const QueuedOrder& order = storage_.orders[slot];
        if (order.qty == 0) {
            return "order with no shares";
        }
        if (order.side != side || order.price != price) {
            return "order in the wrong level";
        }
        if (order.prev != previous) {
            return "broken queue link";
        }
        if (slot_of(order.id) != slot) {
            return "queued order missing from the lookup";
        }
        total += order.qty;
        ++count;
        previous = slot;
    }
    if (previous != level.back) {
        return "level doesn't end at its last order";
    }
    return total == level.qty && count == level.orders ? ""
                                                       : "level total doesn't match its orders";
}

}  // namespace lobsim::book
