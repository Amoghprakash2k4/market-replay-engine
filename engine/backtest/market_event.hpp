#pragma once

#include <span>
#include <string>
#include <variant>
#include <vector>

#include "book/order_book.hpp"
#include "common/timestamp.hpp"
#include "itch/messages.hpp"

namespace lobsim::backtest {

// Any message about one stock that matters to a backtest.
using MarketEvent = std::variant<itch::SystemEvent, itch::TradingAction, itch::AddOrder,
                                 itch::ExecuteOrder, itch::ExecuteOrderWithPrice, itch::CancelOrder,
                                 itch::DeleteOrder, itch::ReplaceOrder, itch::NonCrossTrade>;

// Combines lambdas into one visitor with an overload per event type.
template <typename... Lambdas>
struct Overloaded : Lambdas... {
    using Lambdas::operator()...;
};

[[nodiscard]] inline Timestamp time_of(const MarketEvent& event) {
    return std::visit([](const auto& m) { return m.header.time; }, event);
}

// Updates the book. Throws std::invalid_argument if the event doesn't fit it,
// because every result after a missed message would be wrong.
void update_book(book::OrderBook& book, const MarketEvent& event);

// One stock's whole day, held in memory so that many runs can share one pass over
// the file. Throws std::runtime_error if the file is damaged or lacks the symbol.
[[nodiscard]] std::vector<MarketEvent> load_day(std::span<const std::byte> file,
                                                const std::string& symbol);

}  // namespace lobsim::backtest
