"""Features with their labels, split by time.

python -m research.ml.dataset data/12302019.NASDAQ_ITCH50 out/features    writes Parquet files
"""

import argparse
from pathlib import Path

import numpy as np
import pandas as pd

import lobsim
from lobsim import MILLISECOND, PRICE_SCALE, SECOND, at

START, END = at("9:36"), at("15:55")  # The market maker's hours.
INTERVAL = 100 * MILLISECOND
HORIZON = 500 * MILLISECOND

# Learn from the morning, judge on the afternoon. In between lies a gap: the label looks
# HORIZON ahead and the features 10 s back, so without it the two parts would share data.
TEST_START = at("13:00")
GAP = 60 * SECOND

FEATURES = [
    "imbalance_1", "imbalance_3", "imbalance_5", "ofi_100ms", "ofi_500ms", "ofi_1s",
    "spread_ticks", "return_1s", "return_10s", "signed_volume_1s", "volatility_10s",
]  # fmt: skip
# "time_of_day" is in the table but not in the list. Afternoon times never occur in the
# morning, so a model could only guess what they mean.


def build(day: lobsim.Day) -> pd.DataFrame:
    """One row per moment: features from before it, and `move`, the label, from after it."""
    table = lobsim.features(day, START, END + HORIZON, INTERVAL)
    table["time_of_day"] = (table["time_ns"] - at("9:30")) / SECOND
    return add_label(table)


def add_label(table: pd.DataFrame) -> pd.DataFrame:
    """`move`: cents the mid changes over the next HORIZON. `direction`: its sign."""
    ahead = HORIZON // INTERVAL
    later = table["twice_mid"].shift(-ahead)
    known = table["valid"] & table["valid"].shift(-ahead, fill_value=False)
    move = (later - table["twice_mid"]) / 2 * 100 / PRICE_SCALE
    table = table.assign(move=move, direction=np.sign(move))
    return table[known].astype({"direction": int}).reset_index(drop=True)


def between(table: pd.DataFrame, start: int, end: int) -> pd.DataFrame:
    """The rows from `start` up to, but not at, `end`."""
    return table[(table["time_ns"] >= start) & (table["time_ns"] < end)]


def split(table: pd.DataFrame, test_start=TEST_START, test_end=END) -> tuple:
    """(train, test): all rows up to a gap before the test, and the test."""
    return between(table, 0, test_start - GAP), between(table, test_start, test_end)


def main() -> None:
    parser = argparse.ArgumentParser(description="Write features and labels as Parquet.")
    parser.add_argument("file")
    parser.add_argument("output", type=Path)
    parser.add_argument("symbols", nargs="*", default=["AAPL", "MSFT", "INTC", "BAC", "SIRI"])
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for symbol in args.symbols:
        table = build(lobsim.Day(args.file, symbol))
        path = args.output / f"{symbol}.parquet"
        table.to_parquet(path, index=False)
        print(f"{path}: {len(table):,} rows")


if __name__ == "__main__":
    main()
