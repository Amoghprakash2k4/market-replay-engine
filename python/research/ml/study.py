"""The Milestone 7 study: can the next half second be predicted, and does knowing help?

make signal    or    python -m research.ml.study data/12302019.NASDAQ_ITCH50 out/signal

1. Three models learn from the morning and are scored on the afternoon.
2. The same hour by hour, each time learning from all earlier hours.
3. Two leaks made on purpose, to show what a false result looks like.
4. The Milestone 6 market maker trades that afternoon with and without the predictions.

STRENGTH, the hours and the models' settings were fixed before any result was seen.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import pandas as pd

import lobsim
from lobsim import MICROSECOND, SECOND, at

from .. import experiment
from ..report import BLUE, ORANGE, QUIET, TEXT, style
from . import dataset, evaluate
from .models import MODELS, Trees

LATENCY_US = 50
# Cents that the quotes move per cent of predicted move. One, because the prediction is
# already a change of the price that the quotes are centred on.
STRENGTH = 1.0
OTHER_STRENGTHS = (2.0, 4.0)
# "oracle" is the true future: a leak on purpose. It shows the most that a signal could do.
SIGNALS = ("none", "logistic", "lightgbm", "oracle")
HOURS = [(at(f"{hour}:00"), min(at(f"{hour + 1}:00"), dataset.END)) for hour in range(11, 16)]
TITLES = {"none": "No signal", "logistic": "Logistic regression", "lightgbm": "LightGBM",
          "oracle": "True future (cheating)"}  # fmt: skip


def fit_and_score(symbol: str, table: pd.DataFrame, test_start: int, test_end: int):
    """Scores of each model on the test hours, and the fitted models."""
    train, test = dataset.split(table, test_start, test_end)
    fitted = {name: make().fit(train) for name, make in MODELS.items()}
    chances = {name: model.probabilities(test) for name, model in fitted.items()}
    rows = []
    for name in fitted:
        row = {"symbol": symbol, "model": name} | evaluate.scores(chances[name], test)
        for other in ("baseline", "logistic"):
            gain, error = evaluate.improvement(chances[name], chances[other], test)
            row |= {f"better_than_{other}": gain, f"error_{other}": error}
        rows.append(row)
    return pd.DataFrame(rows), fitted


def walk_forward(symbol: str, table: pd.DataFrame) -> pd.DataFrame:
    parts = []
    for start, end in HOURS:
        scored, _ = fit_and_score(symbol, table, start, end)
        parts.append(scored.assign(hour=start // (3600 * SECOND)))
    return pd.concat(parts)


def leaks(symbol: str, table: pd.DataFrame) -> list[dict]:
    """The afternoon's scores, honest and with two classic mistakes. Always LightGBM."""
    train, test = dataset.split(table)

    def score(name, model, rows):
        return {"symbol": symbol, "how": name} | evaluate.scores(model.probabilities(rows), rows)

    # Mistake 1: rows are dealt out at random, so each test row has neighbours in training
    # that look at nearly the same half second.
    dealt = np.random.default_rng(1).random(len(table)) < 0.8
    held_out = table[~dealt & (table["time_ns"] >= dataset.TEST_START)]
    # Mistake 2: the return of the last second is taken half a second too late.
    peek = table.assign(return_1s=table["return_1s"].shift(-5)).dropna()
    peek_train, peek_test = dataset.split(peek)
    return [
        score("honest", Trees().fit(train), test),
        score("random split", Trees().fit(table[dealt]), held_out),
        score("feature that peeks", Trees().fit(peek_train), peek_test),
    ]


def signals(table: pd.DataFrame, fitted) -> dict[str, tuple[np.ndarray, np.ndarray]]:
    """For each signal, the times of the afternoon and the predicted moves in cents."""
    _, test = dataset.split(table)
    times = test["time_ns"].to_numpy()
    moves = {
        "none": np.zeros(len(test)),  # The same timers, so that only the predictions differ.
        "oracle": test["move"].to_numpy(),
    } | {name: fitted[name].expected_move(test) for name in ("logistic", "lightgbm")}
    return {name: (times, moves[name]) for name in SIGNALS}


def trade(day: lobsim.Day, mids: pd.DataFrame, signal, strength: float, name: str):
    """One afternoon of the market maker: a row of results, and its profit by minute."""
    times, moves = signal

    def make():
        return lobsim.CppAvellanedaStoikov(
            dataset.TEST_START, dataset.END, gamma=experiment.GAMMA,
            signal=(times, strength * moves), signal_delay_ns=LATENCY_US * MICROSECOND,
        )  # fmt: skip

    row, minutes = experiment.run_one(day, mids, name, "queue", LATENCY_US, make)
    return row | {"strength": strength}, minutes


def trade_all(days, chosen) -> pd.DataFrame:
    """Every signal at every strength, with its gain over no signal on the same afternoon."""
    mids = {day.symbol: lobsim.mid_prices(day) for day in days}
    jobs = list(product(days, (STRENGTH, *OTHER_STRENGTHS), SIGNALS))
    done = experiment._parallel(
        lambda job: trade(job[0], mids[job[0].symbol], chosen[job[0].symbol][job[2]], *job[1:]),
        jobs,
    )
    rows = []
    for i, (row, minutes) in enumerate(done):
        _, without = done[i - i % len(SIGNALS)]  # SIGNALS varies fastest and starts with none.
        gain = minutes - without
        error = gain.std(ddof=1) * np.sqrt(len(gain))
        rows.append(row | {"gain": gain.sum(), "gain_error": float(error)})
    return pd.DataFrame(rows).rename(columns={"strategy": "signal"})


def plot_profit(trades: pd.DataFrame):
    chosen = trades[trades["strength"] == STRENGTH]
    figure, grid = plt.subplots(1, 5, figsize=(16, 4), layout="constrained")
    figure.suptitle("Profit after fees from 13:00 to 15:55, dollars, 50 µs each way, real queue",
                    x=0.01, ha="left", color=TEXT, fontsize=14, fontweight="bold")  # fmt: skip
    colors = dict(zip(SIGNALS, (QUIET, BLUE, ORANGE, "#c9c9c9"), strict=True))
    for axes, symbol in zip(grid, experiment.SYMBOLS, strict=True):
        style(axes, symbol)
        profit = chosen[chosen["symbol"] == symbol].set_index("signal")["net_profit"]
        axes.bar(range(len(SIGNALS)), profit[list(SIGNALS)], 0.7, color=list(colors.values()))
        axes.set_xticks([])
    keys = [plt.Rectangle((0, 0), 1, 1, color=color) for color in colors.values()]
    figure.legend(keys, [TITLES[name] for name in SIGNALS], loc="outside lower center", ncols=4,
                  frameon=False, labelcolor=TEXT)  # fmt: skip
    return figure


def main() -> None:
    parser = argparse.ArgumentParser(description="Predict the mid price, and trade on it.")
    parser.add_argument("file")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(len(experiment.SYMBOLS)) as pool:
        days = list(pool.map(lambda symbol: lobsim.Day(args.file, symbol), experiment.SYMBOLS))
        tables = dict(zip(experiment.SYMBOLS, pool.map(dataset.build, days), strict=True))
    scored, hourly, leaked, importance, chosen = [], [], [], [], {}
    for symbol, table in tables.items():
        table.to_parquet(args.output / f"{symbol}.parquet", index=False)
        result, fitted = fit_and_score(symbol, table, dataset.TEST_START, dataset.END)
        scored.append(result)
        hourly.append(walk_forward(symbol, table))
        leaked += leaks(symbol, table)
        chosen[symbol] = signals(table, fitted)
        for name in ("logistic", "lightgbm"):
            row = {"symbol": symbol, "model": name}
            importance.append(row | fitted[name].importance().to_dict())
    results = {
        "scores": pd.concat(scored),
        "walk_forward": pd.concat(hourly),
        "leaks": pd.DataFrame(leaked),
        "importance": pd.DataFrame(importance),
        "trades": trade_all(days, chosen),
    }
    for name, result in results.items():
        result.round(5).to_csv(args.output / f"{name}.csv", index=False)
        print(f"\n{name}\n{result.round(4).to_string(index=False)}")
    figure = plot_profit(results["trades"])
    figure.savefig(args.output / "signal_profit.png", dpi=110)
    plt.close(figure)


if __name__ == "__main__":
    main()
