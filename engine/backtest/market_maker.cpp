#include "backtest/market_maker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <utility>

namespace lobsim::backtest {

namespace {

constexpr std::int64_t kTick = Price::kScale / 100;  // One cent.
constexpr std::uint64_t kSecond = 1'000'000'000;

}  // namespace

void MarketMaker::on_start(OrderGateway& gateway, const BookView& book) {
    gateway_ = &gateway;
    book_ = &book;
    position_ = 0;
    bid_ = ask_ = closing_ = Working{};
    forget();
    const auto early = static_cast<std::uint64_t>(warm_up().count()) * kSecond;
    gateway.set_timer(Timestamp{settings_.start.ns - early});
}

void MarketMaker::on_timer(Timestamp now) {
    if (now < settings_.end) {
        observe(*book_);
    }
    on_book_update(*book_, now);
    const bool done = now >= settings_.end && position_ == 0 && bid_.id == 0 && ask_.id == 0;
    if (!done) {
        gateway_->set_timer(Timestamp{now.ns + kSecond});
    }
}

void MarketMaker::on_book_update(const BookView& book, Timestamp now) {
    if (now < settings_.start) {
        return;
    }
    if (now >= settings_.end) {
        close_position();
        return;
    }
    const Targets wanted = targets(book, now, position_);
    quote(bid_, Side::Buy, wanted.bid);
    quote(ask_, Side::Sell, wanted.ask);
}

void MarketMaker::quote(Working& order, Side side, std::optional<Price> target) {
    // If all of it trades, would we hold too much?
    const std::int64_t size = order.id != 0 ? order.left : settings_.qty;
    const std::int64_t held = side == Side::Buy ? position_ : -position_;
    if (held + size > settings_.max_position) {
        target.reset();
    }
    if (order.id == 0) {
        if (target) {
            order = {.id = gateway_->send_limit(side, *target, settings_.qty),
                     .price = *target,
                     .left = settings_.qty};
        }
    } else if (!target ||
               std::abs(target->raw - order.price.raw) >= settings_.requote_ticks * kTick) {
        cancel(order);
    }
}

void MarketMaker::close_position() {
    cancel(bid_);
    cancel(ask_);
    // Not before both are gone, or they could still change what we hold.
    if (bid_.id == 0 && ask_.id == 0 && closing_.id == 0 && position_ != 0) {
        const auto qty = static_cast<Qty>(std::abs(position_));
        const Side side = position_ > 0 ? Side::Sell : Side::Buy;
        closing_ = {.id = gateway_->send_market(side, qty), .left = qty};
    }
}

void MarketMaker::cancel(Working& order) {
    if (order.id != 0 && !order.cancelling) {
        gateway_->cancel(order.id);
        order.cancelling = true;
    }
}

void MarketMaker::on_fill(const Fill& fill) {
    const std::int64_t qty = fill.qty;
    position_ += fill.side == Side::Buy ? qty : -qty;
    for (Working* const order : {&bid_, &ask_, &closing_}) {
        if (order->id == fill.order) {
            order->left -= fill.qty;
            if (order->left == 0) {
                *order = Working{};
            }
        }
    }
}

void MarketMaker::on_order_ack(const Ack& ack) {
    if (ack.type == AckType::Accepted) {
        return;
    }
    // An answer about an order that is already gone matches none of them.
    for (Working* const order : {&bid_, &ask_, &closing_}) {
        if (order->id == ack.id) {
            *order = Working{};
        }
    }
}

MarketMaker::Targets QuoteBest::targets(const BookView& book, Timestamp /*now*/,
                                        std::int64_t /*position*/) const {
    return {.bid = book.best_bid(), .ask = book.best_ask()};
}

ModelQuotes model_quotes(double mid, double lots, double gamma, double variance,
                         double seconds_left, double usual_half_spread) {
    const double risk = gamma * variance * seconds_left;
    const double centre = mid - lots * risk;
    const double half_spread = risk / 2 + std::log1p(gamma * usual_half_spread) / gamma;
    return {.bid = centre - half_spread, .ask = centre + half_spread};
}

AvellanedaStoikov::AvellanedaStoikov(const MakerSettings& settings, double gamma,
                                     std::chrono::seconds window,
                                     std::shared_ptr<const Signal> signal)
    : MarketMaker(settings), gamma_(gamma), window_(window), signal_(std::move(signal)) {
    if (signal_ == nullptr) {
        return;
    }
    if (signal_->times.size() != signal_->moves.size()) {
        throw std::invalid_argument("a signal needs one move for each time");
    }
    if (std::ranges::adjacent_find(signal_->times, std::greater_equal{}) != signal_->times.end()) {
        throw std::invalid_argument("the times of a signal must rise");
    }
    if (signal_->delay < std::chrono::nanoseconds{0}) {
        throw std::invalid_argument("a signal can't arrive before its data");
    }
    if (!std::ranges::all_of(signal_->moves, [](double move) { return std::isfinite(move); })) {
        throw std::invalid_argument("the moves of a signal must be finite");
    }
}

Timestamp AvellanedaStoikov::arrival(std::size_t prediction) const {
    return Timestamp{signal_->times[prediction].ns +
                     static_cast<std::uint64_t>(signal_->delay.count())};
}

void AvellanedaStoikov::on_start(OrderGateway& gateway, const BookView& book) {
    MarketMaker::on_start(gateway, book);
    if (signal_ != nullptr && !signal_->times.empty()) {
        gateway.set_timer(arrival(0));
    }
}

void AvellanedaStoikov::on_timer(Timestamp now) {
    // Each prediction has its own timer. If the timer of the base class is due at the same
    // moment, there are two calls, and it doesn't matter which one gets which.
    const bool predicted = signal_ != nullptr && next_prediction_ < signal_->times.size() &&
                           now >= arrival(next_prediction_);
    if (!predicted) {
        MarketMaker::on_timer(now);
        return;
    }
    expected_move_ = signal_->moves[next_prediction_++];
    if (next_prediction_ < signal_->times.size()) {
        gateway().set_timer(arrival(next_prediction_));
    }
    requote(now);
}

void AvellanedaStoikov::forget() {
    next_prediction_ = 0;
    expected_move_ = 0;
    last_twice_mid_.reset();
    seconds_.clear();
    sum_ = Second{};
}

void AvellanedaStoikov::observe(const BookView& book) {
    const auto bid = book.best_bid();
    const auto ask = book.best_ask();
    if (!bid || !ask) {
        return;
    }
    const Price twice_mid = *bid + *ask;
    if (last_twice_mid_) {
        const std::int64_t change = twice_mid.raw - last_twice_mid_->raw;
        seconds_.push_back({.squared_change = change * change, .spread = ask->raw - bid->raw});
        sum_.squared_change += seconds_.back().squared_change;
        sum_.spread += seconds_.back().spread;
        if (seconds_.size() > static_cast<std::size_t>(window_.count())) {
            sum_.squared_change -= seconds_.front().squared_change;
            sum_.spread -= seconds_.front().spread;
            seconds_.pop_front();
        }
    }
    last_twice_mid_ = twice_mid;
}

MarketMaker::Targets AvellanedaStoikov::targets(const BookView& book, Timestamp now,
                                                std::int64_t position) const {
    const auto best_bid = book.best_bid();
    const auto best_ask = book.best_ask();
    if (!best_bid || !best_ask || seconds_.empty()) {
        return {};
    }
    // Twice a cent, in price units: the sums hold doubled mids and whole spreads.
    constexpr double kTwoCents = 2 * kTick;
    const auto count = static_cast<double>(seconds_.size());
    const ModelQuotes model =
        model_quotes(static_cast<double>((*best_bid + *best_ask).raw) / kTwoCents + expected_move_,
                     static_cast<double>(position) / settings().qty, gamma_,
                     static_cast<double>(sum_.squared_change) / (count * kTwoCents * kTwoCents),
                     static_cast<double>(settings().end.ns - now.ns) / static_cast<double>(kSecond),
                     static_cast<double>(sum_.spread) / (count * kTwoCents));
    // To the nearest cent; a half goes away from the mid. Never at or through the other
    // side, where we would trade at once and pay the spread.
    const std::int64_t bid = std::min(static_cast<std::int64_t>(std::ceil(model.bid - 0.5)) * kTick,
                                      best_ask->raw - kTick);
    const std::int64_t ask = std::max(
        static_cast<std::int64_t>(std::floor(model.ask + 0.5)) * kTick, best_bid->raw + kTick);
    return {.bid = Price{bid}, .ask = Price{ask}};
}

}  // namespace lobsim::backtest
