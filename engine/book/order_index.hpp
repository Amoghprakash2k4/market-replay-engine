#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <vector>

#include "book/order_pool.hpp"
#include "common/types.hpp"

namespace lobsim::book {

// Order id -> slot, as a plain array with one place per id. Nasdaq hands ids out
// in rising order from near zero and about 45% of them appear in the feed, so
// this needs no hashing and orders added together sit together in memory.
//
// The price is 4 bytes per possible id: 1.2 GB for a full day. An open-addressing
// hash table needs 64 MB but was much slower; RESULTS.md has both.
class OrderIndex {
public:
    // Ids below `expected_ids` never cause an allocation.
    explicit OrderIndex(std::size_t expected_ids) : slots_(expected_ids, kNoSlot) {}

    // kNoSlot if the id is unknown.
    [[nodiscard]] Slot find(OrderId id) const { return id < slots_.size() ? slots_[id] : kNoSlot; }

    // False, changing nothing, if the id is already there. Throws
    // std::length_error for an id no real day reaches, rather than trying to
    // allocate an absurd array.
    bool insert(OrderId id, Slot slot) {
        if (id >= slots_.size()) {
            grow(id);
        }
        if (slots_[id] != kNoSlot) {
            return false;
        }
        slots_[id] = slot;
        return true;
    }

    void erase(OrderId id) { slots_[id] = kNoSlot; }

private:
    static constexpr OrderId kMaxId = OrderId{1} << 32U;

    void grow(OrderId id) {
        if (id > kMaxId) {
            throw std::length_error("order id too large for the index");
        }
        slots_.resize(std::max<std::size_t>(id + 1, slots_.size() * 2), kNoSlot);
    }

    std::vector<Slot> slots_;
};

}  // namespace lobsim::book
