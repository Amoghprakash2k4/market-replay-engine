"""How good are predicted probabilities? Always judged on rows the model never saw."""

import numpy as np
import pandas as pd

from lobsim import SECOND

from .models import CLASSES

MINUTE = 60 * SECOND
BIG_MOVE_CENTS = 1  # More than one tick.


def log_losses(probabilities: np.ndarray, direction: pd.Series) -> np.ndarray:
    """-ln(the probability given to what happened), for each row."""
    column = np.searchsorted(CLASSES, direction.to_numpy())
    given = probabilities[np.arange(len(column)), column]
    return -np.log(np.clip(given, 1e-15, 1))


def scores(probabilities: np.ndarray, rows: pd.DataFrame) -> dict[str, float]:
    direction, size = rows["direction"].to_numpy(), rows["move"].abs().to_numpy()
    guess = np.array(CLASSES)[probabilities.argmax(axis=1)]
    # Leaving "no change" aside: is up or down the likelier one?
    side = np.where(probabilities[:, 2] > probabilities[:, 0], 1, -1)
    moved, big = direction != 0, size > BIG_MOVE_CENTS
    return {
        "rows": len(rows),
        "accuracy": float((guess == direction).mean()),
        "log_loss": float(log_losses(probabilities, rows["direction"]).mean()),
        "moved": float(moved.mean()),
        "right_side_if_moved": _mean((side == direction)[moved]),
        "big_moves": int(big.sum()),
        "right_side_if_big": _mean((side == direction)[big]),
    }


def improvement(model: np.ndarray, other: np.ndarray, rows: pd.DataFrame) -> tuple[float, float]:
    """How much lower the model's log loss is, and the standard error of that.

    Neighbouring rows look at almost the same half second, so they aren't separate pieces of
    evidence. Whole minutes nearly are: the error comes from the averages of the minutes.
    """
    gain = log_losses(other, rows["direction"]) - log_losses(model, rows["direction"])
    minutes = pd.Series(gain).groupby(rows["time_ns"].to_numpy() // MINUTE).mean()
    return float(gain.mean()), float(minutes.std(ddof=1) / np.sqrt(len(minutes)))


def _mean(values: np.ndarray) -> float:
    return float(values.mean()) if len(values) else np.nan
