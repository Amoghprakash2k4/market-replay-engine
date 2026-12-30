#include "market.hpp"

#include <algorithm>
#include <optional>
#include <random>

#include "book/order_book.hpp"
#include "itch/encoder.hpp"

namespace lobsim::playground {

namespace {

constexpr std::uint16_t kLocate = 1;
constexpr std::int64_t kCent = Price::kScale / 100;
constexpr Price kStartPrice{50 * Price::kScale};

class Market {
public:
    explicit Market(std::uint32_t seed) : random_(seed) {}

    std::vector<std::byte> run(std::uint32_t minutes) {
        begin('R').text("DEMO", 8).chr('Q').chr('N').u32(100).chr('N').chr('C').text("Z", 2);
        out_.chr('P').chr('N').chr('N').chr('1').chr('N').u32(0).chr('N');
        begin('H').text("DEMO", 8).chr('T').chr(' ').text("", 4);
        for (int i = 0; i < kUsualOrders; ++i) {
            now_ += kSecond;
            add_order();
        }
        now_ = kOpen;
        begin('S').chr('Q');
        const std::uint64_t close = kOpen + std::uint64_t{minutes} * 60 * kSecond;
        while (true) {
            now_ += 1 + below(2 * kUsualGap);
            if (now_ >= close) {
                break;
            }
            step();
        }
        now_ = close;
        begin('S').chr('M');
        return out_.take();
    }

private:
    // Chosen so that queues, how fast they shrink, fill rates and mark-outs are like Intel's
    // on the real day. Never by looking at profit.
    static constexpr int kUsualOrders = 60;
    static constexpr int kRandomTrades = 1;  // Per 1,000 steps.
    static constexpr int kHurry = 60;        // Percent of all steps, while the price is wrong.
    static constexpr int kFickle = 95;       // Percent of cancels that hit one of the newest.
    static constexpr std::uint64_t kNewest = 6;
    static constexpr std::uint64_t kUsualGap = kSecond / 40;
    static constexpr std::uint64_t kValueMoves = 12 * kSecond;  // On average.

    // Not std::uniform_int_distribution: every standard library has its own.
    std::uint64_t below(std::uint64_t n) { return random_() % n; }
    bool chance(std::uint64_t percent) { return below(100) < percent; }

    itch::Encoder& begin(char type) { return out_.begin(type, kLocate, 0, now_); }

    void step() {
        if (now_ >= value_moves_) {
            value_moves_ = now_ + below(2 * kValueMoves);
            value_ += chance(50) ? kCent : -kCent;
        }
        const std::int64_t twice_mid = book_.twice_mid().value_or(Price{2 * value_}).raw;
        const std::int64_t gap = 2 * value_ - twice_mid;
        wrong_side_ = gap > kCent    ? std::optional{Side::Sell}
                      : gap < -kCent ? std::optional{Side::Buy}
                                     : std::nullopt;
        if (const auto side = wrong_side_; side && chance(kHurry)) {
            if (chance(60)) {
                trade(*side);
            } else {
                cancel_best(*side);
            }
            return;
        }
        const std::uint64_t live = live_.size();
        if (below(1000) < kRandomTrades) {
            trade(chance(50) ? Side::Buy : Side::Sell);
            return;
        }
        // The more orders there are, the more of them leave. That keeps their number steady.
        const std::uint64_t what = below(kUsualOrders + live);
        if (what < kUsualOrders) {
            add_order();
        } else {
            // Most orders that leave have only just come. The others stay, and get to the front.
            const std::uint64_t among = chance(kFickle) ? std::min(live, kNewest) : live;
            cancel(live_[live - 1 - below(among)]);
        }
    }

    void add_order() {
        const Side side = chance(50) ? Side::Buy : Side::Sell;
        // Counted from the other side's best price, so an order never trades on arrival and
        // a gap between the best prices soon closes.
        const auto other = side == Side::Buy ? book_.best_ask() : book_.best_bid();
        std::int64_t away = chance(45) ? 1 : 2 + static_cast<std::int64_t>(below(9));
        if (wrong_side_ == side) {
            ++away;  // Nobody joins a queue that is about to be run over.
        }
        const std::int64_t sign = side == Side::Buy ? -1 : 1;
        const Price price{other.value_or(kStartPrice).raw + sign * away * kCent};
        const auto qty = static_cast<Qty>(100 * (1 + below(chance(5) ? 10 : 3)));
        const OrderId id = next_id_++;
        begin('A').u64(id).chr(side == Side::Buy ? 'B' : 'S').u32(qty).text("DEMO", 8);
        out_.u32(static_cast<std::uint64_t>(price.raw));
        book_.add(id, side, price, qty);
        live_.push_back(id);
    }

    // Someone doesn't want to wait, and takes what is at the front of the queue.
    void trade(Side waiting) {
        auto left = static_cast<Qty>(100 * (1 + below(chance(25) ? 20 : 5)));
        for (const book::Order& order : best_queue(waiting)) {
            const Qty qty = std::min(left, order.qty);
            const OrderId id = order.id;
            begin('E').u64(id).u32(qty).u64(next_match_++);
            book_.execute(id, qty);
            forget_if_gone(id);
            left -= qty;
            if (left == 0) {
                return;
            }
        }
    }

    void cancel_best(Side side) {
        const std::vector<book::Order> queue = best_queue(side);
        if (!queue.empty()) {
            cancel(queue[below(queue.size())].id);
        }
    }

    [[nodiscard]] std::vector<book::Order> best_queue(Side side) const {
        const auto best = side == Side::Buy ? book_.best_bid() : book_.best_ask();
        return best ? book_.queue(side, *best) : std::vector<book::Order>{};
    }

    void cancel(OrderId id) {
        const Qty qty = book_.find(id)->qty;
        if (qty > 100 && chance(15)) {
            begin('X').u64(id).u32(100);
            book_.cancel(id, 100);
            return;
        }
        begin('D').u64(id);
        book_.remove(id);
        forget_if_gone(id);
    }

    void forget_if_gone(OrderId id) {
        if (book_.find(id) == nullptr) {
            live_.erase(std::find(live_.begin(), live_.end(), id));
        }
    }

    std::mt19937_64 random_;  // 64 bits: waits are in nanoseconds.
    itch::Encoder out_;
    book::OrderBook book_;
    std::vector<OrderId> live_;  // Oldest first.
    std::uint64_t now_ = kOpen - 600 * kSecond;
    std::int64_t value_ = kStartPrice.raw;
    std::uint64_t value_moves_ = 0;
    // The side whose best orders are now a bargain for those who know the value.
    std::optional<Side> wrong_side_;
    OrderId next_id_ = 1;
    std::uint64_t next_match_ = 1;
};

}  // namespace

std::vector<std::byte> make_market(std::uint32_t seed, std::uint32_t minutes) {
    return Market{seed}.run(minutes);
}

}  // namespace lobsim::playground
