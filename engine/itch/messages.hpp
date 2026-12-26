#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "common/price.hpp"
#include "common/timestamp.hpp"
#include "common/types.hpp"

namespace lobsim::itch {

// Identifies a stock for one day. Dense and small, so it can index an array
// where a symbol would need a hash lookup.
using StockLocate = std::uint16_t;

// Fixed-width text, padded with spaces on the right as in the file. Held by
// value so a message never points into the mapped file.
template <std::size_t N>
struct FixedText {
    std::array<char, N> chars{};

    [[nodiscard]] constexpr std::string_view view() const {
        const std::string_view all{chars.data(), N};
        return all.substr(0, all.find_last_not_of(' ') + 1);
    }
};

using Symbol = FixedText<8>;

struct MessageHeader {
    StockLocate locate = 0;
    std::uint16_t tracking = 0;
    Timestamp time;
};

// S. Codes: O/C start/end of messages, S/E system hours, Q/M market hours.
struct SystemEvent {
    MessageHeader header;
    char code = 0;
};

// R. Only the fields this project uses; the rest are listing details.
struct StockDirectory {
    MessageHeader header;
    Symbol symbol;
    char market_category = 0;
    std::uint32_t round_lot_size = 0;
};

// H. States: T trading, H halted, P paused, Q quoting only (orders are accepted
// but not matched, ahead of the auction that restarts trading).
struct TradingAction {
    MessageHeader header;
    Symbol symbol;
    char state = 0;
};

// A and F. F also names the market participant; it is blank for A.
struct AddOrder {
    MessageHeader header;
    OrderId id = 0;
    Side side = Side::Buy;
    Qty qty = 0;
    Symbol symbol;
    Price price;
    FixedText<4> participant;
};

// E. Trades at the order's own price, so the message carries no price.
struct ExecuteOrder {
    MessageHeader header;
    OrderId id = 0;
    Qty qty = 0;
    std::uint64_t match_number = 0;
};

// C. Trades at a price different from the order's displayed price.
struct ExecuteOrderWithPrice {
    MessageHeader header;
    OrderId id = 0;
    Qty qty = 0;
    std::uint64_t match_number = 0;
    // False means the trade is also reported in bulk elsewhere, so counting it
    // towards volume would count it twice.
    bool printable = false;
    Price price;
};

// X. Removes part of an order.
struct CancelOrder {
    MessageHeader header;
    OrderId id = 0;
    Qty cancelled_qty = 0;
};

// D. Removes the whole order.
struct DeleteOrder {
    MessageHeader header;
    OrderId id = 0;
};

// U. Side and symbol are not repeated: they carry over from the old order.
struct ReplaceOrder {
    MessageHeader header;
    OrderId old_id = 0;
    OrderId new_id = 0;
    Qty qty = 0;
    Price price;
};

// P. A trade against a hidden order. Never changes the visible book.
struct NonCrossTrade {
    MessageHeader header;
    OrderId id = 0;
    Side side = Side::Buy;
    Qty qty = 0;
    Symbol symbol;
    Price price;
    std::uint64_t match_number = 0;
};

}  // namespace lobsim::itch
