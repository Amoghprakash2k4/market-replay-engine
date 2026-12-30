#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "book/books.hpp"
#include "common/timestamp.hpp"
#include "itch/handler.hpp"

namespace lobsim::book {

struct BuildStats {
    std::uint64_t executions = 0;  // E and C messages.
    // The order didn't exist, was too small, or traded too far from its price.
    std::uint64_t failed_executions = 0;
    std::uint64_t past_price = 0;  // C messages worse than displayed. One tick is allowed.
    // Any other message the book refused.
    std::uint64_t failed_updates = 0;
    // Messages that left a book crossed when it should not have been.
    std::uint64_t crossed = 0;
    // Messages that left a book crossed legitimately: orders pile up unmatched
    // while a stock is halted, until the auction that restarts trading.
    std::uint64_t crossed_in_halt = 0;
    std::uint64_t corrupt = 0;  // Full checks that found a problem.
    std::uint64_t full_checks = 0;
    // E messages whose order was not first in line at the best price. Reported,
    // not a failure: the exchange does this for about 0.2% of executions, and
    // ITCH doesn't say why.
    std::uint64_t out_of_turn = 0;
};

// Parser handler that keeps one book per stock and checks the exchange's
// messages against it. Books is FastBooks or MapBooks.
template <typename Books>
class BasicBookBuilder : public itch::NullHandler {
public:
#ifdef NDEBUG
    static constexpr std::uint64_t kDefaultCheckInterval = 10'000;
#else
    static constexpr std::uint64_t kDefaultCheckInterval = 1;
#endif

    // Runs the O(orders) corruption check on a book after every
    // `check_interval`th change to it. The cheap checks run on every message.
    explicit BasicBookBuilder(std::uint64_t check_interval = kDefaultCheckInterval,
                              Capacity capacity = {})
        : books_(capacity), check_interval_(check_interval) {}

    void on_stock_directory(const itch::StockDirectory& m) { entry(m.header.locate); }

    void on_trading_action(const itch::TradingAction& m);
    void on_add(const itch::AddOrder& m);
    void on_execute(const itch::ExecuteOrder& m);
    void on_execute_with_price(const itch::ExecuteOrderWithPrice& m);
    void on_cancel(const itch::CancelOrder& m);
    void on_delete(const itch::DeleteOrder& m);
    void on_replace(const itch::ReplaceOrder& m);

    // Fully checks every book. Call once at the end of the data.
    void check_all();

    // Null if nothing has been heard about the stock.
    [[nodiscard]] const typename Books::Book* book(itch::StockLocate locate) const {
        return books_.find(locate);
    }
    [[nodiscard]] std::uint64_t order_count() const;
    [[nodiscard]] const BuildStats& stats() const noexcept { return stats_; }
    // Descriptions of the first few problems.
    [[nodiscard]] const std::vector<std::string>& problems() const noexcept { return problems_; }

private:
    using Book = typename Books::Book;

    struct Entry {
        Book* book = nullptr;  // Owned by books_. Null until the stock is first seen.
        std::uint64_t changes = 0;
        // Assume trading until told otherwise, which is the stricter choice.
        bool trading = true;
        bool crossed = false;
        Timestamp trading_since;
    };

    Entry& entry(itch::StockLocate locate);
    void finish(Entry& entry, const itch::MessageHeader& header, const char* action, OrderId id,
                BookResult result, std::uint64_t& failures);
    void check_crossed(Entry& entry, const itch::MessageHeader& header, const char* action,
                       OrderId id);
    void full_check(const Entry& entry, const std::string& where);
    void note(const std::string& problem);

    Books books_;
    std::vector<Entry> entries_;
    std::uint64_t check_interval_;
    BuildStats stats_;
    std::vector<std::string> problems_;
};

using BookBuilder = BasicBookBuilder<FastBooks>;

}  // namespace lobsim::book
