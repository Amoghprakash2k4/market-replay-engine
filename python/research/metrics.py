"""How good was a run? Every number is worked out here, from the tables `run` returns.

Amounts are in dollars unless the name says cents.
"""

import math
from collections.abc import Sequence

import numpy as np
import pandas as pd

from lobsim import MILLISECOND, PRICE_SCALE, SECOND, Result

MINUTE = 60 * SECOND
MINUTES_PER_YEAR = 390 * 252  # Trading minutes a day x trading days.
HORIZONS_NS = (100 * MILLISECOND, SECOND, 10 * SECOND)


def minute_changes(pnl: pd.DataFrame) -> np.ndarray:
    """Profit made in each whole minute since the open, in dollars."""
    if pnl.empty:
        return np.array([])
    time = pnl["time_ns"].to_numpy()
    grid = np.arange(time[0], time[-1] + 1, MINUTE)
    latest = np.searchsorted(time, grid, side="right") - 1
    return np.diff(pnl["profit"].to_numpy()[latest]) / PRICE_SCALE


def sharpe(changes: np.ndarray) -> float:
    """mean / standard deviation x sqrt(minutes per year), for 1-minute changes in profit.

    The standard deviation divides by n - 1. NaN if it is zero or there are under 2 minutes.
    """
    if len(changes) < 2 or np.ptp(changes) == 0:
        return math.nan
    return float(changes.mean() / changes.std(ddof=1) * math.sqrt(MINUTES_PER_YEAR))


def sharpe_error(changes: np.ndarray) -> float:
    """Roughly how far the Sharpe ratio could be off by luck alone (one standard error).

    The mean is uncertain by std / sqrt(n), so the ratio is by 1 / sqrt(n), which is then
    annualised as well. It depends only on n: for one day it is about sqrt(252) = 16. This
    assumes that minutes are independent and the per-minute ratio is small.
    """
    return math.sqrt(MINUTES_PER_YEAR / len(changes)) if len(changes) else math.nan


def max_drawdown(pnl: pd.DataFrame) -> float:
    """The largest fall from a peak to a later low. Starts from zero profit."""
    profit = np.concatenate([[0], pnl["profit"].to_numpy()])
    return float((np.maximum.accumulate(profit) - profit).max()) / PRICE_SCALE


def fill_rate(orders: pd.DataFrame) -> float:
    """Shares filled / shares sent, over the limit orders that the exchange accepted."""
    sent = orders[orders["limit"].notna() & (orders["status"] != "rejected")]
    return _ratio(sent["filled"].sum(), sent["qty"].sum())


def maker_share(fills: pd.DataFrame) -> float:
    """The part of our volume that was waiting in the book when it traded."""
    return _ratio(fills.loc[fills["liquidity"] == "maker", "qty"].sum(), fills["qty"].sum())


def inventory(fills: pd.DataFrame, start_ns: int, end_ns: int) -> dict[str, float]:
    """Shares held between the two times. `after_fills` counts every fill once; the others
    weight each holding by how long it lasted."""
    signed = np.where(fills["side"] == "buy", fills["qty"], -fills["qty"])
    held = np.concatenate([[0], np.cumsum(signed)])
    times = np.concatenate([[start_ns], fills["time_ns"], [end_ns]])
    lasted = np.diff(times)
    total = end_ns - start_ns
    return {
        "after_fills": float(held[1:].mean()) if len(fills) else 0.0,
        "time_weighted": _ratio((held * lasted).sum(), total),
        "time_weighted_absolute": _ratio((np.abs(held) * lasted).sum(), total),
        "largest": float(np.abs(held).max()),
    }


def inventory_by_minute(fills: pd.DataFrame, start_ns: int, end_ns: int) -> pd.Series:
    """Average shares held in each minute, exact however briefly. Indexed by its start."""
    signed = np.where(fills["side"] == "buy", fills["qty"], -fills["qty"])
    held = np.concatenate([[0], np.cumsum(signed)])
    since = np.concatenate([[start_ns], fills["time_ns"]])
    # Shares x time up to each fill. In between it grows by the holding.
    area = np.concatenate([[0], np.cumsum(held[:-1] * np.diff(since))])
    starts = np.arange(start_ns, end_ns, MINUTE)
    edges = np.append(starts, end_ns)
    latest = np.searchsorted(since, edges, side="right") - 1
    total = area[latest] + held[latest] * (edges - since[latest])
    return pd.Series(np.diff(total) / np.diff(edges), index=starts)


def mark_outs(
    fills: pd.DataFrame,
    mids: pd.DataFrame,
    end_ns: int,
    horizons_ns: Sequence[int] = HORIZONS_NS,
) -> pd.DataFrame:
    """Cents per share the mid price moved in our favour between a fill's price and later.

    One row per horizon; averages weighted by shares, over all, maker and taker fills. Fees
    are not included. A fill counts only if its later moment is not after `end_ns`, the close.
    This looks into the future, so it is for reports and never for a strategy.
    """
    time = fills["time_ns"].to_numpy()
    qty = fills["qty"].to_numpy()
    sign = np.where(fills["side"] == "buy", 1, -1)
    maker = (fills["liquidity"] == "maker").to_numpy()
    mid_time = mids["time_ns"].to_numpy()
    rows = []
    for horizon in horizons_ns:
        latest = np.searchsorted(mid_time, time + horizon, side="right") - 1
        usable = (latest >= 0) & (time + horizon <= end_ns)
        move = np.zeros(len(fills))
        mid = mids["twice_mid"].to_numpy()[latest[usable]] / 2
        move[usable] = sign[usable] * (mid - fills["price"].to_numpy()[usable])
        row = {"horizon_s": horizon / SECOND}
        for name, chosen in (
            ("all", usable),
            ("maker", usable & maker),
            ("taker", usable & ~maker),
        ):
            cents = (move * qty)[chosen].sum() * 100 / PRICE_SCALE
            row[name] = _ratio(cents, qty[chosen].sum())
        rows.append(row)
    return pd.DataFrame(rows).set_index("horizon_s")


def summary(result: Result) -> dict[str, float]:
    """Everything but the mark-outs, which also need the mid prices."""
    start_ns, end_ns = session(result)
    changes = minute_changes(result.pnl)
    held = inventory(result.fills, start_ns, end_ns)
    return {
        "gross_profit": (result.profit + result.fees) / PRICE_SCALE,
        "fees": result.fees / PRICE_SCALE,
        "net_profit": result.profit / PRICE_SCALE,
        "sharpe": sharpe(changes),
        "sharpe_error": sharpe_error(changes),
        "max_drawdown": max_drawdown(result.pnl),
        "trades": len(result.fills),
        "shares_traded": int(result.fills["qty"].sum()),
        "fill_rate": fill_rate(result.orders),
        "maker_share": maker_share(result.fills),
        "inventory_after_fills": held["after_fills"],
        "inventory_time_weighted": held["time_weighted"],
        "inventory_time_weighted_absolute": held["time_weighted_absolute"],
        "inventory_largest": held["largest"],
        "position_at_end": result.position,
    }


def session(result: Result) -> tuple[int, int]:
    """The first and last moment the market was open."""
    if result.pnl.empty:
        raise ValueError("the market never opened, so there is nothing to report")
    return int(result.pnl["time_ns"].iloc[0]), int(result.pnl["time_ns"].iloc[-1])


def _ratio(part: float, whole: float) -> float:
    return float(part / whole) if whole else math.nan
