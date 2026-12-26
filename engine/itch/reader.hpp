#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

#include "itch/decode.hpp"
#include "itch/handler.hpp"

namespace lobsim::itch {

enum class ParseStatus : std::uint8_t {
    Complete,   // Every byte belonged to a whole message.
    Truncated,  // The data ends in the middle of a message.
    Malformed,  // A length or side that the specification doesn't allow.
};

struct ParseResult {
    ParseStatus status = ParseStatus::Complete;
    std::uint64_t messages = 0;
    std::size_t offset = 0;  // Where parsing stopped: the bad message, or the end.
};

// Walks length-prefixed ITCH messages in memory it doesn't own.
class Parser {
public:
    explicit Parser(std::span<const std::byte> data) noexcept : data_(data) {}

    // Stops at the first bad message instead of skipping it: a book that has
    // missed one message is wrong for the rest of the day.
    template <std::derived_from<NullHandler> Handler>
    ParseResult run(Handler& handler) const {
        std::uint64_t messages = 0;
        std::size_t offset = 0;
        while (offset < data_.size()) {
            const std::size_t remaining = data_.size() - offset;
            if (remaining < kLengthPrefix) {
                return {ParseStatus::Truncated, messages, offset};
            }
            const std::size_t length = load_be16(data_.data() + offset);
            if (remaining - kLengthPrefix < length) {
                return {ParseStatus::Truncated, messages, offset};
            }
            if (!dispatch(data_.data() + offset + kLengthPrefix, length, handler)) {
                return {ParseStatus::Malformed, messages, offset};
            }
            offset += kLengthPrefix + length;
            ++messages;
        }
        return {ParseStatus::Complete, messages, offset};
    }

private:
    static constexpr std::size_t kLengthPrefix = 2;

    // Checking the exact length per type is what makes the fixed offsets in
    // decode.hpp safe. Returns false if the message is malformed.
    template <typename Handler>
    static bool dispatch(const std::byte* m, std::size_t length, Handler& handler) {
        if (length < decode::kHeaderSize) {
            return false;
        }
        const char type = decode::character(m);
        switch (type) {
            case 'S':
                if (length != 12) {
                    return false;
                }
                handler.on_system_event(decode::system_event(m));
                break;
            case 'R':
                if (length != 39) {
                    return false;
                }
                handler.on_stock_directory(decode::stock_directory(m));
                break;
            case 'H':
                if (length != 25) {
                    return false;
                }
                handler.on_trading_action(decode::trading_action(m));
                break;
            case 'A':
                if (length != 36 || !decode::is_side(m + 19)) {
                    return false;
                }
                handler.on_add(decode::add_order(m));
                break;
            case 'F':
                if (length != 40 || !decode::is_side(m + 19)) {
                    return false;
                }
                handler.on_add(decode::add_order_with_participant(m));
                break;
            case 'E':
                if (length != 31) {
                    return false;
                }
                handler.on_execute(decode::execute_order(m));
                break;
            case 'C':
                if (length != 36) {
                    return false;
                }
                handler.on_execute_with_price(decode::execute_order_with_price(m));
                break;
            case 'X':
                if (length != 23) {
                    return false;
                }
                handler.on_cancel(decode::cancel_order(m));
                break;
            case 'D':
                if (length != 19) {
                    return false;
                }
                handler.on_delete(decode::delete_order(m));
                break;
            case 'U':
                if (length != 35) {
                    return false;
                }
                handler.on_replace(decode::replace_order(m));
                break;
            case 'P':
                if (length != 44 || !decode::is_side(m + 19)) {
                    return false;
                }
                handler.on_trade(decode::non_cross_trade(m));
                break;
            default:
                break;  // Auctions, market status and so on: the length lets us skip them.
        }
        handler.on_message(type, decode::header(m));
        return true;
    }

    std::span<const std::byte> data_;
};

}  // namespace lobsim::itch
