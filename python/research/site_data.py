"""Writes the recorded results of the real day for the website.

python -m research.site_data data/12302019.NASDAQ_ITCH50 docs/playground/real_day.js

The 80 runs of the experiment, with the profit every five minutes. Only our own results: no
message of the exchange is in there.
"""

import argparse
import json
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

import numpy as np
import pandas as pd

import lobsim
from lobsim import MICROSECOND, PRICE_SCALE, SECOND, Config

from . import experiment

RECORDED = Path(__file__).resolve().parent / "results" / "runs.csv"
STEP = 300 * SECOND
COLUMNS = {
    "net_profit": "profit",
    "shares": "shares",
    "cents_per_share": "cents",
    "fill_rate": "fill_rate",
    "mark_out_0s": "at_once",
    "mark_out_1s": "after_1s",
}


def every_five_minutes(pnl: pd.DataFrame) -> list[float]:
    """Profit in dollars at 9:30, 9:35 and so on, and at the close."""
    time = pnl["time_ns"].to_numpy()
    grid = np.append(np.arange(time[0], time[-1], STEP), time[-1])
    latest = np.searchsorted(time, grid, side="right") - 1
    return [round(float(p) / PRICE_SCALE, 2) for p in pnl["profit"].to_numpy()[latest]]


def main() -> None:
    parser = argparse.ArgumentParser(description="Write the website's recorded results.")
    parser.add_argument("file")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with ThreadPoolExecutor(len(experiment.SYMBOLS)) as pool:
        days = dict(
            zip(
                experiment.SYMBOLS,
                pool.map(lambda symbol: lobsim.Day(args.file, symbol), experiment.SYMBOLS),
                strict=True,
            )
        )
    recorded = pd.read_csv(RECORDED).set_index(["symbol", "strategy", "fill_model", "latency_us"])

    def one(job):
        symbol, strategy, latency_us, model = job
        latency = latency_us * MICROSECOND
        config = Config(
            fill_model=experiment.MODELS[model],
            data_latency_ns=latency,
            order_latency_ns=latency,
            response_latency_ns=latency,
        )
        result = lobsim.run(days[symbol], experiment.STRATEGIES[strategy](), config)
        curve = every_five_minutes(result.pnl)
        row = recorded.loc[(symbol, strategy, model, latency_us)]
        if abs(curve[-1] - row["net_profit"]) > 0.01:
            raise SystemExit(f"{job} differs from {RECORDED.name}")
        numbers = {name: round(float(row[column]), 4) for column, name in COLUMNS.items()}
        return "|".join(map(str, job)), numbers | {"curve": curve}

    jobs = list(
        product(
            experiment.SYMBOLS,
            experiment.STRATEGIES,
            experiment.LATENCIES_US,
            experiment.MODELS,
        )
    )
    runs = dict(experiment._parallel(one, jobs))
    text = json.dumps(runs, separators=(",", ":"))
    args.output.write_text(
        "// Recorded results, written by python/research/site_data.py. Don't edit.\n"
        f"const REAL_DAY = {text};\n",
        encoding="utf-8",
    )
    print(f"{len(runs)} runs, {args.output.stat().st_size / 1000:.0f} KB")


if __name__ == "__main__":
    main()
