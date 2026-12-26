#include "book/book_builder.hpp"

#include "common/timestamp.hpp"

namespace lobsim::book {

namespace {

const char* describe(BookResult result) {
    switch (result) {
        case BookResult::Ok:
            return "ok";
        case BookResult::UnknownOrder:
            return "unknown order";
        case BookResult::DuplicateOrder:
            return "duplicate order";
        case BookResult::ZeroQty:
            return "zero quantity";
        case BookResult::NotEnoughQty:
            return "not enough quantity";
    }
    return "unknown result";
}

std::string place(const itch::MessageHeader& header) {
    return to_string(header.time) + " locate " + std::to_string(header.locate);
}

// US stocks trade in cents from $1 up, and in hundredths of a cent below.
constexpr Price tick_size(Price price) {
    return price >= Price{Price::kScale} ? Price{100} : Price{1};
}

}  // namespace

void BookBuilder::on_trading_action(const itch::TradingAction& m) {
    Entry& e = entry(m.header.locate);
    const bool trading = m.state == 'T';
    if (trading && !e.trading) {
        e.trading_since = m.header.time;
    }
    e.trading = trading;
}

void BookBuilder::on_add(const itch::AddOrder& m) {
    Entry& e = entry(m.header.locate);
    finish(e, m.header, "add", m.id, e.book.add(m.id, m.side, m.price, m.qty),
           stats_.failed_updates);
}

void BookBuilder::on_execute(const itch::ExecuteOrder& m) {
    Entry& e = entry(m.header.locate);
    ++stats_.executions;
    if (!e.book.is_next_to_trade(m.id)) {
        ++stats_.out_of_turn;
    }
    finish(e, m.header, "execute", m.id, e.book.execute(m.id, m.qty), stats_.failed_executions);
}

void BookBuilder::on_execute_with_price(const itch::ExecuteOrderWithPrice& m) {
    Entry& e = entry(m.header.locate);
    ++stats_.executions;
    if (const Order* const order = e.book.find(m.id); order != nullptr) {
        // How much worse than displayed the order traded. One tick is normal:
        // Nasdaq displays some orders a tick away from the price they really
        // accept, so as not to lock another exchange's quote.
        const Price worse =
            order->side == Side::Buy ? m.price - order->price : order->price - m.price;
        if (worse > tick_size(order->price)) {
            ++stats_.failed_executions;
            note(place(m.header) + " execute " + std::to_string(m.id) + " at " +
                 to_string(m.price) + ", too far from its price " + to_string(order->price));
        }
    }
    finish(e, m.header, "execute", m.id, e.book.execute(m.id, m.qty), stats_.failed_executions);
}

void BookBuilder::on_cancel(const itch::CancelOrder& m) {
    Entry& e = entry(m.header.locate);
    finish(e, m.header, "cancel", m.id, e.book.cancel(m.id, m.cancelled_qty),
           stats_.failed_updates);
}

void BookBuilder::on_delete(const itch::DeleteOrder& m) {
    Entry& e = entry(m.header.locate);
    finish(e, m.header, "delete", m.id, e.book.remove(m.id), stats_.failed_updates);
}

void BookBuilder::on_replace(const itch::ReplaceOrder& m) {
    Entry& e = entry(m.header.locate);
    finish(e, m.header, "replace", m.old_id, e.book.replace(m.old_id, m.new_id, m.price, m.qty),
           stats_.failed_updates);
}

void BookBuilder::finish(Entry& e, const itch::MessageHeader& header, const char* action,
                         OrderId id, BookResult result, std::uint64_t& failures) {
    if (result != BookResult::Ok) {
        ++failures;
        note(place(header) + ' ' + action + ' ' + std::to_string(id) + ": " + describe(result));
    }
    check_crossed(e, header, action, id);
    if (++e.changes % check_interval_ == 0) {
        full_check(e, place(header));
    }
}

void BookBuilder::check_crossed(Entry& e, const itch::MessageHeader& header, const char* action,
                                OrderId id) {
    // A restart auction reports its trades just after trading resumes, so the
    // book may stay crossed briefly. It must never become crossed in trading.
    constexpr std::uint64_t kAuctionNs = 100'000'000;
    const bool was_crossed = e.crossed;
    e.crossed = e.book.is_crossed();
    if (!e.crossed) {
        return;
    }
    if (!e.trading || (was_crossed && header.time.ns - e.trading_since.ns <= kAuctionNs)) {
        ++stats_.crossed_in_halt;
        return;
    }
    ++stats_.crossed;
    note(place(header) + " crossed after " + action + ' ' + std::to_string(id) + ": bid " +
         to_string(e.book.best_bid().value_or(Price{})) + ", ask " +
         to_string(e.book.best_ask().value_or(Price{})));
}

void BookBuilder::check_all() {
    for (std::size_t locate = 0; locate < entries_.size(); ++locate) {
        if (entries_[locate]) {
            full_check(*entries_[locate], "final check, locate " + std::to_string(locate));
        }
    }
}

void BookBuilder::full_check(const Entry& e, const std::string& where) {
    ++stats_.full_checks;
    if (const std::string_view problem = e.book.find_corruption(); !problem.empty()) {
        ++stats_.corrupt;
        note(where + ": " + std::string{problem});
    }
}

const OrderBook* BookBuilder::book(itch::StockLocate locate) const {
    return locate < entries_.size() && entries_[locate] ? &entries_[locate]->book : nullptr;
}

std::uint64_t BookBuilder::order_count() const {
    std::uint64_t total = 0;
    for (const auto& e : entries_) {
        total += e ? e->book.order_count() : 0;
    }
    return total;
}

BookBuilder::Entry& BookBuilder::entry(itch::StockLocate locate) {
    if (locate >= entries_.size()) {
        entries_.resize(std::size_t{locate} + 1);
    }
    if (!entries_[locate]) {
        entries_[locate] = std::make_unique<Entry>();
    }
    return *entries_[locate];
}

void BookBuilder::note(const std::string& problem) {
    constexpr std::size_t kMaxProblems = 10;
    if (problems_.size() < kMaxProblems) {
        problems_.push_back(problem);
    }
}

}  // namespace lobsim::book
