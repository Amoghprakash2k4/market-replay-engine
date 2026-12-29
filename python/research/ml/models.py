"""Three models with the same two methods: `fit` and `probabilities` (down, same, up)."""

import numpy as np
import pandas as pd
from sklearn.linear_model import LogisticRegression
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler

from .dataset import FEATURES, GAP

CLASSES = [-1, 0, 1]


class Model:
    """`fit` also learns how big a move is on average, to turn chances into cents."""

    def fit(self, train: pd.DataFrame) -> "Model":
        missing = set(CLASSES) - set(train["direction"])
        if missing:
            raise ValueError(f"the training data has no example of {sorted(missing)}")
        self.up = train.loc[train["direction"] == 1, "move"].mean()
        self.down = train.loc[train["direction"] == -1, "move"].mean()  # Below zero.
        self._fit(train)
        return self

    def _fit(self, train):
        raise NotImplementedError

    def probabilities(self, rows: pd.DataFrame) -> np.ndarray:
        raise NotImplementedError

    def expected_move(self, rows: pd.DataFrame) -> np.ndarray:
        """Cents."""
        chance = self.probabilities(rows)
        return chance[:, 0] * self.down + chance[:, 2] * self.up


class Baseline(Model):
    """Knows only how often each outcome happened. Looks at no feature."""

    def _fit(self, train):
        self.shares = train["direction"].value_counts(normalize=True)[CLASSES].to_numpy()

    def probabilities(self, rows):
        return np.tile(self.shares, (len(rows), 1))


class Logistic(Model):
    def _fit(self, train):
        # The pipeline takes averages and deviations from the training rows only.
        self.pipeline = make_pipeline(StandardScaler(), LogisticRegression(max_iter=1000))
        self.pipeline.fit(train[FEATURES], train["direction"])

    def probabilities(self, rows):
        return self.pipeline.predict_proba(rows[FEATURES])

    def importance(self) -> pd.Series:
        """Weight for "up" minus weight for "down", per standard deviation of the feature."""
        weights = self.pipeline[-1].coef_
        return pd.Series(weights[2] - weights[0], FEATURES)


class Trees(Model):
    """LightGBM. Adds trees until that stops helping on the last fifth of the training time.

    The outcomes are numbered 0, 1, 2 here. LightGBM 4.7 would accept -1, 0, 1, but it doesn't
    translate the labels in `eval_y`, and then stops at the wrong moment.
    """

    def _fit(self, train):
        import lightgbm  # Here, so that the other models work without an OpenMP library.

        time = train["time_ns"]
        cut = time.iloc[int(len(train) * 0.8)]
        fit, check = train[time < cut - GAP], train[time >= cut]
        self.model = lightgbm.LGBMClassifier(
            n_estimators=1000, learning_rate=0.05, num_leaves=15, min_child_samples=500,
            random_state=1, deterministic=True, force_row_wise=True, verbose=-1,
        )  # fmt: skip
        self.model.fit(
            fit[FEATURES], fit["direction"] + 1,
            eval_X=check[FEATURES], eval_y=check["direction"] + 1,
            callbacks=[lightgbm.early_stopping(50, verbose=False)],
        )  # fmt: skip

    def probabilities(self, rows):
        return self.model.predict_proba(rows[FEATURES])

    def importance(self) -> pd.Series:
        """How much each feature's questions improved the fit, as a share of the total."""
        gain = self.model.booster_.feature_importance("gain")
        return pd.Series(gain / gain.sum(), FEATURES)


MODELS = {"baseline": Baseline, "logistic": Logistic, "lightgbm": Trees}
