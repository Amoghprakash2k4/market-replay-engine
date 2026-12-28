#pragma once

#include <chrono>

#include "backtest/strategy.hpp"

namespace lobsim::backtest {

// Two strategies for testing the simulator. Neither is meant to make money.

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

}  // namespace lobsim::backtest
