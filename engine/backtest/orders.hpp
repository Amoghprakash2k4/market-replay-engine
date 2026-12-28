#pragma once

#include <cstdint>
#include <optional>

#include "common/price.hpp"
#include "common/timestamp.hpp"
#include "common/types.hpp"

namespace lobsim::backtest {

// Our own orders are numbered 1, 2, 3... in the order they were sent. A separate
// numbering from the exchange's ids, which belong to other people's orders.
using OurOrderId = std::uint64_t;

enum class OrderStatus : std::uint8_t { InFlight, Working, Filled, Cancelled, Rejected };

// Everything known about one of our orders. `limit` is empty for a market order.
struct OrderRecord {
    OurOrderId id = 0;
    Side side = Side::Buy;
    std::optional<Price> limit{};
    Qty qty = 0;
    Qty filled = 0;
    OrderStatus status = OrderStatus::InFlight;
    Timestamp sent{};
    Timestamp arrived{};
    Timestamp finished{};
    // Our place in the queue on arrival, and when the order finished.
    std::uint64_t ahead_at_entry = 0;
    std::uint64_t ahead_at_end = 0;
    // Hidden trades at our price or through it while we waited. They never fill us,
    // but some might have in reality, so this shows how much is uncertain.
    std::uint64_t hidden_qty = 0;

    [[nodiscard]] Qty remaining() const noexcept { return qty - filled; }
};

enum class AckType : std::uint8_t { Accepted, Rejected, Cancelled, CancelRejected };

struct Ack {
    OurOrderId id = 0;
    AckType type = AckType::Accepted;
    Timestamp time{};  // At the exchange. The strategy hears of it later.
};

enum class Liquidity : std::uint8_t { Maker, Taker };

// Why the simulator decided that an order traded.
enum class FillReason : std::uint8_t {
    Took,      // Traded on arrival with orders already waiting.
    Queue,     // Reached the front, and more traded at our price.
    Through,   // An order at a worse price traded, so ours must have gone first.
    Incoming,  // An order arrived that would have matched ours.
    Touch,     // Naive model only: the market touched our price.
};

struct Fill {
    OurOrderId order = 0;
    Timestamp time{};  // At the exchange.
    Side side = Side::Buy;
    Price price{};
    Qty qty = 0;
    Liquidity liquidity = Liquidity::Maker;
    FillReason reason = FillReason::Took;
    std::uint64_t ahead_at_entry = 0;
};

}  // namespace lobsim::backtest
