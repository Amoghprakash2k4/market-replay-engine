#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory_resource>
#include <string_view>
#include <vector>

#include "book/order_pool.hpp"
#include "common/price.hpp"
#include "common/types.hpp"

namespace lobsim::book {

struct FastLevel {
    Slot front = kNoSlot;
    Slot back = kNoSlot;
    std::uint64_t qty = 0;
    std::uint32_t orders = 0;
};

// One side's price levels. Levels near the best price sit in an array with one
// place per tick, so finding one is arithmetic instead of a tree search. The few
// orders far away go to a map, as would a price between ticks.
//
// Prices are handled as ranks: the raw price for asks, and its negative for bids.
// A lower rank is always a better price, so one piece of code serves both sides.
class PriceLadder {
public:
    PriceLadder(Side side, std::pmr::memory_resource* memory)
        : window_(kWindow), far_(memory), sign_(side == Side::Buy ? -1 : 1) {}

    // The level, created empty if there is none. The caller must put an order in
    // it. The reference is valid until the next open() or close().
    FastLevel& open(Price price) {
        const std::int64_t rank = price.raw * sign_;
        std::size_t at = index(price.raw);
        if (rank < best_) {
            // Follow the market: a new best outside the window moves the window.
            if (at >= kWindow && on_tick(price.raw)) {
                recentre(price.raw);
                at = index(price.raw);
            }
            best_ = rank;
        }
        if (at >= kWindow) {
            return far_[rank];
        }
        used_[at / 64] |= bit(at);
        return window_[at];
    }

    // Null if there is no order at this price.
    [[nodiscard]] const FastLevel* find(Price price) const {
        const std::size_t at = index(price.raw);
        if (at < kWindow) {
            return window_[at].orders == 0 ? nullptr : &window_[at];
        }
        const auto level = far_.find(price.raw * sign_);
        return level == far_.end() ? nullptr : &level->second;
    }
    // For a price known to have orders.
    [[nodiscard]] FastLevel& at(Price price) {
        const std::size_t at = index(price.raw);
        return at < kWindow ? window_[at] : far_.find(price.raw * sign_)->second;
    }

    // Removes a level whose last order has left.
    void close(Price price) {
        const std::int64_t rank = price.raw * sign_;
        if (const std::size_t at = index(price.raw); at < kWindow) {
            window_[at] = {};
            used_[at / 64] &= ~bit(at);
        } else {
            far_.erase(rank);
        }
        if (rank == best_) {
            best_ = find_best();
        }
    }

    [[nodiscard]] bool empty() const { return best_ == kNone; }
    // Meaningful only if not empty.
    [[nodiscard]] Price best() const { return Price{best_ * sign_}; }

    // Calls visit(price, level) from the best price outwards until it returns false.
    template <typename Visitor>
    void visit(Visitor visitor) const {
        std::size_t at = next_used(0);
        auto far = far_.begin();
        while (at < kWindow || far != far_.end()) {
            const std::int64_t near_rank = at < kWindow ? price_at(at) * sign_ : kNone;
            const std::int64_t far_rank = far != far_.end() ? far->first : kNone;
            const bool take_near = near_rank < far_rank;
            if (!visitor(Price{(take_near ? near_rank : far_rank) * sign_},
                         take_near ? window_[at] : far->second)) {
                return;
            }
            if (take_near) {
                at = next_used(at + 1);
            } else {
                ++far;
            }
        }
    }

    // A description of the first problem, or empty.
    [[nodiscard]] std::string_view find_corruption() const {
        if (best_ != find_best()) {
            return "cached best price is wrong";
        }
        for (std::size_t at = 0; at < kWindow; ++at) {
            if (((used_[at / 64] & bit(at)) != 0) != (window_[at].orders != 0)) {
                return "window bitmap doesn't match its levels";
            }
        }
        for (const auto& [rank, level] : far_) {
            if (level.orders == 0) {
                return "empty price level";
            }
            if (index(rank * sign_) < kWindow) {
                return "far level belongs in the window";
            }
        }
        return "";
    }

private:
    static constexpr std::size_t kWindow = 512;
    // Room for the best price to improve before the window has to move.
    static constexpr std::int64_t kAhead = kWindow / 4;
    static constexpr std::int64_t kNone = std::numeric_limits<std::int64_t>::max();
    static constexpr std::int64_t kDollar = Price::kScale;
    static constexpr std::int64_t kCent = Price::kScale / 100;

    static constexpr std::uint64_t bit(std::size_t at) { return std::uint64_t{1} << (at % 64); }

    // US stocks trade in cents from $1 up and in hundredths of a cent below, so
    // ticks are numbered across both: 0 to 10,000 below $1, then one per cent.
    static constexpr bool on_tick(std::int64_t raw) {
        return raw >= 0 && (raw < kDollar || raw % kCent == 0);
    }
    static constexpr std::int64_t tick(std::int64_t raw) {
        return raw < kDollar ? raw : kDollar + (raw - kDollar) / kCent;
    }
    [[nodiscard]] std::int64_t price_at(std::size_t at) const {
        const std::int64_t t = first_tick_ + static_cast<std::int64_t>(at) * sign_;
        return t < kDollar ? t : kDollar + (t - kDollar) * kCent;
    }
    // kWindow or more means "not in the window". Going below zero wraps to a huge
    // number, so one comparison covers both ends.
    [[nodiscard]] std::size_t index(std::int64_t raw) const {
        const auto at = static_cast<std::size_t>((tick(raw) - first_tick_) * sign_);
        return on_tick(raw) ? at : kWindow;
    }

    // The first used place at or after `at`, or kWindow.
    [[nodiscard]] std::size_t next_used(std::size_t at) const {
        if (at >= kWindow) {
            return kWindow;
        }
        std::size_t word = at / 64;
        std::uint64_t bits = used_[word] & (~std::uint64_t{0} << (at % 64));
        while (bits == 0) {
            if (++word == used_.size()) {
                return kWindow;
            }
            bits = used_[word];
        }
        return word * 64 + static_cast<std::size_t>(std::countr_zero(bits));
    }
    [[nodiscard]] std::int64_t find_best() const {
        const std::size_t at = next_used(0);
        const std::int64_t near_rank = at < kWindow ? price_at(at) * sign_ : kNone;
        const std::int64_t far_rank = far_.empty() ? kNone : far_.begin()->first;
        return near_rank < far_rank ? near_rank : far_rank;
    }

    // Moves the window so that this price is near its better end. Slow, but rare:
    // it empties the window into the map, then takes back what fits.
    void recentre(std::int64_t raw) {
        for (std::size_t at = next_used(0); at < kWindow; at = next_used(at + 1)) {
            far_.emplace(price_at(at) * sign_, window_[at]);
            window_[at] = {};
        }
        used_ = {};
        first_tick_ = tick(raw) - kAhead * sign_;
        for (auto level = far_.begin(); level != far_.end();) {
            const std::int64_t level_raw = level->first * sign_;
            const std::size_t at = index(level_raw);
            // No level beats the new best, so one that doesn't fit is either
            // between ticks or past the far edge, along with all that follow.
            if (at < kWindow) {
                window_[at] = level->second;
                used_[at / 64] |= bit(at);
                level = far_.erase(level);
            } else if (on_tick(level_raw)) {
                break;
            } else {
                ++level;
            }
        }
    }

    std::int64_t best_ = kNone;  // Cached: asked for after almost every message.
    std::int64_t first_tick_ = 0;
    std::array<std::uint64_t, kWindow / 64> used_{};  // One bit per place in the window.
    std::vector<FastLevel> window_;
    std::pmr::map<std::int64_t, FastLevel> far_;  // By rank, so best first.
    std::int64_t sign_;
};

}  // namespace lobsim::book
