#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "backtest/market_event.hpp"
#include "book/order_book.hpp"
#include "common/timestamp.hpp"

namespace lobsim::playground {

// Everything the web page asks of the engine. Answers are JSON. Prices are in units of
// 1/10,000 dollar and times in nanoseconds since midnight, as everywhere in the engine.

// One made-up market that is watched as it goes along.
class Demo {
public:
    Demo(std::uint32_t seed, std::uint32_t minutes);

    // The book just after `time`, and what traded since the last call. Going back in time
    // starts again from the beginning.
    [[nodiscard]] std::string view(Timestamp time);

    // What happens to the visitor's orders under both rules for fills. One order a line:
    // "time side price qty cancel", with side B or S, and cancel 0 for never.
    [[nodiscard]] std::string orders(std::string_view text) const;

    // The test strategy JoinBestBid under both rules: every 10 seconds it bids for 100
    // shares at the best price and waits `hold_ms`.
    [[nodiscard]] std::string backtest(std::uint32_t hold_ms) const;

private:
    std::uint32_t minutes_;
    std::vector<backtest::MarketEvent> events_;
    // Where `view` is.
    book::OrderBook book_;
    std::size_t next_ = 0;
    Timestamp time_{};

    void restart();
};

// Damages one message of a made-up feed and lets the engine's checks look at it. `fault` is
// none, lost, twice, shares, price, side, bit or cut. The same seed gives the same damage.
[[nodiscard]] std::string check_feed(std::uint32_t seed, std::uint32_t minutes,
                                     std::string_view fault);

// Rebuilds the book of a made-up day with the engine's fast books. Returns the number of messages.
[[nodiscard]] std::uint64_t rebuild(const std::vector<std::byte>& feed);

}  // namespace lobsim::playground
