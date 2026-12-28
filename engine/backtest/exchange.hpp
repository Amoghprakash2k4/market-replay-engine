#pragma once

#include <utility>
#include <variant>
#include <vector>

#include "backtest/config.hpp"
#include "backtest/market_event.hpp"
#include "backtest/orders.hpp"
#include "backtest/queue_position.hpp"
#include "book/order_book.hpp"

namespace lobsim::backtest {

using Report = std::variant<Ack, Fill>;

// The exchange's side of the simulation: the real book, our orders beside it, and
// the rules that decide when ours trade. Knows nothing about latency.
//
// Our orders never change the real book. Everyone else acts exactly as they did
// that day, which is only believable while our orders are small.
//
// We trade only in continuous trading. Outside market hours and in halts our
// orders are refused, and those already waiting are cancelled.
class Exchange {
public:
    struct Resting {
        OrderRecord* order = nullptr;
        Price price{};
        QueuePosition queue;
    };

    explicit Exchange(const Config& config) : config_(config) {}

    void on_market(const MarketEvent& event);
    // The record must outlive the order: it is updated as the order trades.
    void submit(OrderRecord& order, Timestamp now);
    void cancel(OurOrderId id, Timestamp now);

    [[nodiscard]] bool is_open() const noexcept { return in_hours_ && trading_; }
    [[nodiscard]] const book::OrderBook& book() const noexcept { return book_; }
    // Our waiting orders. Per side: best price first, then oldest first.
    [[nodiscard]] const std::vector<Resting>& resting() const noexcept { return resting_; }
    // What happened since the last call, oldest first.
    [[nodiscard]] std::vector<Report> take_reports() { return std::exchange(reports_, {}); }

private:
    // `order` is the exchange's order as it was before the event.
    void on_execution(const book::Order& order, Qty qty, Price trade_price, bool auction,
                      Timestamp now);
    void on_departure(const book::Order& order, Qty qty);
    void on_arrival(const book::Order& order, Timestamp now);
    void on_hidden_trade(const itch::NonCrossTrade& trade);

    // Offers `qty` shares, traded at `price`, to our orders on `side` in turn. An
    // order waiting at a better price than that fills for the reason `beyond`.
    void offer(Side side, Price price, OrderId id, Qty qty, FillReason beyond, Timestamp now);
    // Naive model: completely fills our orders on `side` that `price` touches.
    void touch(Side side, Price price, Timestamp now);
    void take(OrderRecord& order, Timestamp now);
    void rest(OrderRecord& order, Price price);

    void fill(OrderRecord& order, Price price, Qty qty, Liquidity liquidity, FillReason reason,
              Timestamp now);
    void finish(OrderRecord& order, OrderStatus status, Timestamp now);
    void acknowledge(const OrderRecord& order, AckType type, Timestamp now);
    void remove_filled();
    void cancel_all(Timestamp now);

    Config config_;
    book::OrderBook book_;
    std::vector<Resting> resting_;
    std::vector<Report> reports_;
    bool in_hours_ = false;
    bool trading_ = true;  // Until told otherwise, as in BookBuilder.
};

}  // namespace lobsim::backtest
