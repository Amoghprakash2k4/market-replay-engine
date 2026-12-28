"""Metrics on tiny examples worked by hand."""

import math

import numpy as np
import pandas as pd
import pytest

from lobsim import PRICE_SCALE, SECOND, Result
from research import metrics
from research.report import save_report

MINUTE = 60 * SECOND


def pnl(points):
    """(seconds, dollars) pairs."""
    seconds, dollars = zip(*points, strict=True)
    return pd.DataFrame(
        {
            "time_ns": [s * SECOND for s in seconds],
            "position": 0,
            "profit": [round(d * PRICE_SCALE) for d in dollars],
        }
    )


def fills(*rows):
    """(seconds, side, dollars, qty, liquidity) rows."""
    frame = pd.DataFrame(rows, columns=["s", "side", "dollars", "qty", "liquidity"])
    frame["time_ns"] = (frame.pop("s") * SECOND).astype("int64")
    frame["price"] = (frame.pop("dollars") * PRICE_SCALE).round().astype("int64")
    return frame


def mids(*rows):
    """(seconds, dollars) rows."""
    return pd.DataFrame(
        {
            "time_ns": [round(s * SECOND) for s, _ in rows],
            "twice_mid": [round(2 * d * PRICE_SCALE) for _, d in rows],
        }
    )


def test_minute_changes_use_the_last_value_at_each_minute():
    # Minutes end at 60, 120 and 180 s. Nothing is recorded in the third one.
    points = [(0, 0), (30, 5), (60, 1), (61, 9), (120, 4), (185, 7)]
    assert metrics.minute_changes(pnl(points)).tolist() == [1, 3, 0]


def test_sharpe():
    # Mean 3, distances 2, 0, 2, so the deviation is sqrt(8 / 2) = 2.
    assert metrics.sharpe(np.array([1.0, 3.0, 5.0])) == pytest.approx(1.5 * math.sqrt(98_280))
    assert math.isnan(metrics.sharpe(np.array([2.0, 2.0])))
    assert math.isnan(metrics.sharpe(np.array([2.0])))
    assert metrics.sharpe_error(np.zeros(390)) == pytest.approx(math.sqrt(252))


def test_drawdown():
    assert metrics.max_drawdown(pnl(enumerate([0, 50, 30, 80, 20, 60]))) == 60
    assert metrics.max_drawdown(pnl(enumerate([0, 10, 20]))) == 0
    assert metrics.max_drawdown(pnl(enumerate([-5, -3]))) == 5  # From zero.


def test_fill_rate_counts_accepted_limit_orders():
    orders = pd.DataFrame(
        {
            "limit": pd.array([100, 100, 100, None], dtype="Int64"),
            "status": ["filled", "cancelled", "rejected", "filled"],
            "qty": [100, 300, 500, 700],
            "filled": [100, 20, 0, 700],
        }
    )
    assert metrics.fill_rate(orders) == 0.3
    assert math.isnan(metrics.fill_rate(orders[:0]))


def test_maker_share():
    traded = fills((1, "buy", 10, 300, "maker"), (2, "sell", 10, 100, "taker"))
    assert metrics.maker_share(traded) == 0.75


def test_inventory():
    # 100 shares for 1 minute, none for 7, 50 short for the last 2.
    traded = fills(
        (0, "buy", 10, 100, "maker"), (60, "sell", 10, 100, "maker"), (480, "sell", 10, 50, "maker")
    )
    held = metrics.inventory(traded, 0, 10 * MINUTE)
    assert held["after_fills"] == pytest.approx((100 + 0 - 50) / 3)
    assert held["time_weighted"] == 0  # (100 x 1 - 50 x 2) / 10
    assert held["time_weighted_absolute"] == 20
    assert held["largest"] == 100


def test_inventory_by_minute():
    # 100 shares from 0:30 to 2:15, then 60 short until the end at 2:30.
    traded = fills((30, "buy", 10, 100, "maker"), (135, "sell", 10, 160, "maker"))
    held = metrics.inventory_by_minute(traded, 0, 150 * SECOND)
    assert held.index.tolist() == [0, MINUTE, 2 * MINUTE]
    assert held.tolist() == pytest.approx([50, 100, (100 * 15 - 60 * 15) / 30])


def test_mark_outs():
    traded = fills(
        (10, "buy", 190.00, 100, "maker"),  # Mid 189.97 a second later: -3 cents.
        (20, "sell", 190.05, 300, "taker"),  # Mid 190.02 a second later: +3 cents.
        (99.5, "buy", 1, 1_000, "maker"),  # Its second ends after the close.
    )
    prices = mids((5, 190.01), (11, 189.97), (11.001, 150), (20.5, 190.02), (99, 300))
    row = metrics.mark_outs(traded, prices, 100 * SECOND, [SECOND]).loc[1.0]
    assert row["maker"] == pytest.approx(-3)
    assert row["taker"] == pytest.approx(3)
    assert row["all"] == pytest.approx((-3 * 100 + 3 * 300) / 400)


def test_mark_out_at_once_and_with_half_cent_mids():
    traded = fills((10, "sell", 10.01, 100, "maker"))
    moves = metrics.mark_outs(traded, mids((10, 10.005)), 100 * SECOND, [0])
    assert moves["maker"].tolist() == pytest.approx([0.5])
    assert math.isnan(moves["taker"].iloc[0])


def result(traded, points, **totals):
    orders = pd.DataFrame(
        {
            "limit": pd.array([100] * len(traded), dtype="Int64"),
            "status": "filled",
            "qty": traded["qty"],
            "filled": traded["qty"],
        }
    )
    values = dict(position=0, cash=0, fees=0, twice_mid=0, profit=0) | totals
    return Result(orders=orders, fills=traded, acks=pd.DataFrame(), pnl=pnl(points), **values)


def test_summary_and_report(tmp_path):
    traded = fills((60, "buy", 10.00, 100, "maker"), (120, "sell", 10.05, 100, "taker"))
    run = result(traded, [(0, 0), (60, 1), (120, 4), (600, 4)], fees=1_000, profit=49_000)
    s = metrics.summary(run)
    assert (s["gross_profit"], s["fees"], s["net_profit"]) == (5.0, 0.1, 4.9)
    assert (s["trades"], s["shares_traded"], s["inventory_time_weighted"]) == (2, 200, 10)
    prices = mids((0, 10.02), (120, 10.03))
    save_report(run, prices, tmp_path / "new" / "folder", "A test")
    text = (tmp_path / "new" / "folder" / "report.md").read_text(encoding="utf-8")
    assert "| **Profit after fees** | **$4.90** |" in text
    assert "| 1 s | +2.00 | +2.00 | +2.00 |" in text
    png = (tmp_path / "new" / "folder" / "dashboard.png").read_bytes()
    assert png.startswith(b"\x89PNG")


def test_report_without_a_single_fill(tmp_path):
    empty = fills((1, "buy", 1, 1, "maker"))[:0]
    save_report(result(empty, [(0, 0), (600, 0)]), mids((0, 10)), tmp_path, "Nothing")
    assert "| Trades | 0 (0 shares) |" in (tmp_path / "report.md").read_text(encoding="utf-8")
