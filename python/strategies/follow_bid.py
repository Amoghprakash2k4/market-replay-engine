"""Keep one bid at the best bid, and sell at once whatever it buys.

A test tool, not meant to make money. CppFollowBid is the same strategy in C++.
"""

from lobsim import AckType, Side, Strategy


class FollowBid(Strategy):
    def __init__(self, start, end, qty):
        super().__init__()
        self.start, self.end, self.qty = start, end, qty
        self.bid, self.price, self.left, self.cancelling = None, None, 0, False

    def on_start(self, gateway, book):
        self.gateway = gateway

    def on_book_update(self, book, now):
        if now < self.start or self.cancelling:
            return
        best = book.best_bid
        if self.bid:
            if best != self.price or now >= self.end:
                self.gateway.cancel(self.bid)
                self.cancelling = True
        elif best and now < self.end:
            self.bid = self.gateway.send_limit(Side.BUY, best, self.qty)
            self.price, self.left = best, self.qty

    def on_fill(self, fill):
        if fill.side == Side.BUY:
            self.gateway.send_market(Side.SELL, fill.qty)
            self.left -= fill.qty
            if self.left == 0:
                self.bid, self.cancelling = None, False

    def on_order_ack(self, ack):
        if ack.order == self.bid and ack.type != AckType.ACCEPTED:
            self.bid, self.cancelling = None, False
