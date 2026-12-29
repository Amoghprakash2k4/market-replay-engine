#include "signal/features.hpp"

#include <cmath>
#include <deque>
#include <optional>
#include <stdexcept>

#include "backtest/exchange.hpp"

namespace lobsim::signal {

namespace {

using backtest::MarketEvent;

constexpr std::uint64_t kMillisecond = 1'000'000;
constexpr std::uint64_t kSecond = 1'000 * kMillisecond;
constexpr std::uint64_t kHistory = 10 * kSecond;
constexpr double kTick = 0.01 * Price::kScale;  // One cent.

// The sum of what happened in the last `length` nanoseconds. Whole numbers, so adding
// and later subtracting the same amount leaves no rounding error behind.
class Window {
public:
    explicit Window(std::uint64_t length) : length_(length) {}

    void add(Timestamp time, std::int64_t amount) {
        entries_.push_back({.time = time, .amount = amount});
        sum_ += amount;
    }
    // Forgets what is older than [now - length, now), then returns the sum.
    std::int64_t sum(Timestamp now) {
        while (!entries_.empty() && entries_.front().time.ns + length_ < now.ns) {
            sum_ -= entries_.front().amount;
            entries_.pop_front();
        }
        return sum_;
    }
    void clear() {
        entries_.clear();
        sum_ = 0;
    }

private:
    struct Entry {
        Timestamp time;
        std::int64_t amount = 0;
    };
    std::uint64_t length_;
    std::deque<Entry> entries_;
    std::int64_t sum_ = 0;
};

class Extractor {
public:
    void on_event(const MarketEvent& event);
    [[nodiscard]] FeatureRow row(Timestamp now);

private:
    [[nodiscard]] std::int64_t bought_minus_sold(const MarketEvent& event) const;
    [[nodiscard]] std::optional<TopOfBook> top() const;
    [[nodiscard]] double imbalance(std::size_t levels) const;
    void forget();

    // Its book and opening hours. No orders of ours are ever in it.
    backtest::Exchange exchange_{backtest::Config{}};
    std::optional<TopOfBook> top_;
    Timestamp since_;  // When both sides were first there.
    Window ofi_100ms_{100 * kMillisecond};
    Window ofi_500ms_{500 * kMillisecond};
    Window ofi_1s_{kSecond};
    Window volume_1s_{kSecond};
    // Changes of twice the mid, and their squares.
    Window change_1s_{kSecond};
    Window change_10s_{kHistory};
    Window squares_10s_{kHistory};
};

void Extractor::on_event(const MarketEvent& event) {
    const Timestamp now = backtest::time_of(event);
    // Before the book changes: afterwards the order that traded may be gone.
    const std::int64_t bought = bought_minus_sold(event);
    exchange_.on_market(event);
    const std::optional<TopOfBook> after = exchange_.is_open() ? top() : std::nullopt;
    if (!after) {
        forget();
        return;
    }
    if (!top_) {
        since_ = now;
    } else {
        const std::int64_t flow = order_flow(*top_, *after);
        if (flow != 0) {
            ofi_100ms_.add(now, flow);
            ofi_500ms_.add(now, flow);
            ofi_1s_.add(now, flow);
        }
        const std::int64_t change = (after->bid + after->ask).raw - (top_->bid + top_->ask).raw;
        if (change != 0) {
            change_1s_.add(now, change);
            change_10s_.add(now, change);
            squares_10s_.add(now, change * change);
        }
    }
    if (bought != 0) {
        volume_1s_.add(now, bought);
    }
    top_ = after;
}

FeatureRow Extractor::row(Timestamp now) {
    FeatureRow row{.time = now};
    if (!top_ || since_.ns + kHistory > now.ns) {
        return row;
    }
    row.valid = true;
    row.twice_mid = top_->bid + top_->ask;
    row.imbalance_1 = imbalance(1);
    row.imbalance_3 = imbalance(3);
    row.imbalance_5 = imbalance(5);
    row.ofi_100ms = ofi_100ms_.sum(now);
    row.ofi_500ms = ofi_500ms_.sum(now);
    row.ofi_1s = ofi_1s_.sum(now);
    row.spread_ticks = static_cast<double>(top_->ask.raw - top_->bid.raw) / kTick;
    row.return_1s = static_cast<double>(change_1s_.sum(now)) / (2 * kTick);
    row.return_10s = static_cast<double>(change_10s_.sum(now)) / (2 * kTick);
    row.signed_volume_1s = volume_1s_.sum(now);
    row.volatility_10s = std::sqrt(static_cast<double>(squares_10s_.sum(now))) / (2 * kTick);
    return row;
}

std::int64_t Extractor::bought_minus_sold(const MarketEvent& event) const {
    const auto traded = [&](OrderId id, Qty qty) -> std::int64_t {
        const book::Order* const order = exchange_.book().find(id);
        if (order == nullptr) {
            return 0;
        }
        // Whoever started the trade was on the other side of the waiting order.
        return order->side == Side::Sell ? std::int64_t{qty} : -std::int64_t{qty};
    };
    return std::visit(backtest::Overloaded{
                          [&](const itch::ExecuteOrder& m) { return traded(m.id, m.qty); },
                          [&](const itch::ExecuteOrderWithPrice& m) {
                              return m.printable ? traded(m.id, m.qty) : std::int64_t{0};
                          },
                          [](const auto&) { return std::int64_t{0}; },
                      },
                      event);
}

std::optional<TopOfBook> Extractor::top() const {
    const book::OrderBook& book = exchange_.book();
    const auto bid = book.best_bid();
    const auto ask = book.best_ask();
    if (!bid || !ask) {
        return std::nullopt;
    }
    return TopOfBook{.bid = *bid,
                     .ask = *ask,
                     .bid_qty = static_cast<std::int64_t>(book.qty_at(Side::Buy, *bid)),
                     .ask_qty = static_cast<std::int64_t>(book.qty_at(Side::Sell, *ask))};
}

double Extractor::imbalance(std::size_t levels) const {
    const auto shares = [&](Side side) {
        double total = 0;
        for (const book::LevelSummary& level : exchange_.book().depth(side, levels)) {
            total += static_cast<double>(level.qty);
        }
        return total;
    };
    const double bids = shares(Side::Buy);
    const double asks = shares(Side::Sell);
    return (bids - asks) / (bids + asks);
}

void Extractor::forget() {
    top_.reset();
    for (Window* const window : {&ofi_100ms_, &ofi_500ms_, &ofi_1s_, &volume_1s_, &change_1s_,
                                 &change_10s_, &squares_10s_}) {
        window->clear();
    }
}

}  // namespace

std::int64_t order_flow(const TopOfBook& before, const TopOfBook& after) {
    std::int64_t flow = 0;
    if (after.bid >= before.bid) {
        flow += after.bid_qty;
    }
    if (after.bid <= before.bid) {
        flow -= before.bid_qty;
    }
    if (after.ask <= before.ask) {
        flow -= after.ask_qty;
    }
    if (after.ask >= before.ask) {
        flow += before.ask_qty;
    }
    return flow;
}

std::vector<FeatureRow> extract_features(std::span<const MarketEvent> events, Timestamp start,
                                         Timestamp end, std::chrono::nanoseconds interval) {
    if (interval <= std::chrono::nanoseconds{0}) {
        throw std::invalid_argument("the sampling interval must be positive");
    }
    if (end < start) {
        throw std::invalid_argument("the end can't be before the start");
    }
    const auto step = static_cast<std::uint64_t>(interval.count());
    std::vector<FeatureRow> rows;
    rows.reserve((end.ns - start.ns) / step + 1);
    Extractor extractor;
    auto event = events.begin();
    for (Timestamp now = start; now <= end; now.ns += step) {
        for (; event != events.end() && backtest::time_of(*event) < now; ++event) {
            extractor.on_event(*event);
        }
        rows.push_back(extractor.row(now));
    }
    return rows;
}

}  // namespace lobsim::signal
