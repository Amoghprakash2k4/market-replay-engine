// Compares the queue model with an exchange that really has our order in its book.
#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <vector>

#include "backtest/exchange.hpp"
#include "market.hpp"

namespace lobsim::backtest {
namespace {

constexpr OrderId kOurs = 0;

// A matching engine too simple to be wrong: a list of bids in the order they came.
class Matcher {
public:
    struct Bid {
        OrderId id = 0;
        std::int64_t price = 0;
        Qty qty = 0;
    };
    struct Trade {
        OrderId id = 0;
        Qty qty = 0;
    };

    void add(OrderId id, std::int64_t price, Qty qty) { bids_.push_back({id, price, qty}); }
    // Sells up to `qty` at `limit` or better: best price first, then the oldest.
    std::vector<Trade> sell(std::int64_t limit, Qty qty) {
        std::vector<Trade> trades;
        while (qty > 0) {
            const auto best = std::ranges::max_element(bids_, {}, &Bid::price);
            if (best == bids_.end() || best->price < limit) {
                break;
            }
            const Qty traded = std::min(qty, best->qty);
            trades.push_back({best->id, traded});
            qty -= traded;
            reduce(best->id, traded);
        }
        return trades;
    }
    void reduce(OrderId id, Qty qty) {
        const auto bid = find(id);
        bid->qty -= qty;
        if (bid->qty == 0) {
            bids_.erase(bid);
        }
    }
    void remove(OrderId id) { bids_.erase(find(id)); }
    [[nodiscard]] const std::vector<Bid>& bids() const { return bids_; }

private:
    std::vector<Bid>::iterator find(OrderId id) { return std::ranges::find(bids_, id, &Bid::id); }

    std::vector<Bid> bids_;
};

// The same random orders go to two matchers. `history` never heard of us, like the
// real market, and what it does becomes the simulator's input. `truth` has our
// order in its queue. The simulator must work out truth from history.
void check_sequence(unsigned seed) {
    SCOPED_TRACE(testing::Message() << "seed " << seed);
    std::mt19937 rng{seed};
    const auto random = [&](unsigned low, unsigned high) { return low + rng() % (high - low + 1); };

    Matcher history;
    Matcher truth;
    Market market;
    Exchange exchange{Config{}};
    std::size_t played = 0;
    const auto play = [&] {
        for (; played < market.events().size(); ++played) {
            exchange.on_market(market.events()[played]);
        }
    };
    play();  // Opens the market.
    OrderRecord ours;
    ours.id = 1;
    ours.qty = random(1, 60);
    ours.limit = Market::cents(random(1, 4));
    Qty truly_filled = 0;
    OrderId next_id = 1;

    constexpr unsigned kSteps = 60;
    const unsigned join_at = random(0, 20);
    for (unsigned step = 0; step < kSteps; ++step) {
        if (step == join_at) {
            truth.add(kOurs, ours.limit->raw / 100, ours.qty);
            exchange.submit(ours, Timestamp{step});
        }
        const unsigned action = rng() % 10;
        if (action < 5 || history.bids().empty()) {
            const std::int64_t price = random(1, 4);
            const Qty qty = random(1, 50);
            history.add(next_id, price, qty);
            truth.add(next_id, price, qty);
            market.add(step, next_id++, Side::Buy, price, qty);
        } else if (action < 8) {
            const std::int64_t limit = random(1, 4);
            const Qty qty = random(1, 80);
            Qty left = qty;
            for (const Matcher::Trade& trade : history.sell(limit, qty)) {
                market.execute(step, trade.id, trade.qty);
                left -= trade.qty;
            }
            // Unmatched shares join the book for a moment, as history saw it.
            if (left > 0) {
                market.add(step, next_id, Side::Sell, limit, left).remove(step, next_id);
                ++next_id;
            }
            for (const Matcher::Trade& trade : truth.sell(limit, qty)) {
                truly_filled += trade.id == kOurs ? trade.qty : 0;
            }
        } else {
            const Matcher::Bid bid = history.bids()[rng() % history.bids().size()];
            if (action == 8 && bid.qty > 1) {
                const Qty qty = random(1, bid.qty - 1);
                history.reduce(bid.id, qty);
                truth.reduce(bid.id, qty);
                market.cancel(step, bid.id, qty);
            } else {
                history.remove(bid.id);
                truth.remove(bid.id);
                market.remove(step, bid.id);
            }
        }
        play();
        ASSERT_EQ(ours.filled, truly_filled) << "after step " << step;
    }
}

// In parts, so that they can run at the same time.
constexpr unsigned kParts = 10;
constexpr unsigned kSequencesPerPart = 10'000;

class ExchangeProperty : public testing::TestWithParam<unsigned> {};

TEST_P(ExchangeProperty, QueueModelMatchesARealQueue) {
    for (unsigned i = 0; i < kSequencesPerPart; ++i) {
        check_sequence(GetParam() * kSequencesPerPart + i);
        if (HasFatalFailure()) {
            return;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Parts, ExchangeProperty, testing::Range(0U, kParts));

}  // namespace
}  // namespace lobsim::backtest
