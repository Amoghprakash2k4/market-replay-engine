#pragma once

#include "itch/messages.hpp"

namespace lobsim::itch {

// Base class for parser handlers: derive from it and define only the callbacks
// you need. These are deliberately NOT virtual. Parser::run is a template, so
// it calls the derived class's version directly and the compiler can inline it;
// a virtual call per message would block that. Never call through a
// NullHandler&: that would reach these empty versions.
struct NullHandler {
    void on_system_event(const SystemEvent& /*message*/) {}
    void on_stock_directory(const StockDirectory& /*message*/) {}
    void on_trading_action(const TradingAction& /*message*/) {}
    void on_add(const AddOrder& /*message*/) {}
    void on_execute(const ExecuteOrder& /*message*/) {}
    void on_execute_with_price(const ExecuteOrderWithPrice& /*message*/) {}
    void on_cancel(const CancelOrder& /*message*/) {}
    void on_delete(const DeleteOrder& /*message*/) {}
    void on_replace(const ReplaceOrder& /*message*/) {}
    void on_trade(const NonCrossTrade& /*message*/) {}

    // Called for every valid message, including types with no callback above,
    // after its own callback.
    void on_message(char /*type*/, const MessageHeader& /*header*/) {}
};

}  // namespace lobsim::itch
