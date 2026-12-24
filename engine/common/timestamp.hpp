#pragma once

#include <compare>
#include <cstdint>
#include <string>

namespace lobsim {

// Nanoseconds since midnight Eastern time, as in every ITCH message. A day is
// about 8.6e13 ns: too big for 32 bits, tiny for 64.
struct Timestamp {
    std::uint64_t ns = 0;

    friend constexpr auto operator<=>(Timestamp, Timestamp) noexcept = default;
};

// "09:30:00.000000000"
[[nodiscard]] std::string to_string(Timestamp time);

}  // namespace lobsim
