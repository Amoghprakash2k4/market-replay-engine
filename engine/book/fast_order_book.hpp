#pragma once

#include <cstddef>
#include <cstdint>
#include <memory_resource>
#include <optional>
#include <string_view>
#include <vector>

#include "book/order_book.hpp"
#include "book/order_index.hpp"
#include "book/order_pool.hpp"
#include "book/price_ladder.hpp"
#include "common/price.hpp"
#include "common/types.hpp"
#include "itch/messages.hpp"

namespace lobsim::book {

// An order and its links to its neighbours in the queue, in one 32-byte object, so
// following a link or unlinking never touches a separate list node.
struct QueuedOrder {
    OrderId id = 0;
    Price price;
    Qty qty = 0;
    Slot next = kNoSlot;
    Slot prev = kNoSlot;
    itch::StockLocate owner = 0;
    Side side = Side::Buy;
};

// How much memory to set aside before the first message. Going over any of these
// is safe but costs one slow message while the memory grows.
struct Capacity {
    std::size_t orders = 0;      // Live at the same time.
    std::size_t order_ids = 0;   // Highest id expected, plus one.
    std::size_t far_levels = 0;  // Price levels outside every book's window.
};

// Enough for the busiest day we have: 308,631,072 was its highest id.
inline constexpr Capacity kFullDay{
    .orders = std::size_t{1} << 22U, .order_ids = 320'000'000, .far_levels = std::size_t{1} << 18U};

// Memory shared by the books of every stock.
struct BookStorage {
    explicit BookStorage(Capacity capacity)
        : orders(capacity.orders),
          index(capacity.order_ids),
          far_memory(kBytesPerLevel * (capacity.far_levels + 1)) {}

    Pool<QueuedOrder> orders;
    OrderIndex index;
    // The pool recycles map nodes. It takes its own memory from one big block, so
    // a new record number of far levels doesn't reach the heap.
    std::pmr::monotonic_buffer_resource far_memory;
    std::pmr::unsynchronized_pool_resource far_levels{&far_memory};

private:
    // A map node is about 80 bytes; the pool sets aside more than it hands out.
    static constexpr std::size_t kBytesPerLevel = 256;
};

// The order book for real use: the same operations and answers as OrderBook, which
// documents them, and no heap allocation once its storage is big enough. The
// property test holds both to the same reference.
//
// Books of different stocks share one storage, so an order id must be unique
// across all of them, as it is in ITCH.
class FastOrderBook {
public:
    // The storage must outlive the book.
    FastOrderBook(BookStorage& storage, itch::StockLocate owner)
        : storage_(storage),
          bids_(Side::Buy, &storage.far_levels),
          asks_(Side::Sell, &storage.far_levels),
          owner_(owner) {}
    FastOrderBook(const FastOrderBook&) = delete;
    FastOrderBook& operator=(const FastOrderBook&) = delete;

    BookResult add(OrderId id, Side side, Price price, Qty qty);
    BookResult execute(OrderId id, Qty qty) { return reduce(id, qty); }
    BookResult cancel(OrderId id, Qty qty) { return reduce(id, qty); }
    BookResult remove(OrderId id);
    BookResult replace(OrderId old_id, OrderId new_id, Price price, Qty qty);

    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;
    [[nodiscard]] std::optional<Price> spread() const;
    [[nodiscard]] std::optional<Price> twice_mid() const;
    [[nodiscard]] std::vector<LevelSummary> depth(Side side, std::size_t levels) const;
    [[nodiscard]] std::uint64_t qty_at(Side side, Price price) const;
    // A copy, unlike OrderBook::find: the stored order has a different layout.
    [[nodiscard]] std::optional<Order> find(OrderId id) const;
    [[nodiscard]] std::optional<std::uint64_t> shares_ahead(OrderId id) const;
    [[nodiscard]] bool is_next_to_trade(OrderId id) const;
    [[nodiscard]] std::size_t order_count() const noexcept { return order_count_; }
    [[nodiscard]] bool is_crossed() const;
    [[nodiscard]] std::string_view find_corruption() const;

private:
    [[nodiscard]] PriceLadder& levels(Side side) { return side == Side::Buy ? bids_ : asks_; }
    [[nodiscard]] const PriceLadder& levels(Side side) const {
        return side == Side::Buy ? bids_ : asks_;
    }
    [[nodiscard]] Slot slot_of(OrderId id) const;
    BookResult reduce(OrderId id, Qty qty);
    void erase(Slot slot);
    [[nodiscard]] std::string_view find_corruption(Side side, std::size_t& orders_seen) const;
    [[nodiscard]] std::string_view find_corruption(Side side, Price price,
                                                   const FastLevel& level) const;

    BookStorage& storage_;
    PriceLadder bids_;
    PriceLadder asks_;
    std::size_t order_count_ = 0;
    itch::StockLocate owner_;
};

}  // namespace lobsim::book
