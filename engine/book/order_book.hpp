#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common/price.hpp"
#include "common/types.hpp"

namespace lobsim::book {

struct Order {
    OrderId id = 0;
    Side side = Side::Buy;
    Price price;
    Qty qty = 0;
};

struct LevelSummary {
    Price price;
    std::uint64_t qty = 0;  // 64-bit: many 32-bit orders can add up past 2^32.
    std::size_t orders = 0;

    friend bool operator==(const LevelSummary&, const LevelSummary&) = default;
};

// Why an operation was refused. A refused operation changes nothing.
enum class BookResult : std::uint8_t {
    Ok,
    UnknownOrder,
    DuplicateOrder,
    ZeroQty,
    NotEnoughQty,
};

// Full-depth order book for one symbol. This is the simple version whose job is
// to be right: FastOrderBook is the one to use, and is checked against this.
//
// It records what the exchange reports and never matches orders itself, so it
// doesn't stop a caller from adding a bid above the best ask.
class OrderBook {
public:
    OrderBook() = default;
    // A copy's lookup would hold iterators into the original's queues.
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    BookResult add(OrderId id, Side side, Price price, Qty qty);
    // Both keep the order's place in the queue, and remove it at zero.
    BookResult execute(OrderId id, Qty qty) { return reduce(id, qty); }
    BookResult cancel(OrderId id, Qty qty) { return reduce(id, qty); }
    BookResult remove(OrderId id);
    // Keeps the side, but joins the back of the queue even at the same price.
    BookResult replace(OrderId old_id, OrderId new_id, Price price, Qty qty);

    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;
    // Empty unless both sides have orders.
    [[nodiscard]] std::optional<Price> spread() const;
    // Best bid + best ask. The true mid can fall halfway between two integer
    // prices, so returning twice the mid keeps it exact without floating point.
    [[nodiscard]] std::optional<Price> twice_mid() const;
    // Up to `levels` price levels, best first.
    [[nodiscard]] std::vector<LevelSummary> depth(Side side, std::size_t levels) const;
    [[nodiscard]] std::uint64_t qty_at(Side side, Price price) const;
    // The orders waiting at a price, first in line first. A copy.
    [[nodiscard]] std::vector<Order> queue(Side side, Price price) const;

    // Null if unknown. Valid until the next change to the book.
    [[nodiscard]] const Order* find(OrderId id) const;
    // Shares that must trade or cancel before this order can fill, at its own
    // price only. Walks the queue, so it is O(orders ahead).
    [[nodiscard]] std::optional<std::uint64_t> shares_ahead(OrderId id) const;
    // Whether this order is the next to trade: first in line at the best price.
    [[nodiscard]] bool is_next_to_trade(OrderId id) const;
    [[nodiscard]] std::size_t order_count() const noexcept { return lookup_.size(); }

    // True if a bid is at or above an ask. In continuous trading the exchange
    // would have matched them, so this means the book is wrong.
    [[nodiscard]] bool is_crossed() const;
    // Checks every order and level against each other; O(orders). Returns a
    // description of the first problem, or empty if there is none.
    [[nodiscard]] std::string_view find_corruption() const;

private:
    // std::list, because removing from the middle is O(1) and leaves iterators
    // to every other order valid.
    struct Level {
        std::list<Order> queue;
        std::uint64_t qty = 0;
    };
    using Levels = std::map<Price, Level>;

    // Where an order lives, so finding it never searches a level or a queue.
    struct Location {
        Levels::iterator level;
        std::list<Order>::iterator order;
    };
    using Lookup = std::unordered_map<OrderId, Location>;

    [[nodiscard]] Levels& levels(Side side) { return side == Side::Buy ? bids_ : asks_; }
    [[nodiscard]] const Levels& levels(Side side) const {
        return side == Side::Buy ? bids_ : asks_;
    }
    BookResult reduce(OrderId id, Qty qty);
    void erase(Lookup::iterator entry);
    [[nodiscard]] std::string_view find_corruption(Side side, std::size_t& orders_seen) const;

    // Both ascending: the best bid is the last level, the best ask the first.
    Levels bids_;
    Levels asks_;
    Lookup lookup_;
};

}  // namespace lobsim::book
