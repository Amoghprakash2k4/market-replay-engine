#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

#include "backtest/orders.hpp"
#include "book/order_book.hpp"

namespace lobsim::backtest {

// What a strategy may know about the market. It reads a book that holds only the
// messages already delivered to the strategy, so there is no future to find in it.
class BookView {
public:
    explicit BookView(const book::OrderBook& book) : book_(book) {}

    [[nodiscard]] std::optional<Price> best_bid() const { return book_.best_bid(); }
    [[nodiscard]] std::optional<Price> best_ask() const { return book_.best_ask(); }
    [[nodiscard]] std::uint64_t qty_at(Side side, Price price) const {
        return book_.qty_at(side, price);
    }
    [[nodiscard]] std::vector<book::LevelSummary> depth(Side side, std::size_t levels) const {
        return book_.depth(side, levels);
    }

private:
    const book::OrderBook& book_;
};

// Someone else's trade.
struct MarketTrade {
    Timestamp time{};
    Side resting_side = Side::Buy;  // Always Buy for hidden trades: ITCH doesn't tell.
    Price price{};
    Qty qty = 0;
    bool hidden = false;
};

// One of our orders, as far as the strategy has been told. Unlike OrderRecord, it
// never shows what has happened at the exchange but not been reported yet.
struct OpenOrder {
    Side side = Side::Buy;
    std::optional<Price> limit{};  // Empty for a market order.
    Qty qty = 0;
    Qty filled = 0;
    // Our place in the queue, worked out from the market data delivered so far.
    // Empty until that data reaches the moment the order joined the book.
    std::optional<std::uint64_t> shares_ahead{};
};

// The strategy's only way to act. Everything here is a request that reaches the
// exchange after the order latency.
class OrderGateway {
public:
    OrderGateway() = default;
    OrderGateway(const OrderGateway&) = delete;
    OrderGateway& operator=(const OrderGateway&) = delete;
    virtual ~OrderGateway() = default;

    virtual OurOrderId send_limit(Side side, Price price, Qty qty) = 0;
    // Trades what it can on arrival. The rest is cancelled.
    virtual OurOrderId send_market(Side side, Qty qty) = 0;
    virtual void cancel(OurOrderId id) = 0;
    // Asks for an on_timer call. A time in the past means now.
    virtual void set_timer(Timestamp when) = 0;
    [[nodiscard]] virtual Timestamp now() const = 0;
    // By id, so oldest first. An order leaves when we hear that it is finished.
    [[nodiscard]] virtual const std::map<OurOrderId, OpenOrder>& open_orders() const = 0;
};

// Virtual functions, unlike the parser's handlers: strategies are chosen at run
// time, and Python will have to be able to override them.
class Strategy {
public:
    Strategy() = default;
    Strategy(const Strategy&) = delete;
    Strategy& operator=(const Strategy&) = delete;
    virtual ~Strategy() = default;

    // Before the first event. Both arguments stay valid for the whole run.
    virtual void on_start(OrderGateway& gateway, const BookView& book) = 0;
    virtual void on_book_update(const BookView& /*book*/, Timestamp /*now*/) {}
    virtual void on_trade(const MarketTrade& /*trade*/) {}
    virtual void on_fill(const Fill& /*fill*/) {}
    virtual void on_order_ack(const Ack& /*ack*/) {}
    virtual void on_timer(Timestamp /*now*/) {}
};

}  // namespace lobsim::backtest
