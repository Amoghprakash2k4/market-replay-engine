"""Two market makers: a bid and an offer at all times, within a position limit.

`QuoteBest` is the baseline. `AvellanedaStoikov` leans away from what it holds. Both also
exist in C++, as CppQuoteBest and CppAvellanedaStoikov, with identical results.
"""

import math
from collections import deque
from dataclasses import dataclass

from lobsim import PRICE_SCALE, SECOND, AckType, Side, Strategy

TICK = PRICE_SCALE // 100  # One cent.


@dataclass
class Working:
    id: int
    price: int | None
    left: int
    cancelling: bool = False


class MarketMaker(Strategy):
    """Sends, moves and cancels the quotes. Derived classes say where they should be."""

    warm_up = 0  # Seconds before the start from which `observe` is called.

    def __init__(self, start, end, qty=100, max_position=500, requote_ticks=1):
        super().__init__()
        self.start, self.end, self.qty = start, end, qty
        self.max_position, self.requote_ticks = max_position, requote_ticks

    def targets(self, book, now):
        """The wanted (bid, ask). None for a side means no quote there."""
        raise NotImplementedError

    def observe(self, book):
        """Called once a second."""

    def on_start(self, gateway, book):
        self.gateway, self.book = gateway, book
        self.position = 0
        self.working = {}  # By "bid", "ask" and "closing".
        gateway.set_timer(self.start - self.warm_up * SECOND)

    def on_timer(self, now):
        if now < self.end:
            self.observe(self.book)
        self.on_book_update(self.book, now)
        quoting = "bid" in self.working or "ask" in self.working
        if now < self.end or self.position or quoting:
            self.gateway.set_timer(now + SECOND)

    def on_book_update(self, book, now):
        if now < self.start:
            return
        if now >= self.end:
            self.close_position()
            return
        bid, ask = self.targets(book, now)
        self.quote("bid", Side.BUY, bid, self.position)
        self.quote("ask", Side.SELL, ask, -self.position)

    def quote(self, name, side, target, held):
        order = self.working.get(name)
        if held + (order.left if order else self.qty) > self.max_position:
            target = None  # If all of it traded, we would hold too much.
        if order is None:
            if target is not None:
                sent = self.gateway.send_limit(side, target, self.qty)
                self.working[name] = Working(sent, target, self.qty)
        elif target is None or abs(target - order.price) >= self.requote_ticks * TICK:
            self.cancel(order)

    def close_position(self):
        for name in ("bid", "ask"):
            if name in self.working:
                self.cancel(self.working[name])
        if not self.working and self.position:
            side = Side.SELL if self.position > 0 else Side.BUY
            qty = abs(self.position)
            self.working["closing"] = Working(self.gateway.send_market(side, qty), None, qty)

    def cancel(self, order):
        if not order.cancelling:
            self.gateway.cancel(order.id)
            order.cancelling = True

    def on_fill(self, fill):
        self.position += fill.qty if fill.side == Side.BUY else -fill.qty
        for name, order in list(self.working.items()):
            if order.id == fill.order:
                order.left -= fill.qty
                if order.left == 0:
                    del self.working[name]

    def on_order_ack(self, ack):
        if ack.type != AckType.ACCEPTED:
            self.working = {n: order for n, order in self.working.items() if order.id != ack.order}


class QuoteBest(MarketMaker):
    def targets(self, book, now):
        return book.best_bid, book.best_ask


def model_quotes(mid, lots, gamma, variance, seconds_left, usual_half_spread):
    """The model's bid and ask in cents, before rounding.

    lots: position in units of our order size. gamma: dislike of risk, per cent and lot.
    variance: of the mid, in cents squared per second. usual_half_spread: the paper's 1 / k.
    """
    risk = gamma * variance * seconds_left
    centre = mid - lots * risk
    half_spread = risk / 2 + math.log1p(gamma * usual_half_spread) / gamma
    return centre - half_spread, centre + half_spread


class AvellanedaStoikov(MarketMaker):
    """signal: (times, moves), the change of the mid in cents predicted at each time, from
    events before it. The strategy is given each one signal_delay_ns later. That must be at
    least the data latency: earlier would be cheating."""

    def __init__(self, start, end, gamma, window=300, signal=None, signal_delay_ns=0, **settings):
        super().__init__(start, end, **settings)
        self.gamma, self.warm_up = gamma, window
        times, moves = signal if signal is not None else ((), ())
        self.predictions = [
            (int(t) + signal_delay_ns, float(m)) for t, m in zip(times, moves, strict=True)
        ]

    def on_start(self, gateway, book):
        self.last = None
        self.seconds = deque()  # (squared change of twice the mid, spread) of each second
        self.squares = self.spreads = 0  # Their sums. Whole numbers, so they never drift.
        self.expected_move = 0.0
        self.next_prediction = 0
        super().on_start(gateway, book)
        self.wait_for_prediction()

    def wait_for_prediction(self):
        if self.next_prediction < len(self.predictions):
            self.gateway.set_timer(self.predictions[self.next_prediction][0])

    def on_timer(self, now):
        i = self.next_prediction
        if i < len(self.predictions) and now >= self.predictions[i][0]:
            self.expected_move = self.predictions[i][1]
            self.next_prediction += 1
            self.wait_for_prediction()
            self.on_book_update(self.book, now)
        else:
            super().on_timer(now)

    def observe(self, book):
        bid, ask = book.best_bid, book.best_ask
        if bid is None or ask is None:
            return
        if self.last is not None:
            self.seconds.append(((bid + ask - self.last) ** 2, ask - bid))
            self.squares += self.seconds[-1][0]
            self.spreads += self.seconds[-1][1]
            if len(self.seconds) > self.warm_up:
                square, spread = self.seconds.popleft()
                self.squares -= square
                self.spreads -= spread
        self.last = bid + ask

    def targets(self, book, now):
        best_bid, best_ask = book.best_bid, book.best_ask
        if best_bid is None or best_ask is None or not self.seconds:
            return None, None
        two_cents, count = 2 * TICK, len(self.seconds)
        bid, ask = model_quotes(
            mid=(best_bid + best_ask) / two_cents + self.expected_move,
            lots=self.position / self.qty,
            gamma=self.gamma,
            variance=self.squares / (count * two_cents * two_cents),
            seconds_left=(self.end - now) / SECOND,
            usual_half_spread=self.spreads / (count * two_cents),
        )
        # To the nearest cent; a half goes away from the mid. Never at or through the other
        # side, where we would trade at once and pay the spread.
        return (
            min(math.ceil(bid - 0.5) * TICK, best_ask - TICK),
            max(math.floor(ask + 0.5) * TICK, best_bid + TICK),
        )
