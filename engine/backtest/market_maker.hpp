#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>

#include "backtest/strategy.hpp"

namespace lobsim::backtest {

struct MakerSettings {
    Timestamp start;  // First quote.
    Timestamp end;    // Cancels both quotes and sells or buys back what is held.
    Qty qty = 100;
    std::int64_t max_position = 500;  // Long or short.
    // A quote moves only if its target is this many cents away: moving means joining
    // the back of the queue again.
    std::int64_t requote_ticks = 1;
};

// Keeps up to one bid and one offer in the market. Where they should be is up to the
// derived class; this one sends, moves and cancels them within the position limit.
class MarketMaker : public Strategy {
public:
    explicit MarketMaker(const MakerSettings& settings) : settings_(settings) {}

    void on_start(OrderGateway& gateway, const BookView& book) override;
    void on_book_update(const BookView& book, Timestamp now) override;
    void on_timer(Timestamp now) override;
    void on_fill(const Fill& fill) override;
    void on_order_ack(const Ack& ack) override;

protected:
    struct Targets {
        std::optional<Price> bid{};
        std::optional<Price> ask{};
    };
    [[nodiscard]] virtual Targets targets(const BookView& book, Timestamp now,
                                          std::int64_t position) const = 0;
    // Called once a second from `warm_up` before the start.
    virtual void observe(const BookView& /*book*/) {}
    virtual void forget() {}
    [[nodiscard]] virtual std::chrono::seconds warm_up() const { return std::chrono::seconds{0}; }
    [[nodiscard]] const MakerSettings& settings() const { return settings_; }

private:
    struct Working {
        OurOrderId id = 0;  // Zero if there is none.
        Price price{};
        Qty left = 0;
        bool cancelling = false;
    };

    void quote(Working& order, Side side, std::optional<Price> target);
    void close_position();
    void cancel(Working& order);

    MakerSettings settings_;
    OrderGateway* gateway_ = nullptr;
    const BookView* book_ = nullptr;
    std::int64_t position_ = 0;  // As far as we have been told.
    Working bid_;
    Working ask_;
    Working closing_;
};

// The baseline: always at the best bid and the best ask.
class QuoteBest : public MarketMaker {
public:
    using MarketMaker::MarketMaker;

protected:
    [[nodiscard]] Targets targets(const BookView& book, Timestamp now,
                                  std::int64_t position) const override;
};

struct ModelQuotes {
    double bid = 0;
    double ask = 0;
};

// Avellaneda and Stoikov (2008), in cents, before rounding. `lots` is the position in
// units of our order size, `variance` in cents squared per second, `gamma` per cent
// and lot. `usual_half_spread` stands for the paper's 1 / k.
[[nodiscard]] ModelQuotes model_quotes(double mid, double lots, double gamma, double variance,
                                       double seconds_left, double usual_half_spread);

// Quotes around a price that leans away from what it holds, further apart when the
// market is wild. Variance and usual spread are averages over the last `window`.
class AvellanedaStoikov : public MarketMaker {
public:
    AvellanedaStoikov(const MakerSettings& settings, double gamma, std::chrono::seconds window)
        : MarketMaker(settings), gamma_(gamma), window_(window) {}

protected:
    [[nodiscard]] Targets targets(const BookView& book, Timestamp now,
                                  std::int64_t position) const override;
    void observe(const BookView& book) override;
    void forget() override;
    [[nodiscard]] std::chrono::seconds warm_up() const override { return window_; }

private:
    struct Second {
        std::int64_t squared_change = 0;  // Of twice the mid.
        std::int64_t spread = 0;
    };

    double gamma_;
    std::chrono::seconds window_;
    std::optional<Price> last_twice_mid_;
    std::deque<Second> seconds_;
    // Sums over `seconds_`. Whole numbers, so they never drift.
    Second sum_;
};

}  // namespace lobsim::backtest
