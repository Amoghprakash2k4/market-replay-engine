"""The result tables of Milestones 6 and 7, with what their columns mean."""

from pathlib import Path

import pandas as pd

import research

RESULTS = Path(research.__file__).parent / "results"

_MAKER = (
    "Market makers on 30 December 2019, 9:36 to 15:55. strategy: best = always at the best "
    "price, model = Avellaneda-Stoikov. fill_model: naive = fills on touch, queue = "
    "queue-aware. latency_us is each way. "
)
_SIGNAL = (
    "Models learned from 9:36 to 12:59 on 30 December 2019 and were tested on 13:00 to 15:55, "
    "predicting the mid price 500 ms ahead. "
)
# Name: (file, description)
EXPERIMENTS = {
    "maker_runs": (
        "runs.csv",
        _MAKER + "One row per run. net_profit is in dollars after fees; fees below zero are "
        "rebates earned; mark_out columns are cents per share of waiting orders, and below zero "
        "means that the price moved against us after the fill.",
    ),
    "maker_overstatement": (
        "overstatement.csv",
        _MAKER + "naive and queue are net profits in dollars. overstated_by is naive minus "
        "queue, with its standard_error. Under 2 standard errors it isn't proven.",
    ),
    "maker_robustness": (
        "robustness.csv",
        _MAKER + "The same comparison for strategy model at 10 us with other settings.",
    ),
    "signal_scores": (
        "signal/scores.csv",
        _SIGNAL + "log_loss: lower is better. right_side_if_moved: share of real moves whose "
        "direction was predicted correctly. better_than_baseline is the difference in log loss.",
    ),
    "signal_trades": (
        "signal/trades.csv",
        _SIGNAL + "The market maker with each signal, queue-aware, 50 us. gain: dollars more than "
        "without a signal, with gain_error, its standard error. Under 2 errors it isn't proven. "
        "strength 1 is the real experiment. oracle knows the true future: it is a cheat that "
        "shows what is possible, never a real result.",
    ),
    "signal_walk_forward": (
        "signal/walk_forward.csv",
        _SIGNAL + "Here instead hour by hour, each time learning from all earlier hours.",
    ),
    "signal_leaks": (
        "signal/leaks.csv",
        _SIGNAL + "LightGBM's scores with two mistakes made on purpose, next to the honest ones.",
    ),
    "signal_importance": (
        "signal/importance.csv",
        _SIGNAL + "What the models use. logistic: weights per standard deviation. lightgbm: "
        "shares of the total gain.",
    ),
}


def rows(name: str, filters: dict[str, object]) -> list[dict]:
    """The rows where every given column has the given value. KeyError for an unknown name or
    a filter that this table doesn't have."""
    file, _ = EXPERIMENTS[name]
    table = pd.read_csv(RESULTS / file)
    for column, value in filters.items():
        if column not in table:
            raise KeyError(column)
        table = table[table[column] == value]
    return table.astype(object).where(table.notna(), None).to_dict("records")
