"""Run trading strategies written in Python on the C++ backtesting engine.

    day = lobsim.Day("data/12302019.NASDAQ_ITCH50", "AAPL")
    result = lobsim.run(day, MyStrategy(), lobsim.Config(order_latency_ns=50_000))

Prices and money are whole numbers of 1/10000 dollar ($190.25 is 1902500), and times
are nanoseconds since midnight. Use `price()` and `at()` to write them.
"""

from dataclasses import dataclass
from decimal import Decimal

import numpy as np
import pandas as pd

from . import _core
from ._core import (
    Ack,
    AckType,
    BookView,
    CancelRule,
    Config,
    CppAvellanedaStoikov,
    CppFollowBid,
    CppJoinBestBid,
    CppQuoteBest,
    Day,
    Fill,
    FillModel,
    FillReason,
    Liquidity,
    MarketTrade,
    OpenOrder,
    OrderGateway,
    OrderStatus,
    Side,
    Strategy,
)

__all__ = [
    "PRICE_SCALE", "SECOND", "MILLISECOND", "MICROSECOND", "Ack", "AckType", "BookView",
    "CancelRule", "Config", "CppAvellanedaStoikov", "CppFollowBid", "CppJoinBestBid",
    "CppQuoteBest", "Day", "Fill", "FillModel",
    "FillReason", "Liquidity", "MarketTrade", "OpenOrder", "OrderGateway", "OrderStatus",
    "Result", "Side", "Strategy", "at", "features", "mid_prices", "price", "run",
]  # fmt: skip

PRICE_SCALE = 10_000
SECOND = 1_000_000_000
MILLISECOND = 1_000_000
MICROSECOND = 1_000


def at(clock: str) -> int:
    """The time in nanoseconds: at("9:30") or at("9:30:15")."""
    parts = [int(part) for part in clock.split(":")]
    if len(parts) not in (2, 3):
        raise ValueError(f"not a time: {clock!r}")
    hours, minutes, seconds = (*parts, 0)[:3]
    if not (0 <= hours < 24 and 0 <= minutes < 60 and 0 <= seconds < 60):
        raise ValueError(f"not a time: {clock!r}")
    return (hours * 3600 + minutes * 60 + seconds) * SECOND


def price(dollars: str) -> int:
    """The price in engine units: price("190.25") is 1902500. Text, so it is exact."""
    units = Decimal(dollars) * PRICE_SCALE
    if units != int(units):
        raise ValueError(f"finer than 1/{PRICE_SCALE} dollar: {dollars!r}")
    return int(units)


@dataclass(frozen=True)
class Result:
    """What happened in a run, exactly, with nothing hidden by latency."""

    orders: pd.DataFrame
    fills: pd.DataFrame
    acks: pd.DataFrame
    pnl: pd.DataFrame  # Position and profit after fees, at each interval while open.
    position: int  # At the end.
    cash: int  # Before fees.
    fees: int  # Paid. Negative if rebates exceed fees.
    twice_mid: int  # The last mid price, times two.
    profit: int  # After fees, valuing the position at the last mid price.


def run(day: Day, strategy: Strategy, config: Config | None = None) -> Result:
    """Replays the day with `strategy` trading in it. An exception in it ends the run."""
    raw = _core.run(day, strategy, config or Config())
    orders = raw.pop("orders")
    is_limit = orders.pop("is_limit")
    # Market orders have no limit: <NA>, rather than a made-up price.
    orders["limit"] = pd.arrays.IntegerArray(orders["limit"], ~is_limit)
    return Result(
        orders=_table(orders, side=Side, status=OrderStatus),
        fills=_table(raw.pop("fills"), side=Side, liquidity=Liquidity, reason=FillReason),
        acks=_table(raw.pop("acks"), type=AckType),
        pnl=_table(raw.pop("pnl")),
        **raw,
    )


def mid_prices(day: Day) -> pd.DataFrame:
    """Every change of the mid price while the market was open, times two to stay exact.

    For judging a run afterwards. A strategy that used this would be looking ahead.
    """
    time_ns, twice_mid = day._mids()
    return pd.DataFrame({"time_ns": time_ns, "twice_mid": twice_mid})


def features(day: Day, start: int, end: int, interval: int = 100 * MILLISECOND) -> pd.DataFrame:
    """What the market looked like at each moment, from events before it: see features.hpp.

    Rows where `valid` is False have no features. There is nothing about the future here.
    """
    return pd.DataFrame(day._features(start, end, interval))


def _table(columns: dict[str, np.ndarray], **enums) -> pd.DataFrame:
    for name, enum in enums.items():
        names = [member.name.lower() for member in enum]
        columns[name] = pd.Categorical.from_codes(columns[name], names)
    return pd.DataFrame(columns)
