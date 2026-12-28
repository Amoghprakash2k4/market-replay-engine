"""One function that turns a run into a picture and a table."""

import math
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
from matplotlib.axes import Axes
from matplotlib.figure import Figure

from lobsim import MILLISECOND, PRICE_SCALE, SECOND, Result

from . import metrics

CURVE_NS = (0, 10 * MILLISECOND, 100 * MILLISECOND, SECOND, 10 * SECOND, 60 * SECOND)

SHARPE_NOTE = (
    "The ± is one standard error, assuming independent minutes. For a single day it is about 16"
    " whatever the strategy, so a one-day Sharpe ratio between -30 and 30 can easily be luck."
)

BLUE, ORANGE = "#257de0", "#f47230"  # Maker, taker. Safe for colour-blind readers.
TEXT, QUIET, GRID = "#191919", "#666666", "#e4e4e4"


def save_report(result: Result, mids: pd.DataFrame, directory: Path | str, title: str) -> None:
    """Writes dashboard.png and report.md, creating the directory if needed.

    `mids` is what `lobsim.mid_prices(day)` returns for the same day.
    """
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    figure = _dashboard(result, mids, title)
    figure.savefig(directory / "dashboard.png", dpi=150)
    plt.close(figure)
    (directory / "report.md").write_text(_markdown(result, mids, title), encoding="utf-8")


def _dashboard(result: Result, mids: pd.DataFrame, title: str) -> Figure:
    figure, (profit, held, moves) = plt.subplots(
        3, 1, figsize=(10, 11), layout="constrained", height_ratios=[3, 2, 3]
    )
    figure.suptitle(title, x=0.01, ha="left", color=TEXT, fontsize=14, fontweight="bold")
    hours = result.pnl["time_ns"].to_numpy() / (3600 * SECOND)

    net = result.pnl["profit"].to_numpy() / PRICE_SCALE
    _style(profit, "Profit after fees, dollars")
    profit.plot(hours, net, color=BLUE, linewidth=2)
    profit.annotate(
        f"{_dollars(net[-1])}", (hours[-1], net[-1]), xytext=(6, 0),
        textcoords="offset points", va="center", color=TEXT,
    )  # fmt: skip

    # Averages, because a position that comes and goes in seconds would fill the picture.
    average = metrics.inventory_by_minute(result.fills, *metrics.session(result))
    _style(held, "Shares held, average of each minute")
    held.step(average.index / (3600 * SECOND), average, where="post", color=BLUE, linewidth=2)
    if average.abs().max() < 1:  # Don't blow up almost nothing to full height.
        held.set_ylim(-1, 1)
    for axes in (profit, held):
        axes.set_xlim(hours[0], hours[-1] + 0.35)
        ticks = np.arange(math.ceil(hours[0]), math.floor(hours[-1]) + 1)
        axes.set_xticks(ticks, [f"{hour}:00" for hour in ticks])

    curve = metrics.mark_outs(result.fills, mids, metrics.session(result)[1], CURVE_NS)
    _style(moves, "Mark-out: cents per share the mid price moved in our favour after a fill")
    for name, color in (("maker", BLUE), ("taker", ORANGE)):
        if curve[name].notna().any():
            moves.plot(
                range(len(curve)), curve[name], color=color, linewidth=2, marker="o",
                markersize=8, markeredgecolor="white", markeredgewidth=1.5, label=name.capitalize(),
            )  # fmt: skip
    moves.set_xticks(range(len(curve)), [_duration(s) for s in curve.index])
    moves.set_xlabel("Time after the fill (steps are not to scale)", color=QUIET)
    if moves.lines[1:]:  # The first is the zero line.
        moves.legend(frameon=False, labelcolor=TEXT)
    return figure


def _style(axes: Axes, title: str) -> None:
    axes.set_title(title, loc="left", color=TEXT, fontsize=11)
    axes.axhline(0, color=QUIET, linewidth=1)
    axes.grid(axis="y", color=GRID, linewidth=1)
    axes.set_axisbelow(True)
    axes.spines[:].set_visible(False)
    axes.tick_params(colors=QUIET, length=0)


def _markdown(result: Result, mids: pd.DataFrame, title: str) -> str:
    s = metrics.summary(result)
    rows = [
        ("Profit before fees", _dollars(s["gross_profit"])),
        ("Fees (negative: rebates earned)", _dollars(s["fees"])),
        ("**Profit after fees**", f"**{_dollars(s['net_profit'])}**"),
        ("Largest drawdown", _dollars(s["max_drawdown"])),
        ("Sharpe ratio, per year", f"{s['sharpe']:.1f} ± {s['sharpe_error']:.1f}"),
        ("Trades", f"{s['trades']:,} ({s['shares_traded']:,} shares)"),
        ("Fill rate of limit orders, by shares", _percent(s["fill_rate"])),
        (
            "Maker / taker volume",
            f"{_percent(s['maker_share'])} / {_percent(1 - s['maker_share'])}",
        ),
        ("Average inventory after each fill", f"{s['inventory_after_fills']:,.1f} shares"),
        ("Average inventory over time", f"{s['inventory_time_weighted']:,.1f} shares"),
        (
            "The same, ignoring long or short",
            f"{s['inventory_time_weighted_absolute']:,.1f} shares",
        ),
        ("Largest inventory", f"{s['inventory_largest']:,.0f} shares"),
        ("Position at the end", f"{s['position_at_end']:,} shares"),
    ]
    lines = [f"# {title}", "", "| | |", "| --- | --- |"]
    lines += [f"| {name} | {value} |" for name, value in rows]
    lines += [
        "",
        SHARPE_NOTE,
        "",
        "## Mark-outs",
        "",
        "Cents per share the mid price moved in our favour after a fill, before fees.",
        "",
        "| After | All | Maker | Taker |",
        "| --- | --- | --- | --- |",
    ]
    for horizon, row in metrics.mark_outs(
        result.fills, mids, metrics.session(result)[1]
    ).iterrows():
        cells = (_cents(row[name]) for name in ("all", "maker", "taker"))
        lines.append(f"| {_duration(horizon)} | {' | '.join(cells)} |")
    return "\n".join([*lines, "", "![Dashboard](dashboard.png)", ""])


def _dollars(amount: float) -> str:
    return f"{'-' if amount < 0 else ''}${abs(amount):,.2f}"


def _percent(share: float) -> str:
    return "-" if math.isnan(share) else f"{share:.1%}"


def _cents(amount: float) -> str:
    return "-" if math.isnan(amount) else f"{amount:+.2f}"


def _duration(seconds: float) -> str:
    return f"{seconds * 1000:g} ms" if 0 < seconds < 1 else f"{seconds:g} s"
