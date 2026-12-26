#pragma once

#include <cstddef>

#include "itch/big_endian.hpp"
#include "itch/messages.hpp"

// Offsets are from the message type byte, as in the TotalView-ITCH 5.0
// specification. Callers must have checked the message length already.
namespace lobsim::itch::decode {

inline constexpr std::size_t kHeaderSize = 11;

[[nodiscard]] constexpr char character(const std::byte* at) noexcept {
    return static_cast<char>(*at);
}

[[nodiscard]] constexpr Price price(const std::byte* at) noexcept {
    return Price{load_be32(at)};
}

[[nodiscard]] constexpr bool is_side(const std::byte* at) noexcept {
    return character(at) == 'B' || character(at) == 'S';
}

[[nodiscard]] constexpr Side side(const std::byte* at) noexcept {
    return character(at) == 'B' ? Side::Buy : Side::Sell;
}

template <std::size_t N>
[[nodiscard]] constexpr FixedText<N> text(const std::byte* at) noexcept {
    FixedText<N> out;
    for (std::size_t i = 0; i < N; ++i) {
        out.chars[i] = character(at + i);
    }
    return out;
}

[[nodiscard]] constexpr MessageHeader header(const std::byte* m) noexcept {
    return {.locate = load_be16(m + 1),
            .tracking = load_be16(m + 3),
            .time = Timestamp{load_be<6>(m + 5)}};
}

[[nodiscard]] constexpr SystemEvent system_event(const std::byte* m) noexcept {
    return {.header = header(m), .code = character(m + 11)};
}

[[nodiscard]] constexpr StockDirectory stock_directory(const std::byte* m) noexcept {
    return {.header = header(m),
            .symbol = text<8>(m + 11),
            .market_category = character(m + 19),
            .round_lot_size = load_be32(m + 21)};
}

[[nodiscard]] constexpr TradingAction trading_action(const std::byte* m) noexcept {
    return {.header = header(m), .symbol = text<8>(m + 11), .state = character(m + 19)};
}

[[nodiscard]] constexpr AddOrder add_order(const std::byte* m) noexcept {
    return {.header = header(m),
            .id = load_be<8>(m + 11),
            .side = side(m + 19),
            .qty = load_be32(m + 20),
            .symbol = text<8>(m + 24),
            .price = price(m + 32),
            .participant = {{' ', ' ', ' ', ' '}}};
}

[[nodiscard]] constexpr AddOrder add_order_with_participant(const std::byte* m) noexcept {
    AddOrder order = add_order(m);
    order.participant = text<4>(m + 36);
    return order;
}

[[nodiscard]] constexpr ExecuteOrder execute_order(const std::byte* m) noexcept {
    return {.header = header(m),
            .id = load_be<8>(m + 11),
            .qty = load_be32(m + 19),
            .match_number = load_be<8>(m + 23)};
}

[[nodiscard]] constexpr ExecuteOrderWithPrice execute_order_with_price(
    const std::byte* m) noexcept {
    return {.header = header(m),
            .id = load_be<8>(m + 11),
            .qty = load_be32(m + 19),
            .match_number = load_be<8>(m + 23),
            .printable = character(m + 31) == 'Y',
            .price = price(m + 32)};
}

[[nodiscard]] constexpr CancelOrder cancel_order(const std::byte* m) noexcept {
    return {.header = header(m), .id = load_be<8>(m + 11), .cancelled_qty = load_be32(m + 19)};
}

[[nodiscard]] constexpr DeleteOrder delete_order(const std::byte* m) noexcept {
    return {.header = header(m), .id = load_be<8>(m + 11)};
}

[[nodiscard]] constexpr ReplaceOrder replace_order(const std::byte* m) noexcept {
    return {.header = header(m),
            .old_id = load_be<8>(m + 11),
            .new_id = load_be<8>(m + 19),
            .qty = load_be32(m + 27),
            .price = price(m + 31)};
}

[[nodiscard]] constexpr NonCrossTrade non_cross_trade(const std::byte* m) noexcept {
    return {.header = header(m),
            .id = load_be<8>(m + 11),
            .side = side(m + 19),
            .qty = load_be32(m + 20),
            .symbol = text<8>(m + 24),
            .price = price(m + 32),
            .match_number = load_be<8>(m + 36)};
}

}  // namespace lobsim::itch::decode
