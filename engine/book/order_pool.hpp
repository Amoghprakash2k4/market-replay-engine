#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lobsim::book {

// Orders and list links name each other by slot number, not pointer: half the
// size, and still valid after the pool grows.
using Slot = std::uint32_t;
inline constexpr Slot kNoSlot = 0xFFFF'FFFF;

// Fixed-size objects in one block of memory. Freed slots form a linked list
// through `next`, so taking and returning a slot is a few instructions and never
// calls the heap. T needs a `Slot next` member.
template <typename T>
class Pool {
public:
    explicit Pool(std::size_t capacity) { items_.reserve(capacity); }

    // Reuses the most recently freed slot, which is the likeliest to be cached.
    // Grows the block if every slot is taken: one slow call instead of a failure.
    [[nodiscard]] Slot take() {
        if (free_ == kNoSlot) {
            items_.emplace_back();
            return static_cast<Slot>(items_.size() - 1);
        }
        const Slot slot = free_;
        free_ = items_[slot].next;
        return slot;
    }
    void give_back(Slot slot) {
        items_[slot].next = free_;
        free_ = slot;
    }

    // A reference is valid until the next take().
    [[nodiscard]] T& operator[](Slot slot) { return items_[slot]; }
    [[nodiscard]] const T& operator[](Slot slot) const { return items_[slot]; }

private:
    std::vector<T> items_;
    Slot free_ = kNoSlot;
};

}  // namespace lobsim::book
