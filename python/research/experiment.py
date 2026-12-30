"""The main experiment: how much does a naive fill model overstate a market maker's profit?

python -m research.experiment data/12302019.NASDAQ_ITCH50 out/experiment

Runs both market makers with both fill models at four delays. Writes a table of all runs,
the differences between the fill models, the same with other settings, and two charts. The
settings below were chosen before any profit was known, for the reasons given, and never
tuned.
"""

import argparse
import os
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import pandas as pd

import lobsim
from lobsim import MICROSECOND, MILLISECOND, SECOND, Config, FillModel, at

from . import metrics
from .report import BLUE, ORANGE, QUIET, TEXT, style

SYMBOLS = ("AAPL", "MSFT", "INTC", "BAC", "SIRI")  # From a short queue to a long one.
LATENCIES_US = (0, 10, 50, 200)
MODELS = {"naive": FillModel.NAIVE, "queue": FillModel.QUEUE_AWARE}

# From 9:36, so that five minutes after the opening rush are there to measure volatility.
START, END = at("9:36"), at("15:55")
# At midday one lot of 100 shares moves AAPL's quotes by about a cent: AAPL's variance is then
# about 2 cents squared a second, and 14,000 s are left. 1 / (2 x 14,000) = 0.00004.
GAMMA = 4e-5
STRATEGIES = {
    "best": lambda: lobsim.CppQuoteBest(START, END),
    "model": lambda: lobsim.CppAvellanedaStoikov(START, END, gamma=GAMMA),
}
STRATEGY_TITLES = {"best": "Always at the best price", "model": "Avellaneda-Stoikov"}
CURVE_NS = (0, 10 * MILLISECOND, 100 * MILLISECOND, SECOND, 10 * SECOND)


def run_one(day, mids, strategy, model, latency_us, make=None):
    """One row of the table, and the profit made in each minute."""
    latency = latency_us * MICROSECOND
    config = Config(
        fill_model=MODELS[model],
        data_latency_ns=latency,
        order_latency_ns=latency,
        response_latency_ns=latency,
    )
    result = lobsim.run(day, (make or STRATEGIES[strategy])(), config)
    s = metrics.summary(result)
    curve = metrics.mark_outs(result.fills, mids, metrics.session(result)[1], CURVE_NS)["maker"]
    row = {
        "symbol": day.symbol,
        "strategy": strategy,
        "fill_model": model,
        "latency_us": latency_us,
        "net_profit": s["net_profit"],
        "fees": s["fees"],
        "shares": s["shares_traded"],
        "cents_per_share": 100 * s["net_profit"] / s["shares_traded"] if s["shares_traded"] else 0,
        "fill_rate": s["fill_rate"],
        "maker_share": s["maker_share"],
        "sharpe": s["sharpe"],
        "max_drawdown": s["max_drawdown"],
        "largest_inventory": s["inventory_largest"],
        "inventory_absolute": s["inventory_time_weighted_absolute"],
        "orders": len(result.orders),
    }
    row |= {f"mark_out_{seconds:g}s": cents for seconds, cents in curve.items()}
    return row, metrics.minute_changes(result.pnl)


def run_grid(days) -> tuple[pd.DataFrame, pd.DataFrame]:
    """All runs, and for each pair of runs that differ only in the fill model, the difference."""
    mids = {day.symbol: lobsim.mid_prices(day) for day in days}
    jobs = list(product(days, STRATEGIES, LATENCIES_US, MODELS))

    def work(job):
        day, strategy, latency_us, model = job
        return run_one(day, mids[day.symbol], strategy, model, latency_us)

    done = _parallel(work, jobs)
    runs = pd.DataFrame([row for row, _ in done])
    gaps = [
        overstatement(done[i], done[i + 1])  # MODELS varies fastest: naive, then queue.
        for i in range(0, len(done), 2)
    ]
    return runs, pd.DataFrame(gaps)


def run_robustness(days, latency_us=10) -> pd.DataFrame:
    """The model's result with other settings. Not for choosing better ones: it shows whether
    the conclusion depends on the ones above."""
    mids = {day.symbol: lobsim.mid_prices(day) for day in days}
    jobs = list(product(days, (GAMMA / 4, GAMMA, GAMMA * 4), (1, 2), MODELS))

    def work(job):
        day, gamma, ticks, model = job
        return run_one(
            day, mids[day.symbol], "model", model, latency_us,
            lambda: lobsim.CppAvellanedaStoikov(START, END, gamma=gamma, requote_ticks=ticks),
        )  # fmt: skip

    done = _parallel(work, jobs)
    rows = []
    for i in range(0, len(done), 2):
        _, gamma, ticks, _ = jobs[i]
        rows.append({"gamma": gamma, "requote_ticks": ticks} | overstatement(done[i], done[i + 1]))
    return pd.DataFrame(rows)


def _parallel(work, jobs):
    # Threads, not processes: the strategies are C++ and don't need the GIL.
    with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) - 2)) as pool:
        return list(pool.map(work, jobs))


def overstatement(naive, queue):
    """Naive minus queue-aware. Both saw the same market, so its ups and downs mostly cancel,
    and the spread of the difference from minute to minute says how certain it is."""
    (row, naive_minutes), (other, queue_minutes) = naive, queue
    difference = naive_minutes - queue_minutes
    return {
        "symbol": row["symbol"],
        "strategy": row["strategy"],
        "latency_us": row["latency_us"],
        "naive": row["net_profit"],
        "queue": other["net_profit"],
        "overstated_by": row["net_profit"] - other["net_profit"],
        "standard_error": float(difference.std(ddof=1) * np.sqrt(len(difference))),
    }


def plot_profit(runs: pd.DataFrame):
    figure, grid = _panels("Profit after fees, dollars, by delay each way", sharey="col")
    for (row, strategy), (column, symbol) in _each():
        axes = grid[row, column]
        style(axes, f"{symbol}" if row == 0 else "")
        for offset, (model, color) in zip((-0.2, 0.2), _colors(), strict=True):
            chosen = _select(runs, symbol, strategy, model)
            axes.bar(np.arange(len(chosen)) + offset, chosen["net_profit"], 0.36, color=color)
        axes.set_xticks(range(len(LATENCIES_US)), [f"{us} µs" for us in LATENCIES_US])
    return figure


def plot_mark_outs(runs: pd.DataFrame, latency_us: int):
    title = f"Mark-out of waiting orders, cents per share, {latency_us} µs each way"
    figure, grid = _panels(title, sharey="col")
    columns = [c for c in runs.columns if c.startswith("mark_out_")]
    for (row, strategy), (column, symbol) in _each():
        axes = grid[row, column]
        style(axes, f"{symbol}" if row == 0 else "")
        for model, color in _colors():
            chosen = _select(runs, symbol, strategy, model)
            chosen = chosen[chosen["latency_us"] == latency_us]
            axes.plot(chosen[columns].iloc[0].to_numpy(), color=color, linewidth=2, marker="o",
                      markersize=7, markeredgecolor="white", markeredgewidth=1.2)  # fmt: skip
        axes.set_xticks(range(len(columns)), ["0", "10 ms", "0.1 s", "1 s", "10 s"])
    return figure


def plot_day(days):
    """Profit through the day of the model without delay: the picture in the README."""
    figure, panels = plt.subplots(1, len(days), figsize=(11, 4), layout="constrained")
    figure.suptitle("Same strategy, same day. Only the rule for fills differs.",
                    x=0.01, ha="left", color=TEXT, fontsize=14, fontweight="bold")  # fmt: skip
    for axes, day in zip(panels, days, strict=True):
        style(axes, f"{day.symbol}, profit after fees, dollars")
        for model, color in _colors():
            config = Config(fill_model=MODELS[model])
            pnl = lobsim.run(day, STRATEGIES["model"](), config).pnl
            hours = pnl["time_ns"] / (3600 * SECOND)
            profit = pnl["profit"] / lobsim.PRICE_SCALE
            axes.plot(hours, profit, color=color, linewidth=2)
            end = profit.iloc[-1]
            axes.annotate(f"{'-' if end < 0 else '+'}${abs(end):,.0f}", (hours.iloc[-1], end),
                          xytext=(6, 0), textcoords="offset points", va="center",
                          color=TEXT, fontweight="bold")  # fmt: skip
        axes.margins(y=0.15)
        axes.set_xlim(9.5, 16.7)
        axes.set_xticks(range(10, 17), [f"{hour}:00" for hour in range(10, 17)])
    keys = [plt.Line2D([], [], color=color, linewidth=3) for _, color in _colors()]
    names = ["Filled when the price touches", "Filled when the queue allows"]
    figure.legend(keys, names, loc="outside lower center", ncols=2, frameon=False,
                  labelcolor=TEXT, fontsize=11)  # fmt: skip
    return figure


def _panels(title, **options):
    figure, grid = plt.subplots(
        len(STRATEGIES), len(SYMBOLS), figsize=(16, 7), layout="constrained", **options
    )
    figure.suptitle(title, x=0.01, ha="left", color=TEXT, fontsize=14, fontweight="bold")
    for row, strategy in enumerate(STRATEGIES):
        grid[row, 0].set_ylabel(STRATEGY_TITLES[strategy], color=QUIET)
    keys = [plt.Rectangle((0, 0), 1, 1, color=color) for _, color in _colors()]
    figure.legend(keys, ["Naive fills", "Queue-aware fills"], loc="upper right", ncols=2,
                  frameon=False, labelcolor=TEXT)  # fmt: skip
    return figure, grid


def _each():
    return product(enumerate(STRATEGIES), enumerate(SYMBOLS))


def _colors():
    return list(zip(MODELS, (ORANGE, BLUE), strict=True))


def _select(runs, symbol, strategy, model):
    return runs[
        (runs["symbol"] == symbol) & (runs["strategy"] == strategy) & (runs["fill_model"] == model)
    ]


def main() -> None:
    parser = argparse.ArgumentParser(description="Compare fill models for two market makers.")
    parser.add_argument("file")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with ThreadPoolExecutor(len(SYMBOLS)) as pool:
        days = list(pool.map(lambda symbol: lobsim.Day(args.file, symbol), SYMBOLS))
    runs, gaps = run_grid(days)
    args.output.mkdir(parents=True, exist_ok=True)
    runs.round(4).to_csv(args.output / "runs.csv", index=False)
    gaps.round(2).to_csv(args.output / "overstatement.csv", index=False)
    robustness = run_robustness(days)
    robustness.round(6).to_csv(args.output / "robustness.csv", index=False)
    for name, figure in (
        ("profit", plot_profit(runs)),
        ("mark_outs", plot_mark_outs(runs, latency_us=50)),
        ("day", plot_day([day for day in days if day.symbol in ("MSFT", "INTC")])),
    ):
        figure.savefig(args.output / f"{name}.png", dpi=110)
        plt.close(figure)
    print(gaps.round(2).to_string(index=False))
    print(robustness.round(6).to_string(index=False))


if __name__ == "__main__":
    main()
