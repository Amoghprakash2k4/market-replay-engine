#pragma once

#include <chrono>

#include "backtest/strategy.hpp"

namespace lobsim::backtest {

// Three strategies for testing the simulator. None is meant to make money.

struct Schedule {
    Timestamp start;
    Timestamp end;  // No new round begins at or after this.
    std::chrono::nanoseconds every{0};
};

// Each round: joins the best bid, waits, then cancels what is left and sells what
// it bought with a market order. `hold` must be shorter than a round.
class JoinBestBid : public Strategy {
public:
    JoinBestBid(Schedule schedule, std::chrono::nanoseconds hold, Qty qty)
        : schedule_(schedule), hold_(hold), qty_(qty) {}

    void on_start(OrderGateway& gateway, const BookView& book) override;
    void on_timer(Timestamp now) override;
    void on_fill(const Fill& fill) override;
    void on_order_ack(const Ack& ack) override;

private:
    OrderGateway* gateway_ = nullptr;
    const BookView* book_ = nullptr;
    Schedule schedule_;
    std::chrono::nanoseconds hold_;
    Qty qty_;
    Timestamp next_round_;
    OurOrderId bid_ = 0;  // Zero between rounds.
    Qty bought_ = 0;
};

// Each round: buys with a market order, then sells the same amount the next round.
class CrossSpread : public Strategy {
public:
    CrossSpread(Schedule schedule, Qty qty) : schedule_(schedule), qty_(qty) {}

    void on_start(OrderGateway& gateway, const BookView& book) override;
    void on_timer(Timestamp now) override;
    void on_fill(const Fill& fill) override;

private:
    OrderGateway* gateway_ = nullptr;
    Schedule schedule_;
    Qty qty_;
    Qty held_ = 0;
};

// Keeps one bid at the best bid: when the best price moves, it cancels and bids
// again. Sells whatever it buys at once with a market order. Unlike the others it
// reacts to the book, so it is sensitive to latency.
class FollowBid : public Strategy {
public:
    FollowBid(Timestamp start, Timestamp end, Qty qty) : start_(start), end_(end), qty_(qty) {}

    void on_start(OrderGateway& gateway, const BookView& book) override;
    void on_book_update(const BookView& book, Timestamp now) override;
    void on_fill(const Fill& fill) override;
    void on_order_ack(const Ack& ack) override;

private:
    void forget_bid();

    OrderGateway* gateway_ = nullptr;
    Timestamp start_;
    Timestamp end_;
    Qty qty_;
    OurOrderId bid_ = 0;  // Zero if there is none.
    std::optional<Price> bid_price_;
    Qty left_ = 0;
    bool cancelling_ = false;
};

}  // namespace lobsim::backtest
