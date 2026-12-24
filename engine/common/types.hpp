#pragma once

#include <cstdint>

namespace lobsim {

// ITCH sends share counts as unsigned 32-bit and order reference numbers as
// unsigned 64-bit, so these match the wire format exactly.
using Qty = std::uint32_t;
using OrderId = std::uint64_t;

// One byte, because an order record will hold a Side and small records mean
// more orders per cache line.
enum class Side : std::uint8_t { Buy, Sell };

[[nodiscard]] constexpr Side opposite(Side side) noexcept {
    return side == Side::Buy ? Side::Sell : Side::Buy;
}

}  // namespace lobsim
