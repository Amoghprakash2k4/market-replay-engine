#include "backtest/strategies.hpp"

namespace lobsim::backtest {

namespace {

Timestamp later(Timestamp time, std::chrono::nanoseconds delay) {
    return Timestamp{time.ns + static_cast<std::uint64_t>(delay.count())};
}

}  // namespace

void JoinBestBid::on_start(OrderGateway& gateway, const BookView& book) {
    gateway_ = &gateway;
    book_ = &book;
    next_round_ = schedule_.start;
    bid_ = 0;
    bought_ = 0;
    gateway.set_timer(next_round_);
}

void JoinBestBid::on_timer(Timestamp now) {
    if (bid_ != 0) {
        // The round is over. Even if we believe the bid is filled, asking is
        // harmless, and the answer tells us that no more fills are on their way.
        gateway_->cancel(bid_);
        bid_ = 0;
        gateway_->set_timer(next_round_);
        return;
    }
    if (now >= schedule_.end) {
        return;
    }
    next_round_ = later(next_round_, schedule_.every);
    if (const auto price = book_->best_bid()) {
        bid_ = gateway_->send_limit(Side::Buy, *price, qty_);
        gateway_->set_timer(later(now, hold_));
    } else {
        gateway_->set_timer(next_round_);
    }
}

void JoinBestBid::on_fill(const Fill& fill) {
    if (fill.side == Side::Buy) {
        bought_ += fill.qty;
    }
}

void JoinBestBid::on_order_ack(const Ack& ack) {
    const bool bid_is_done = ack.type == AckType::CancelRejected || ack.type == AckType::Cancelled;
    if (bid_is_done && bought_ > 0) {
        gateway_->send_market(Side::Sell, bought_);
        bought_ = 0;
    }
}

void CrossSpread::on_start(OrderGateway& gateway, const BookView& /*book*/) {
    gateway_ = &gateway;
    held_ = 0;
    gateway.set_timer(schedule_.start);
}

void CrossSpread::on_timer(Timestamp now) {
    if (held_ > 0) {
        gateway_->send_market(Side::Sell, held_);
    } else if (now < schedule_.end) {
        gateway_->send_market(Side::Buy, qty_);
    } else {
        return;
    }
    gateway_->set_timer(later(now, schedule_.every));
}

void CrossSpread::on_fill(const Fill& fill) {
    held_ = fill.side == Side::Buy ? held_ + fill.qty : held_ - fill.qty;
}

void FollowBid::on_start(OrderGateway& gateway, const BookView& /*book*/) {
    gateway_ = &gateway;
    forget_bid();
}

void FollowBid::on_book_update(const BookView& book, Timestamp now) {
    if (now < start_ || cancelling_) {
        return;
    }
    const std::optional<Price> best = book.best_bid();
    if (bid_ != 0) {
        if (best != bid_price_ || now >= end_) {
            gateway_->cancel(bid_);
            cancelling_ = true;
        }
    } else if (best && now < end_) {
        bid_ = gateway_->send_limit(Side::Buy, *best, qty_);
        bid_price_ = best;
        left_ = qty_;
    }
}

void FollowBid::on_fill(const Fill& fill) {
    if (fill.side == Side::Buy) {
        gateway_->send_market(Side::Sell, fill.qty);
        left_ -= fill.qty;
        if (left_ == 0) {
            forget_bid();
        }
    }
}

void FollowBid::on_order_ack(const Ack& ack) {
    // An answer about an older bid, or about a sale, changes nothing.
    if (ack.id == bid_ && ack.type != AckType::Accepted) {
        forget_bid();
    }
}

void FollowBid::forget_bid() {
    bid_ = 0;
    cancelling_ = false;
}

}  // namespace lobsim::backtest
