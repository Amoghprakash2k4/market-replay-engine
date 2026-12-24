#include "common/price.hpp"

#include <limits>

namespace lobsim {

namespace {

constexpr bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

}  // namespace

std::string to_string(Price price) {
    const bool negative = price.raw < 0;
    // Negate as unsigned: -INT64_MIN doesn't fit in int64_t, and signed
    // overflow is undefined behaviour.
    const auto bits = static_cast<std::uint64_t>(price.raw);
    const std::uint64_t magnitude = negative ? 0 - bits : bits;

    constexpr auto kScale = static_cast<std::uint64_t>(Price::kScale);
    const std::string fraction = std::to_string(magnitude % kScale);

    std::string out = negative ? "-" : "";
    out += std::to_string(magnitude / kScale);
    out += '.';
    out.append(static_cast<std::size_t>(Price::kDecimals) - fraction.size(), '0');
    out += fraction;
    return out;
}

std::optional<Price> parse_price(std::string_view text) {
    const bool negative = text.starts_with('-');
    if (negative) {
        text.remove_prefix(1);
    }

    // The negative range is one larger than the positive range.
    const std::uint64_t limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + (negative ? 1 : 0);

    std::uint64_t magnitude = 0;
    const auto push_digit = [&](unsigned digit) {
        if (magnitude > (limit - digit) / 10) {
            return false;
        }
        magnitude = magnitude * 10 + digit;
        return true;
    };

    const std::size_t dot = text.find('.');
    const std::string_view whole = text.substr(0, dot);
    std::string_view fraction;
    if (dot != std::string_view::npos) {
        fraction = text.substr(dot + 1);
        if (fraction.empty() || fraction.size() > static_cast<std::size_t>(Price::kDecimals)) {
            return std::nullopt;
        }
    }
    if (whole.empty()) {
        return std::nullopt;
    }

    for (const std::string_view part : {whole, fraction}) {
        for (const char c : part) {
            if (!is_digit(c) || !push_digit(static_cast<unsigned>(c - '0'))) {
                return std::nullopt;
            }
        }
    }
    // "190.2" means 190.2000, so scale up for the decimals not written.
    for (std::size_t i = fraction.size(); i < static_cast<std::size_t>(Price::kDecimals); ++i) {
        if (!push_digit(0)) {
            return std::nullopt;
        }
    }

    // Unsigned-to-signed conversion is defined as modular in C++20, so this is
    // correct even for INT64_MIN.
    return Price{static_cast<std::int64_t>(negative ? 0 - magnitude : magnitude)};
}

}  // namespace lobsim
