#include "demo.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>

#include "backtest/simulator.hpp"
#include "backtest/strategies.hpp"
#include "book/book_builder.hpp"
#include "itch/reader.hpp"
#include "market.hpp"

namespace lobsim::playground {

namespace {

using namespace backtest;

// Enough JSON for numbers, lists and our own texts.
template <typename T>
std::string json(const T& value) {
    if constexpr (std::is_same_v<T, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_floating_point_v<T>) {
        // Rounded, so that every compiler writes the same digits.
        std::array<char, 64> text{};
        const auto end = std::to_chars(text.data(), text.data() + text.size(), value,
                                       std::chars_format::fixed, 4);
        return {text.data(), end.ptr};
    } else if constexpr (std::is_arithmetic_v<T>) {
        return std::to_string(value);
    } else {
        return '"' + std::string{value} + '"';
    }
}

template <typename Range, typename Write>
std::string json_list(const Range& range, Write write) {
    std::string text = "[";
    for (const auto& item : range) {
        text += (text.size() > 1 ? "," : "") + write(item);
    }
    return text + "]";
}

template <typename... T>
std::string json_row(const T&... values) {
    std::string text = "[";
    ((text += (text.size() > 1 ? "," : "") + json(values)), ...);
    return text + "]";
}

// "name":value, where the value is JSON already.
std::string field(std::string_view name, const std::string& value) {
    return json(name) + ":" + value;
}

const char* name_of(OrderStatus status) {
    constexpr std::array kNames{"in flight", "working", "filled", "cancelled", "rejected"};
    return kNames.at(static_cast<std::size_t>(status));
}

const char* name_of(FillReason reason) {
    constexpr std::array kNames{"took", "queue", "through", "incoming", "touch"};
    return kNames.at(static_cast<std::size_t>(reason));
}

const char* name_of(FillModel model) {
    return model == FillModel::Naive ? "naive" : "queue";
}

struct Wish {
    Timestamp time;
    Side side = Side::Buy;
    Price price;
    Qty qty = 0;
    Timestamp cancel;  // Zero: never.
};

std::vector<Wish> parse_wishes(std::string_view text) {
    std::vector<Wish> wishes;
    std::istringstream in{std::string{text}};
    Wish wish;
    char side = 0;
    while (in >> wish.time.ns >> side >> wish.price.raw >> wish.qty >> wish.cancel.ns) {
        if (side != 'B' && side != 'S') {
            throw std::invalid_argument("a side must be B or S");
        }
        wish.side = side == 'B' ? Side::Buy : Side::Sell;
        wishes.push_back(wish);
    }
    if (!in.eof()) {
        throw std::invalid_argument("an order needs: time side price qty cancel");
    }
    return wishes;
}

// Does what the visitor did, and notes how each order moves up its queue.
class Visitor : public Strategy {
public:
    explicit Visitor(std::vector<Wish> wishes) : wishes_(std::move(wishes)) {}

    void on_start(OrderGateway& gateway, const BookView& /*book*/) override {
        gateway_ = &gateway;
        for (const Wish& wish : wishes_) {
            gateway.set_timer(wish.time);
            if (wish.cancel.ns != 0) {
                gateway.set_timer(wish.cancel);
            }
        }
    }
    void on_timer(Timestamp now) override {
        while (sent_ < wishes_.size() && wishes_[sent_].time <= now) {
            const Wish& wish = wishes_[sent_++];
            gateway_->send_limit(wish.side, wish.price, wish.qty);
        }
        for (OurOrderId id = 1; id <= sent_; ++id) {  // Ids count up from 1.
            const Timestamp cancel = wishes_[id - 1].cancel;
            if (cancel.ns != 0 && cancel <= now && gateway_->open_orders().contains(id)) {
                gateway_->cancel(id);
            }
        }
    }
    void on_book_update(const BookView& /*book*/, Timestamp now) override {
        for (const auto& [id, order] : gateway_->open_orders()) {
            std::vector<std::pair<Timestamp, std::uint64_t>>& path = paths_[id];
            if (order.shares_ahead && (path.empty() || path.back().second != *order.shares_ahead)) {
                path.emplace_back(now, *order.shares_ahead);
            }
        }
    }

    // The shares ahead of an order, each time they changed.
    [[nodiscard]] const std::vector<std::pair<Timestamp, std::uint64_t>>& path(OurOrderId id) {
        return paths_[id];
    }

private:
    OrderGateway* gateway_ = nullptr;
    std::vector<Wish> wishes_;  // In the order they were sent.
    std::size_t sent_ = 0;
    std::map<OurOrderId, std::vector<std::pair<Timestamp, std::uint64_t>>> paths_;
};

std::string describe(const OrderRecord& order, const RunResult& result, Visitor& visitor) {
    std::vector<Fill> fills;
    std::copy_if(result.fills.begin(), result.fills.end(), std::back_inserter(fills),
                 [&](const Fill& fill) { return fill.order == order.id; });
    return "{" + field("status", json(name_of(order.status))) + "," +
           field("filled", json(order.filled)) + "," + field("finished", json(order.finished.ns)) +
           "," + field("ahead_at_entry", json(order.ahead_at_entry)) + "," +
           field("fills", json_list(fills,
                                    [](const Fill& fill) {
                                        return json_row(fill.time.ns, fill.price.raw, fill.qty,
                                                        name_of(fill.reason));
                                    })) +
           "," +
           field("ahead",
                 json_list(visitor.path(order.id),
                           [](const auto& step) { return json_row(step.first.ns, step.second); })) +
           "}";
}

constexpr std::array<std::uint64_t, 5> kHorizons{0, kSecond / 100, kSecond / 10, kSecond,
                                                 10 * kSecond};

// Cents per share that the mid moved in our favour after our waiting orders filled. The same
// sums as mark_outs in python/research/metrics.py.
std::vector<double> mark_outs(const RunResult& result, const std::vector<MidPoint>& mids,
                              Timestamp close) {
    std::vector<double> cents;
    for (const std::uint64_t horizon : kHorizons) {
        std::int64_t twice_gain = 0;
        std::int64_t shares = 0;
        for (const Fill& fill : result.fills) {
            const Timestamp later{fill.time.ns + horizon};
            const auto next = std::upper_bound(
                mids.begin(), mids.end(), later,
                [](Timestamp time, const MidPoint& point) { return time < point.time; });
            if (fill.liquidity != Liquidity::Maker || later > close || next == mids.begin()) {
                continue;
            }
            const std::int64_t twice_move = std::prev(next)->twice_mid.raw - 2 * fill.price.raw;
            twice_gain += (fill.side == Side::Buy ? twice_move : -twice_move) * fill.qty;
            shares += fill.qty;
        }
        cents.push_back(shares == 0 ? 0.0
                                    : static_cast<double>(twice_gain) /
                                          static_cast<double>(shares) / 200.0);
    }
    return cents;
}

std::string summarize(const RunResult& result, const std::vector<MidPoint>& mids, Timestamp close) {
    std::uint64_t orders = 0;
    std::uint64_t complete = 0;
    std::uint64_t sent = 0;
    std::uint64_t filled = 0;
    std::vector<std::uint64_t> ahead;
    for (const OrderRecord& order : result.orders) {
        if (order.limit && order.status != OrderStatus::Rejected) {
            ++orders;
            complete += order.filled == order.qty ? 1U : 0U;
            sent += order.qty;
            filled += order.filled;
            ahead.push_back(order.ahead_at_entry);
        }
    }
    std::sort(ahead.begin(), ahead.end());
    const double profit = static_cast<double>(result.profit().raw);
    return "{" + field("orders", json(orders)) + "," + field("complete", json(complete)) + "," +
           field("sent", json(sent)) + "," + field("shares", json(filled)) + "," +
           field("ahead", json(ahead.empty() ? 0 : ahead[ahead.size() / 2])) + "," +
           field("profit", json(profit / Price::kScale)) + "," +
           field("cents_per_share",
                 json(filled == 0 ? 0.0 : profit / 100.0 / static_cast<double>(filled))) +
           "," +
           field("mark_outs", json_list(mark_outs(result, mids, close),
                                        [](double cents) { return json(cents); })) +
           "}";
}

// Where each message starts, without the feed's own checks: the feed is still whole here.
std::vector<std::size_t> message_starts(const std::vector<std::byte>& feed) {
    std::vector<std::size_t> starts;
    for (std::size_t at = 0; at < feed.size();) {
        starts.push_back(at);
        at += 2 + (std::to_integer<std::size_t>(feed[at]) << 8U) +
              std::to_integer<std::size_t>(feed[at + 1]);
    }
    return starts;
}

// A builder that remembers which message made it complain first.
class Watch : public book::BasicBookBuilder<book::MapBooks> {
public:
    // Simple books: a damaged order id can be huge, and the fast book's array is as long as
    // the highest id. The checks are the same.
    Watch() : BasicBookBuilder(1'000) {}

    void on_message(char /*type*/, const itch::MessageHeader& header) {
        ++messages;
        if (first == 0 && has_problem()) {
            first = messages;
            time = header.time;
        }
    }
    [[nodiscard]] bool has_problem() const {
        const book::BuildStats& s = stats();
        return s.failed_executions + s.failed_updates + s.crossed + s.corrupt != 0;
    }

    std::uint64_t messages = 0;
    std::uint64_t first = 0;  // Zero: no complaint.
    Timestamp time{};
};

struct Damage {
    std::size_t message = 0;  // Counted from 1, as in the whole feed.
    std::string what;
};

// Offsets inside a message, from its length field on. See the ITCH 5.0 specification.
constexpr std::size_t kType = 2;
constexpr std::size_t kSide = 21;
constexpr std::size_t kAddQty = 22;
constexpr std::size_t kExecuteQty = 21;
constexpr std::size_t kAddPrice = 34;

void put(std::vector<std::byte>& feed, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        feed[at + i] = static_cast<std::byte>((value >> (24U - 8U * i)) & 0xFFU);
    }
}

std::uint32_t get(const std::vector<std::byte>& feed, std::size_t at) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value = (value << 8U) | std::to_integer<std::uint32_t>(feed[at + i]);
    }
    return value;
}

Damage damage(std::vector<std::byte>& feed, std::string_view fault, std::uint32_t seed) {
    if (fault == "none") {
        return {};
    }
    std::mt19937_64 random{seed};
    const std::vector<std::size_t> starts = message_starts(feed);
    const bool only_adds = fault == "price" || fault == "side";
    std::size_t chosen = 0;
    char type = 0;
    do {
        // In the middle half: early enough for the checks to have time to notice.
        chosen = starts.size() / 4 + random() % (starts.size() / 2);
        type = std::to_integer<char>(feed[starts[chosen] + kType]);
    } while (only_adds ? type != 'A' : fault == "shares" && type != 'A' && type != 'E');

    const std::size_t at = starts[chosen];
    const auto begin = feed.begin() + static_cast<std::ptrdiff_t>(at);
    const std::size_t size = starts[chosen + 1] - at;
    std::string what = "Message " + std::to_string(chosen + 1) + ", type " + type + ": ";
    if (fault == "lost") {
        feed.erase(begin, begin + static_cast<std::ptrdiff_t>(size));
        what += "lost";
    } else if (fault == "twice") {
        const std::vector<std::byte> copy{begin, begin + static_cast<std::ptrdiff_t>(size)};
        feed.insert(begin, copy.begin(), copy.end());
        what += "sent twice";
    } else if (fault == "shares") {
        const std::size_t where = at + (type == 'A' ? kAddQty : kExecuteQty);
        const std::uint32_t before = get(feed, where);
        put(feed, where, before + 100);
        what += std::to_string(before) + " shares became " + std::to_string(before + 100);
    } else if (fault == "price") {
        const Price before{static_cast<std::int64_t>(get(feed, at + kAddPrice))};
        const Price after = before + Price{random() % 2 == 0 ? 1'000 : -1'000};
        put(feed, at + kAddPrice, static_cast<std::uint32_t>(after.raw));
        what += "$" + to_string(before) + " became $" + to_string(after);
    } else if (fault == "side") {
        const bool buy = std::to_integer<char>(feed[at + kSide]) == 'B';
        feed[at + kSide] = static_cast<std::byte>(buy ? 'S' : 'B');
        what += buy ? "a buy order became a sell order" : "a sell order became a buy order";
    } else if (fault == "bit") {
        const std::size_t byte = random() % size;
        const std::size_t bit = random() % 8;
        feed[at + byte] ^= static_cast<std::byte>(1U << bit);
        what += "bit " + std::to_string(bit) + " of byte " + std::to_string(byte) + " flipped";
    } else if (fault == "cut") {
        feed.resize(at + 1 + random() % (size - 1));
        what += "the feed ends in the middle of it";
    } else {
        throw std::invalid_argument("unknown fault: " + std::string{fault});
    }
    return {chosen + 1, what};
}

}  // namespace

Demo::Demo(std::uint32_t seed, std::uint32_t minutes)
    : minutes_(minutes), events_(load_day(make_market(seed, minutes), "DEMO")) {}

void Demo::restart() {
    std::destroy_at(&book_);  // A book can't be assigned.
    std::construct_at(&book_);
    next_ = 0;
}

std::string Demo::view(Timestamp time) {
    if (time < time_) {
        restart();
    }
    time_ = time;
    constexpr std::size_t kTrades = 20;
    std::vector<std::string> trades;
    for (; next_ < events_.size() && time_of(events_[next_]) <= time; ++next_) {
        if (const auto* const m = std::get_if<itch::ExecuteOrder>(&events_[next_])) {
            const book::Order& order = *book_.find(m->id);
            trades.push_back(json_row(m->header.time.ns, order.side == Side::Buy ? "B" : "S",
                                      order.price.raw, m->qty));
        }
        update_book(book_, events_[next_]);
    }
    trades.erase(trades.begin(),
                 trades.end() - static_cast<std::ptrdiff_t>(std::min(trades.size(), kTrades)));
    const auto side = [&](Side which) {
        return json_list(book_.depth(which, 8), [](const book::LevelSummary& level) {
            return json_row(level.price.raw, level.qty, level.orders);
        });
    };
    return "{" + field("messages", json(next_)) + "," +
           field("done", json(next_ == events_.size())) + "," + field("bids", side(Side::Buy)) +
           "," + field("asks", side(Side::Sell)) + "," +
           field("trades", json_list(trades, [](const std::string& row) { return row; })) + "}";
}

std::string Demo::orders(std::string_view text) const {
    const std::vector<Wish> wishes = parse_wishes(text);
    std::string answer = "{";
    for (const FillModel model : {FillModel::Naive, FillModel::QueueAware}) {
        Visitor visitor{wishes};
        const RunResult result = run_backtest({.fill_model = model}, events_, visitor);
        answer += (answer.size() > 1 ? "," : "") +
                  field(name_of(model), json_list(result.orders, [&](const OrderRecord& order) {
                            return describe(order, result, visitor);
                        }));
    }
    return answer + "}";
}

std::string Demo::backtest(std::uint32_t hold_ms) const {
    const Timestamp close{kOpen + std::uint64_t{minutes_} * 60 * kSecond};
    const Schedule schedule{.start = Timestamp{kOpen + 60 * kSecond},
                            .end = Timestamp{close.ns - 60 * kSecond},
                            .every = std::chrono::seconds{10}};
    const std::vector<MidPoint> mids = mid_prices(events_);
    std::string answer = "{";
    for (const FillModel model : {FillModel::Naive, FillModel::QueueAware}) {
        JoinBestBid trader{schedule, std::chrono::milliseconds{hold_ms}, 100};
        const RunResult result = run_backtest({.fill_model = model}, events_, trader);
        answer +=
            (answer.size() > 1 ? "," : "") + field(name_of(model), summarize(result, mids, close));
    }
    return answer + "}";
}

std::string check_feed(std::uint32_t seed, std::uint32_t minutes, std::string_view fault) {
    std::vector<std::byte> feed = make_market(seed, minutes);
    const Damage done = damage(feed, fault, seed);
    Watch watch;
    const itch::ParseResult parsed = itch::Parser{feed}.run(watch);
    watch.check_all();
    const bool stopped = parsed.status != itch::ParseStatus::Complete;
    const std::uint64_t first = watch.first != 0 ? watch.first : stopped ? parsed.messages + 1 : 0;
    const book::BuildStats& s = watch.stats();
    return "{" + field("damaged", json(done.message)) + "," + field("what", json(done.what)) + "," +
           field("caught", json(stopped || watch.has_problem())) + "," +
           field("first", json(first)) + "," + field("time", json(watch.time.ns)) + "," +
           field("messages", json(parsed.messages)) + "," + field("stopped", json(stopped)) + "," +
           field("executions", json(s.executions)) + "," +
           field("failed_executions", json(s.failed_executions)) + "," +
           field("failed_updates", json(s.failed_updates)) + "," +
           field("crossed", json(s.crossed)) + "," + field("corrupt", json(s.corrupt)) + "," +
           field("problems", json_list(watch.problems(),
                                       [](const std::string& problem) { return json(problem); })) +
           "}";
}

std::uint64_t rebuild(const std::vector<std::byte>& feed) {
    book::BookBuilder builder;
    const itch::ParseResult result = itch::Parser{feed}.run(builder);
    builder.check_all();
    if (result.status != itch::ParseStatus::Complete || !builder.problems().empty()) {
        throw std::logic_error("a whole feed must have no problems");
    }
    return result.messages;
}

}  // namespace lobsim::playground
