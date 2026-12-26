#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "itch/handler.hpp"

namespace lobsim::itch {

// Stock locate -> symbol, filled from R messages.
class SymbolDirectory {
public:
    void add(const StockDirectory& message) {
        const std::size_t index = message.header.locate;
        if (index >= symbols_.size()) {
            symbols_.resize(index + 1);
        }
        if (symbols_[index].empty()) {
            ++count_;
        }
        symbols_[index] = message.symbol.view();
    }

    // Empty if the locate is unknown.
    [[nodiscard]] std::string_view symbol(StockLocate locate) const noexcept {
        return locate < symbols_.size() ? std::string_view{symbols_[locate]} : std::string_view{};
    }

    // Number of different locates, which can be fewer than the R messages.
    [[nodiscard]] std::size_t size() const noexcept { return count_; }

private:
    std::vector<std::string> symbols_;
    std::size_t count_ = 0;
};

// Passes on only one symbol's messages, plus system events, which apply to every
// stock. Compares the 2-byte locate instead of text, because most messages don't
// carry the symbol at all.
template <typename Handler>
class SymbolFilter : public NullHandler {
public:
    // The handler must outlive the filter.
    SymbolFilter(std::string symbol, Handler& handler)
        : symbol_(std::move(symbol)), handler_(handler) {}

    // Empty until the symbol's R message is seen; still empty at the end means
    // the symbol isn't in the file.
    [[nodiscard]] std::optional<StockLocate> locate() const noexcept { return locate_; }

    void on_system_event(const SystemEvent& m) { handler_.on_system_event(m); }
    void on_stock_directory(const StockDirectory& m) {
        if (m.symbol.view() == symbol_) {
            locate_ = m.header.locate;
            handler_.on_stock_directory(m);
        }
    }
    void on_trading_action(const TradingAction& m) {
        if (wanted(m.header)) {
            handler_.on_trading_action(m);
        }
    }
    void on_add(const AddOrder& m) {
        if (wanted(m.header)) {
            handler_.on_add(m);
        }
    }
    void on_execute(const ExecuteOrder& m) {
        if (wanted(m.header)) {
            handler_.on_execute(m);
        }
    }
    void on_execute_with_price(const ExecuteOrderWithPrice& m) {
        if (wanted(m.header)) {
            handler_.on_execute_with_price(m);
        }
    }
    void on_cancel(const CancelOrder& m) {
        if (wanted(m.header)) {
            handler_.on_cancel(m);
        }
    }
    void on_delete(const DeleteOrder& m) {
        if (wanted(m.header)) {
            handler_.on_delete(m);
        }
    }
    void on_replace(const ReplaceOrder& m) {
        if (wanted(m.header)) {
            handler_.on_replace(m);
        }
    }
    void on_trade(const NonCrossTrade& m) {
        if (wanted(m.header)) {
            handler_.on_trade(m);
        }
    }
    void on_message(char type, const MessageHeader& header) {
        if (type == 'S' || wanted(header)) {
            handler_.on_message(type, header);
        }
    }

private:
    [[nodiscard]] bool wanted(const MessageHeader& header) const noexcept {
        return locate_ == header.locate;
    }

    std::string symbol_;
    Handler& handler_;
    std::optional<StockLocate> locate_;
};

}  // namespace lobsim::itch
