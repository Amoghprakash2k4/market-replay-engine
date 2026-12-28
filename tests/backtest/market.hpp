#pragma once

#include <vector>

#include "backtest/market_event.hpp"

namespace lobsim::backtest {

// Builds a small made-up market, one event at a time. Prices are in cents.
class Market {
public:
    static constexpr Price cents(std::int64_t c) { return Price{c * 100}; }

    // Opens for trading at time 0.
    Market() { system(0, 'Q'); }

    Market& system(std::uint64_t ns, char code) {
        return push(itch::SystemEvent{.header = at(ns), .code = code});
    }
    Market& state(std::uint64_t ns, char state) {
        return push(itch::TradingAction{.header = at(ns), .symbol = {}, .state = state});
    }
    Market& add(std::uint64_t ns, OrderId id, Side side, std::int64_t price, Qty qty) {
        itch::AddOrder m;
        m.header = at(ns);
        m.id = id;
        m.side = side;
        m.price = cents(price);
        m.qty = qty;
        return push(m);
    }
    Market& execute(std::uint64_t ns, OrderId id, Qty qty) {
        return push(itch::ExecuteOrder{.header = at(ns), .id = id, .qty = qty, .match_number = 0});
    }
    Market& auction(std::uint64_t ns, OrderId id, Qty qty, std::int64_t price) {
        return push(itch::ExecuteOrderWithPrice{.header = at(ns),
                                                .id = id,
                                                .qty = qty,
                                                .match_number = 0,
                                                .printable = false,
                                                .price = cents(price)});
    }
    Market& cancel(std::uint64_t ns, OrderId id, Qty qty) {
        return push(itch::CancelOrder{.header = at(ns), .id = id, .cancelled_qty = qty});
    }
    Market& remove(std::uint64_t ns, OrderId id) {
        return push(itch::DeleteOrder{.header = at(ns), .id = id});
    }
    Market& replace(std::uint64_t ns, OrderId old_id, OrderId new_id, std::int64_t price, Qty qty) {
        return push(itch::ReplaceOrder{.header = at(ns),
                                       .old_id = old_id,
                                       .new_id = new_id,
                                       .qty = qty,
                                       .price = cents(price)});
    }
    Market& hidden(std::uint64_t ns, std::int64_t price, Qty qty) {
        itch::NonCrossTrade m;
        m.header = at(ns);
        m.qty = qty;
        m.price = cents(price);
        return push(m);
    }

    [[nodiscard]] const std::vector<MarketEvent>& events() const { return events_; }

private:
    static itch::MessageHeader at(std::uint64_t ns) {
        return {.locate = 1, .tracking = 0, .time = Timestamp{ns}};
    }
    Market& push(const MarketEvent& event) {
        events_.push_back(event);
        return *this;
    }

    std::vector<MarketEvent> events_;
};

}  // namespace lobsim::backtest
