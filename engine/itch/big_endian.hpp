#pragma once

#include <cstddef>
#include <cstdint>

namespace lobsim::itch {

// Reads an N-byte big-endian unsigned integer, one byte at a time.
//
// Why not reinterpret_cast a packed struct onto the buffer? Fields in the file
// are not aligned, there is no object of that type there (undefined behaviour),
// and the byte order would still be wrong. Compilers recognise this loop and
// emit a load plus a byte swap, so the safe version costs nothing.
template <std::size_t N>
[[nodiscard]] constexpr std::uint64_t load_be(const std::byte* bytes) noexcept {
    static_assert(N >= 1 && N <= 8);
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < N; ++i) {
        value = (value << 8U) | std::to_integer<std::uint64_t>(bytes[i]);
    }
    return value;
}

[[nodiscard]] constexpr std::uint16_t load_be16(const std::byte* bytes) noexcept {
    return static_cast<std::uint16_t>(load_be<2>(bytes));
}

[[nodiscard]] constexpr std::uint32_t load_be32(const std::byte* bytes) noexcept {
    return static_cast<std::uint32_t>(load_be<4>(bytes));
}

}  // namespace lobsim::itch
