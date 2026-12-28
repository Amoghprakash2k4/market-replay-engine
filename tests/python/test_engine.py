"""Tests of the crossing between Python and C++. The engine itself is tested in C++."""

import gc
import threading
import weakref

import numpy as np
import pytest

import lobsim
from itch_file import CLOSE, OPEN, ItchFile, random_day
from lobsim import SECOND, Config, Side, Strategy
from strategies.follow_bid import FollowBid
from strategies.join_best_bid import JoinBestBid
from strategies.market_maker import AvellanedaStoikov, QuoteBest


@pytest.fixture(scope="session")
def day(tmp_path_factory):
    return lobsim.Day(random_day(tmp_path_factory.mktemp("itch") / "day"), "TEST")


@pytest.fixture
def small_day(tmp_path):
    """Bid 300 at $9.99, offer 200 at $10.01. At +10 s, 100 of the bid trade."""
    file = ItchFile().system(OPEN, "Q")
    file.add(OPEN + SECOND, 1, "B", 99_900, 300).add(OPEN + 2 * SECOND, 2, "S", 100_100, 200)
    file.execute(OPEN + 10 * SECOND, 1, 100).system(CLOSE, "M")
    return lobsim.Day(file.write(tmp_path / "small"), "TEST")


LATE = dict(data_latency_ns=7_000_000, order_latency_ns=30_000_000, response_latency_ns=500_000)


@pytest.mark.parametrize("fill_model", list(lobsim.FillModel))
@pytest.mark.parametrize("interval", [0, SECOND])
@pytest.mark.parametrize("latency", [{}, LATE])
@pytest.mark.parametrize(
    "in_python, in_cpp, arguments",
    [
        (JoinBestBid, lobsim.CppJoinBestBid, (OPEN, CLOSE, 60 * SECOND, 55 * SECOND, 100)),
        (FollowBid, lobsim.CppFollowBid, (OPEN, CLOSE - 60 * SECOND, 100)),
        (QuoteBest, lobsim.CppQuoteBest, (OPEN, CLOSE - 60 * SECOND)),
        (
            AvellanedaStoikov,
            lobsim.CppAvellanedaStoikov,
            (OPEN + 300 * SECOND, CLOSE - 60 * SECOND, 1e-4),
        ),
    ],
)
def test_python_and_cpp_strategies_agree(
    day, in_python, in_cpp, arguments, latency, interval, fill_model
):
    config = Config(fill_model=fill_model, book_update_interval_ns=interval, **latency)
    a = lobsim.run(day, in_python(*arguments), config)
    b = lobsim.run(day, in_cpp(*arguments), config)
    assert len(a.fills) > 50
    for table in ("orders", "fills", "acks", "pnl"):
        assert getattr(a, table).equals(getattr(b, table)), table
    assert (a.position, a.cash, a.fees, a.profit) == (b.position, b.cash, b.fees, b.profit)


def test_every_callback_and_table(small_day):
    calls = []

    class Everything(Strategy):
        def on_start(self, gateway, book):
            self.gateway = gateway
            assert book.best_bid is None
            gateway.set_timer(OPEN + 5 * SECOND)

        def on_book_update(self, book, now):
            calls.append(("book", now - OPEN, book.best_bid, book.best_ask))

        def on_trade(self, trade):
            calls.append(("trade", trade.resting_side, trade.price, trade.qty, trade.hidden))

        def on_timer(self, now):
            assert now == self.gateway.now
            self.gateway.send_market(Side.BUY, 50)
            self.gateway.send_limit(Side.BUY, 99_900, 70)

        def on_order_ack(self, ack):
            calls.append(("ack", ack.order, ack.type))

        def on_fill(self, fill):
            calls.append(("fill", fill.order, fill.side, fill.price, fill.qty, fill.liquidity))
            order = self.gateway.open_orders[2]
            calls.append(("open", order.limit, order.qty, order.filled, order.shares_ahead))

    result = lobsim.run(small_day, Everything(), Config(maker_rebate=20, taker_fee=30))
    accepted = lobsim.AckType.ACCEPTED
    assert calls == [
        ("book", SECOND, 99_900, None),
        ("book", 2 * SECOND, 99_900, 100_100),
        ("ack", 1, accepted),
        ("fill", 1, Side.BUY, 100_100, 50, lobsim.Liquidity.TAKER),
        ("open", 99_900, 70, 0, 300),
        ("ack", 2, accepted),
        ("trade", Side.BUY, 99_900, 100, False),
        ("book", 10 * SECOND, 99_900, 100_100),
    ]
    assert result.orders["side"].tolist() == ["buy", "buy"]
    assert result.orders["limit"].isna().tolist() == [True, False]
    assert result.orders["limit"].iloc[1] == 99_900
    assert result.orders["status"].tolist() == ["filled", "cancelled"]
    assert result.orders["ahead_at_entry"].tolist() == [0, 300]
    assert result.orders["ahead_at_end"].tolist() == [0, 200]
    assert result.fills.to_dict("records") == [
        dict(time_ns=OPEN + 5 * SECOND, order=1, side="buy", price=100_100, qty=50,
             liquidity="taker", reason="took", ahead_at_entry=0)
    ]  # fmt: skip
    assert result.acks["type"].tolist() == ["accepted", "accepted", "cancelled"]
    assert (result.position, result.cash, result.fees) == (50, -5_005_000, 1_500)
    assert result.twice_mid == 200_000
    assert result.profit == -5_005_000 - 1_500 + 50 * 100_000
    assert result.pnl["profit"].iloc[-1] == result.profit
    assert result.pnl["time_ns"].iloc[[0, -1]].tolist() == [OPEN, CLOSE]


class Look(Strategy):
    """Calls `look(book)` after every change."""

    def __init__(self, look):
        super().__init__()
        self.look = look

    def on_book_update(self, book, now):
        self.look(book)


def test_depth_is_a_read_only_view(small_day):
    seen = []

    def look(book):
        qtys = book.bid_qtys
        assert qtys.base is book  # Not a copy.
        assert not qtys.flags.writeable
        with pytest.raises(ValueError):
            qtys[0] = 1
        with pytest.raises(ValueError):
            qtys.flags.writeable = True
        assert qtys[0] == book.qty_at(Side.BUY, book.best_bid)
        seen.append((qtys, qtys.copy(), book.bid_prices.tolist(), book.ask_prices.tolist()))

    lobsim.run(small_day, Look(look))
    gc.collect()
    views, copies, bids, asks = zip(*seen, strict=True)
    assert [c.tolist() for c in copies] == [[300], [300], [200]]
    # The views outlive the run, and all show the latest state.
    assert [v.tolist() for v in views] == [[200], [200], [200]]
    assert bids == ([99_900],) * 3
    assert asks == ([], [100_100], [100_100])


def test_depth_is_sorted_best_first(day):
    lengths = set()

    def look(book):
        bids, asks = book.bid_prices, book.ask_prices
        lengths.add(len(bids))
        assert (np.diff(bids) < 0).all() and (np.diff(asks) > 0).all()
        assert len(bids) == len(book.bid_qtys)
        assert (bids[0] if len(bids) else None) == book.best_bid
        assert (asks[0] if len(asks) else None) == book.best_ask

    lobsim.run(day, Look(look))
    assert len(lengths) > 3


def test_objects_kept_after_the_run_raise(small_day):
    class Keep(Strategy):
        def on_start(self, gateway, book):
            self.gateway, self.book = gateway, book

    strategy = Keep()
    lobsim.run(small_day, strategy)
    with pytest.raises(RuntimeError, match="over"):
        strategy.gateway.send_market(Side.BUY, 1)
    with pytest.raises(RuntimeError, match="over"):
        strategy.book.best_bid  # noqa: B018
    with pytest.raises(RuntimeError, match="over"):
        strategy.book.bid_prices  # noqa: B018


def test_an_exception_ends_the_run_and_the_strategy_can_run_again(small_day):
    failing = True

    def look(book):
        if failing:
            raise KeyError("my bug")

    strategy = Look(look)
    with pytest.raises(KeyError, match="my bug"):
        lobsim.run(small_day, strategy)
    failing = False
    lobsim.run(small_day, strategy)


@pytest.mark.parametrize("bad", [99_900.0, 9.99, "99900", None])
def test_only_whole_prices_are_accepted(small_day, bad):
    class Send(Strategy):
        def on_start(self, gateway, book):
            gateway.send_limit(Side.BUY, bad, 1)

    with pytest.raises(TypeError):
        lobsim.run(small_day, Send())


def test_a_price_from_the_depth_array_can_be_sent(small_day):
    class Send(Strategy):
        def on_start(self, gateway, book):
            self.gateway = gateway

        def on_book_update(self, book, now):
            self.gateway.send_limit(Side.BUY, book.bid_prices[0], 1)

    assert lobsim.run(small_day, Send()).orders["limit"].tolist() == [99_900] * 3


def test_a_strategy_cannot_be_in_two_runs_at_once(small_day):
    strategy = Look(lambda book: lobsim.run(small_day, strategy))
    with pytest.raises(RuntimeError, match="already in a run"):
        lobsim.run(small_day, strategy)


def test_runs_in_threads_give_the_same_results(day):
    arguments = (OPEN, CLOSE, 100)
    expected = lobsim.run(day, lobsim.CppFollowBid(*arguments)).fills
    results = {}

    def work(i, strategy):
        results[i] = lobsim.run(day, strategy).fills

    makers = [FollowBid, lobsim.CppFollowBid] * 3
    threads = [threading.Thread(target=work, args=(i, m(*arguments))) for i, m in enumerate(makers)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert len(results) == len(makers)
    assert all(fills.equals(expected) for fills in results.values())


def test_a_strategy_is_freed_after_its_run(small_day):
    class Keep(Strategy):
        def on_start(self, gateway, book):
            self.gateway, self.book = gateway, book

    strategy = Keep()
    lobsim.run(small_day, strategy)
    gone = weakref.ref(strategy)
    del strategy
    gc.collect()
    assert gone() is None


def test_sampling(day):
    times = []

    class Watch(Strategy):
        def on_book_update(self, book, now):
            times.append(now)

    lobsim.run(day, Watch())
    every = len(times)
    times.clear()
    lobsim.run(day, Watch(), Config(book_update_interval_ns=10 * SECOND))
    assert 100 < len(times) < every
    assert all(t % (10 * SECOND) == 0 for t in times)
    assert len(set(times)) == len(times)


def test_each_latency_is_its_own(small_day):
    heard = []

    class Once(Strategy):
        def on_start(self, gateway, book):
            self.gateway = gateway

        def on_book_update(self, book, now):
            if not heard:
                heard.append(now)
                self.gateway.send_limit(Side.BUY, 99_900, 1)

        def on_order_ack(self, ack):
            heard.append(self.gateway.now)

    config = Config(data_latency_ns=5, order_latency_ns=70, response_latency_ns=900)
    orders = lobsim.run(small_day, Once(), config).orders
    first = OPEN + SECOND
    assert heard[:2] == [first + 5, first + 975]
    assert orders["arrived_ns"].tolist() == [first + 75]


def test_mid_prices(small_day):
    mids = lobsim.mid_prices(small_day)
    assert mids.to_numpy().tolist() == [[OPEN + 2 * SECOND, 200_000]]


def test_bad_input(small_day, tmp_path):
    with pytest.raises(ValueError, match="negative"):
        lobsim.run(small_day, Strategy(), Config(order_latency_ns=-1))
    with pytest.raises(RuntimeError):
        lobsim.Day(tmp_path / "missing", "TEST")
    with pytest.raises(TypeError):
        Config(latency=5)


def test_helpers():
    assert lobsim.at("9:30") == OPEN
    assert lobsim.at("9:30:15") == OPEN + 15 * SECOND
    assert lobsim.price("190.25") == 1_902_500
    assert lobsim.price("0.0001") == 1
    for bad in ("9", "25:00", "9:60"):
        with pytest.raises(ValueError):
            lobsim.at(bad)
    with pytest.raises(ValueError):
        lobsim.price("1.00001")
