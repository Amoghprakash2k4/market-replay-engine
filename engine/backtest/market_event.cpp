#include "backtest/market_event.hpp"

#include <stdexcept>

#include "itch/reader.hpp"
#include "itch/symbols.hpp"

namespace lobsim::backtest {

namespace {

struct Collector : itch::NullHandler {
    std::vector<MarketEvent> events;

    void on_system_event(const itch::SystemEvent& m) { events.emplace_back(m); }
    void on_trading_action(const itch::TradingAction& m) { events.emplace_back(m); }
    void on_add(const itch::AddOrder& m) { events.emplace_back(m); }
    void on_execute(const itch::ExecuteOrder& m) { events.emplace_back(m); }
    void on_execute_with_price(const itch::ExecuteOrderWithPrice& m) { events.emplace_back(m); }
    void on_cancel(const itch::CancelOrder& m) { events.emplace_back(m); }
    void on_delete(const itch::DeleteOrder& m) { events.emplace_back(m); }
    void on_replace(const itch::ReplaceOrder& m) { events.emplace_back(m); }
    void on_trade(const itch::NonCrossTrade& m) { events.emplace_back(m); }
};

}  // namespace

void update_book(book::OrderBook& book, const MarketEvent& event) {
    using book::BookResult;
    const BookResult result = std::visit(
        Overloaded{
            [&](const itch::AddOrder& m) { return book.add(m.id, m.side, m.price, m.qty); },
            [&](const itch::ExecuteOrder& m) { return book.execute(m.id, m.qty); },
            [&](const itch::ExecuteOrderWithPrice& m) { return book.execute(m.id, m.qty); },
            [&](const itch::CancelOrder& m) { return book.cancel(m.id, m.cancelled_qty); },
            [&](const itch::DeleteOrder& m) { return book.remove(m.id); },
            [&](const itch::ReplaceOrder& m) {
                return book.replace(m.old_id, m.new_id, m.price, m.qty);
            },
            [](const auto&) { return BookResult::Ok; },
        },
        event);
    if (result != BookResult::Ok) {
        throw std::invalid_argument("market event doesn't fit the book at " +
                                    to_string(time_of(event)));
    }
}

std::vector<MarketEvent> load_day(std::span<const std::byte> file, const std::string& symbol) {
    Collector collector;
    itch::SymbolFilter filter{symbol, collector};
    if (itch::Parser{file}.run(filter).status != itch::ParseStatus::Complete) {
        throw std::runtime_error("the market data did not parse to the end");
    }
    if (!filter.locate()) {
        throw std::runtime_error("symbol not found: " + symbol);
    }
    return std::move(collector.events);
}

}  // namespace lobsim::backtest
