#include "backtest/simulator.hpp"

#include <limits>
#include <queue>
#include <stdexcept>
#include <unordered_map>

#include "backtest/exchange.hpp"

namespace lobsim::backtest {

namespace {

constexpr Timestamp kNever{std::numeric_limits<std::uint64_t>::max()};

Timestamp after(Timestamp time, std::chrono::nanoseconds delay) {
    return Timestamp{time.ns + static_cast<std::uint64_t>(delay.count())};
}

class Simulation : public OrderGateway {
public:
    Simulation(const Config& config, std::span<const MarketEvent> events, Strategy& strategy)
        : config_(config), events_(events), strategy_(strategy), exchange_(config) {}

    RunResult run();

    OurOrderId send_limit(Side side, Price price, Qty qty) override {
        return send(side, price, qty);
    }
    OurOrderId send_market(Side side, Qty qty) override { return send(side, std::nullopt, qty); }
    void cancel(OurOrderId id) override {
        schedule(after(now_, config_.order_latency), CancelArrival{id});
    }
    void set_timer(Timestamp when) override { schedule(std::max(when, now_), Timer{}); }
    [[nodiscard]] Timestamp now() const override { return now_; }
    [[nodiscard]] const std::map<OurOrderId, OpenOrder>& open_orders() const override {
        return open_orders_;
    }

private:
    struct OrderArrival {
        OurOrderId id = 0;
    };
    struct CancelArrival {
        OurOrderId id = 0;
    };
    struct Timer {};
    struct BookUpdate {};
    using Action = std::variant<OrderArrival, CancelArrival, Timer, BookUpdate, Ack, Fill>;

    // A change of `shares_ahead` on its way to the strategy with the market data.
    struct QueueNews {
        OurOrderId id = 0;
        std::uint64_t ahead = 0;
        Timestamp time;
        std::size_t events = 0;  // Market events the strategy must have seen first.
    };

    struct Scheduled {
        Timestamp time;
        std::uint64_t sequence = 0;  // Breaks ties: first scheduled, first served.
        Action action;
    };
    struct Later {
        bool operator()(const Scheduled& a, const Scheduled& b) const {
            return a.time != b.time ? a.time > b.time : a.sequence > b.sequence;
        }
    };

    OurOrderId send(Side side, std::optional<Price> limit, Qty qty);
    void schedule(Timestamp time, const Action& action) {
        scheduled_.push({.time = time, .sequence = next_sequence_++, .action = action});
    }
    void advance(Timestamp time);
    void market_event(const MarketEvent& event);
    void deliver(const MarketEvent& event);
    void perform(const Action& action);
    void collect_reports();
    void record_pnl(Timestamp time);
    void announce_book();
    void send_queue_news();
    void receive_queue_news();

    Config config_;
    std::span<const MarketEvent> events_;
    Strategy& strategy_;
    Exchange exchange_;
    // What the strategy sees: the same events, applied `data_latency` later.
    book::OrderBook seen_;
    BookView view_{seen_};
    std::priority_queue<Scheduled, std::vector<Scheduled>, Later> scheduled_;
    std::uint64_t next_sequence_ = 0;
    std::size_t at_exchange_ = 0;  // Next event to happen.
    std::size_t at_strategy_ = 0;  // Next event for the strategy to hear of.
    bool book_update_scheduled_ = false;
    std::map<OurOrderId, OpenOrder> open_orders_;
    std::unordered_map<OurOrderId, std::uint64_t> last_sent_ahead_;
    std::deque<QueueNews> queue_news_;
    Timestamp now_;
    Timestamp next_pnl_ = kNever;
    RunResult result_;
};

RunResult Simulation::run() {
    strategy_.on_start(*this, view_);
    while (at_strategy_ < events_.size()) {
        const Timestamp market =
            at_exchange_ < events_.size() ? time_of(events_[at_exchange_]) : kNever;
        const Timestamp delivery = after(time_of(events_[at_strategy_]), config_.data_latency);
        const Timestamp own = scheduled_.empty() ? kNever : scheduled_.top().time;
        if (market <= delivery && market <= own) {
            if (market < now_) {
                throw std::invalid_argument("market events are out of order at " +
                                            to_string(market));
            }
            advance(market);
            market_event(events_[at_exchange_++]);
        } else if (delivery <= own) {
            advance(delivery);
            deliver(events_[at_strategy_++]);
        } else {
            advance(own);
            const Action action = scheduled_.top().action;
            scheduled_.pop();
            perform(action);
        }
    }
    return std::move(result_);
}

// Records the P&L due before `time` first, while it still shows the past.
void Simulation::advance(Timestamp time) {
    while (next_pnl_ < time) {
        record_pnl(next_pnl_);
        next_pnl_ = after(next_pnl_, config_.pnl_interval);
    }
    now_ = time;
}

void Simulation::send_queue_news() {
    for (const Exchange::Resting& r : exchange_.resting()) {
        const std::uint64_t ahead = r.queue.ahead();
        const auto [last, is_new] = last_sent_ahead_.try_emplace(r.order->id, ahead);
        if (is_new || last->second != ahead) {
            last->second = ahead;
            queue_news_.push_back({.id = r.order->id,
                                   .ahead = ahead,
                                   .time = after(now_, config_.data_latency),
                                   .events = at_exchange_});
        }
    }
}

// The time alone isn't enough: of several events at one instant, the strategy may
// have heard only the first.
void Simulation::receive_queue_news() {
    while (!queue_news_.empty() && queue_news_.front().time <= now_ &&
           queue_news_.front().events <= at_strategy_) {
        const QueueNews& news = queue_news_.front();
        if (const auto order = open_orders_.find(news.id); order != open_orders_.end()) {
            order->second.shares_ahead = news.ahead;
        }
        queue_news_.pop_front();
    }
}

void Simulation::announce_book() {
    const auto interval = static_cast<std::uint64_t>(config_.book_update_interval.count());
    if (interval == 0) {
        strategy_.on_book_update(view_, now_);
    } else if (!book_update_scheduled_) {
        book_update_scheduled_ = true;
        schedule(Timestamp{(now_.ns + interval - 1) / interval * interval}, BookUpdate{});
    }
}

void Simulation::market_event(const MarketEvent& event) {
    const bool was_open = exchange_.is_open();
    exchange_.on_market(event);
    collect_reports();
    send_queue_news();
    if (exchange_.is_open()) {
        const auto twice_mid = exchange_.book().twice_mid();
        result_.twice_mid = twice_mid.value_or(result_.twice_mid);
        if (!was_open) {
            next_pnl_ = now_;
        }
    } else if (was_open) {
        record_pnl(now_);
        next_pnl_ = kNever;
    }
}

void Simulation::deliver(const MarketEvent& event) {
    // Trades are reported before the book change they caused, so the strategy can
    // still look at the order that traded.
    const auto traded = [&](OrderId id, Qty qty, std::optional<Price> price) {
        const book::Order* const order = seen_.find(id);
        if (order != nullptr) {
            strategy_.on_trade({.time = time_of(event),
                                .resting_side = order->side,
                                .price = price.value_or(order->price),
                                .qty = qty,
                                .hidden = false});
        }
    };
    const bool changes_book = std::visit(Overloaded{
                                             [&](const itch::ExecuteOrder& m) {
                                                 traded(m.id, m.qty, std::nullopt);
                                                 return true;
                                             },
                                             [&](const itch::ExecuteOrderWithPrice& m) {
                                                 if (m.printable) {
                                                     traded(m.id, m.qty, m.price);
                                                 }
                                                 return true;
                                             },
                                             [&](const itch::NonCrossTrade& m) {
                                                 strategy_.on_trade({.time = m.header.time,
                                                                     .resting_side = m.side,
                                                                     .price = m.price,
                                                                     .qty = m.qty,
                                                                     .hidden = true});
                                                 return false;
                                             },
                                             [](const itch::SystemEvent&) { return false; },
                                             [](const itch::TradingAction&) { return false; },
                                             [](const auto&) { return true; },
                                         },
                                         event);
    if (changes_book) {
        update_book(seen_, event);
        receive_queue_news();
        announce_book();
    }
}

void Simulation::perform(const Action& action) {
    receive_queue_news();
    std::visit(Overloaded{
                   [&](const OrderArrival& a) {
                       exchange_.submit(result_.orders[a.id - 1], now_);
                       collect_reports();
                       send_queue_news();
                   },
                   [&](const CancelArrival& a) {
                       exchange_.cancel(a.id, now_);
                       collect_reports();
                   },
                   [&](const Timer&) { strategy_.on_timer(now_); },
                   [&](const BookUpdate&) {
                       book_update_scheduled_ = false;
                       strategy_.on_book_update(view_, now_);
                   },
                   [&](const Ack& ack) {
                       if (ack.type == AckType::Rejected || ack.type == AckType::Cancelled) {
                           open_orders_.erase(ack.id);
                       }
                       strategy_.on_order_ack(ack);
                   },
                   [&](const Fill& fill) {
                       const auto order = open_orders_.find(fill.order);
                       order->second.filled += fill.qty;
                       if (order->second.filled == order->second.qty) {
                           open_orders_.erase(order);
                       }
                       strategy_.on_fill(fill);
                   },
               },
               action);
}

OurOrderId Simulation::send(Side side, std::optional<Price> limit, Qty qty) {
    OrderRecord& order = result_.orders.emplace_back();
    order.id = result_.orders.size();
    order.side = side;
    order.limit = limit;
    order.qty = qty;
    order.sent = now_;
    open_orders_.emplace(order.id, OpenOrder{.side = side, .limit = limit, .qty = qty});
    schedule(after(now_, config_.order_latency), OrderArrival{order.id});
    return order.id;
}

void Simulation::collect_reports() {
    for (const Report& report : exchange_.take_reports()) {
        std::visit(Overloaded{
                       [&](const Ack& ack) {
                           result_.acks.push_back(ack);
                           schedule(after(now_, config_.response_latency), ack);
                       },
                       [&](const Fill& fill) {
                           result_.fills.push_back(fill);
                           result_.account.apply(fill, config_.fees);
                           schedule(after(now_, config_.response_latency), fill);
                       },
                   },
                   report);
    }
}

void Simulation::record_pnl(Timestamp time) {
    result_.pnl.push_back(
        {.time = time, .position = result_.account.position, .profit = result_.profit()});
}

}  // namespace

void Account::apply(const Fill& fill, const Fees& rates) {
    const auto qty = static_cast<std::int64_t>(fill.qty);
    const std::int64_t bought = fill.side == Side::Buy ? qty : -qty;
    position += bought;
    cash.raw -= bought * fill.price.raw;
    fees.raw +=
        qty * (fill.liquidity == Liquidity::Maker ? -rates.maker_rebate.raw : rates.taker_fee.raw);
}

Price Account::profit(Price twice_mid) const {
    // Doubled until the end, so that half a price unit isn't lost per share.
    return Price{(2 * (cash.raw - fees.raw) + position * twice_mid.raw) / 2};
}

RunResult run_backtest(const Config& config, std::span<const MarketEvent> events,
                       Strategy& strategy) {
    constexpr std::chrono::nanoseconds kZero{0};
    if (config.data_latency < kZero || config.order_latency < kZero ||
        config.response_latency < kZero) {
        throw std::invalid_argument("latencies can't be negative");
    }
    if (config.book_update_interval < kZero) {
        throw std::invalid_argument("the book update interval can't be negative");
    }
    if (config.pnl_interval <= kZero) {
        throw std::invalid_argument("the P&L interval must be positive");
    }
    return Simulation{config, events, strategy}.run();
}

std::vector<MidPoint> mid_prices(std::span<const MarketEvent> events) {
    std::vector<MidPoint> mids;
    Exchange exchange{Config{}};
    for (const MarketEvent& event : events) {
        exchange.on_market(event);
        const auto twice_mid = exchange.book().twice_mid();
        if (!exchange.is_open() || !twice_mid ||
            (!mids.empty() && mids.back().twice_mid == *twice_mid)) {
            continue;
        }
        const Timestamp now = time_of(event);
        if (!mids.empty() && mids.back().time == now) {
            mids.back().twice_mid = *twice_mid;
        } else {
            mids.push_back({.time = now, .twice_mid = *twice_mid});
        }
    }
    return mids;
}

}  // namespace lobsim::backtest
