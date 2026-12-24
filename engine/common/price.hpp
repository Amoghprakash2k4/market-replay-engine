#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace lobsim {

// A price in units of 1/10000 dollar, the same scale ITCH uses: $190.25 is
// 1902500. It is a struct, not an alias, so a price can't be passed where a
// quantity is expected. Signed, so price differences can be negative.
struct Price {
    static constexpr int kDecimals = 4;
    static constexpr std::int64_t kScale = 10'000;

    std::int64_t raw = 0;

    friend constexpr auto operator<=>(Price, Price) noexcept = default;
    friend constexpr Price operator+(Price a, Price b) noexcept { return {a.raw + b.raw}; }
    friend constexpr Price operator-(Price a, Price b) noexcept { return {a.raw - b.raw}; }
};

// Always prints all four decimals ("190.2500"), so formatting never hides a
// sub-penny price and parse_price(to_string(p)) == p for every p.
[[nodiscard]] std::string to_string(Price price);

// Accepts "190", "190.25" and "-0.0001". Returns nullopt for anything else,
// including more than four decimals: rounding silently would corrupt a price.
[[nodiscard]] std::optional<Price> parse_price(std::string_view text);

}  // namespace lobsim
