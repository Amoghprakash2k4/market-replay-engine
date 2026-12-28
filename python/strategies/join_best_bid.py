"""Every round: join the best bid, wait, cancel what is left, sell what was bought.

A test tool, not meant to make money. CppJoinBestBid is the same strategy in C++.
"""

from lobsim import AckType, Side, Strategy


class JoinBestBid(Strategy):
    def __init__(self, start, end, every, hold, qty):
        super().__init__()
        self.next_round, self.end, self.every, self.hold = start, end, every, hold
        self.qty, self.bid, self.bought = qty, None, 0

    def on_start(self, gateway, book):
        self.gateway, self.book = gateway, book
        gateway.set_timer(self.next_round)

    def on_timer(self, now):
        if self.bid:
            self.gateway.cancel(self.bid)
            self.bid = None
            self.gateway.set_timer(self.next_round)
        elif now < self.end:
            self.next_round += self.every
            if best := self.book.best_bid:
                self.bid = self.gateway.send_limit(Side.BUY, best, self.qty)
            self.gateway.set_timer(now + self.hold if self.bid else self.next_round)

    def on_fill(self, fill):
        if fill.side == Side.BUY:
            self.bought += fill.qty

    def on_order_ack(self, ack):
        if ack.type in (AckType.CANCELLED, AckType.CANCEL_REJECTED) and self.bought:
            self.gateway.send_market(Side.SELL, self.bought)
            self.bought = 0
