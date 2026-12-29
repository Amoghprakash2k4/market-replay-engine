"""The ML code. That the features never see the future is tested in C++, in features_test.cpp."""

from types import SimpleNamespace

import numpy as np
import pandas as pd
import pytest

import lobsim
from itch_file import CLOSE, OPEN, random_day
from lobsim import MICROSECOND, MILLISECOND, SECOND, Config, Strategy
from research import experiment
from research.ml import dataset, evaluate, models, study
from strategies.market_maker import AvellanedaStoikov


@pytest.fixture(scope="module")
def day(tmp_path_factory):
    return lobsim.Day(random_day(tmp_path_factory.mktemp("itch") / "day"), "TEST")


@pytest.fixture(scope="module")
def table(day):
    return dataset.build(day)


@pytest.fixture(scope="module")
def fitted(table):
    train, _ = dataset.split(table)
    return {name: make().fit(train) for name, make in models.MODELS.items()}


def test_features_match_what_a_strategy_sees_one_delay_later(day):
    """A prediction for time t is given to the strategy at t + delay. Its own delayed book
    must then hold exactly the market that the features describe."""
    delay = 40 * MILLISECOND
    start, end = OPEN + 60 * SECOND, OPEN + 1000 * SECOND
    rows = lobsim.features(day, start, end).set_index("time_ns")
    seen = []

    class Watch(Strategy):
        def on_start(self, gateway, book):
            self.gateway, self.book = gateway, book
            gateway.set_timer(start + delay)

        def on_timer(self, now):
            row = rows.loc[now - delay]
            book = self.book
            if row["valid"]:
                bids, asks = book.bid_qtys, book.ask_qtys
                for levels in (1, 3, 5):
                    b, a = bids[:levels].sum(), asks[:levels].sum()
                    assert row[f"imbalance_{levels}"] == pytest.approx((b - a) / (b + a))
                assert row["twice_mid"] == book.best_bid + book.best_ask
                assert row["spread_ticks"] == (book.best_ask - book.best_bid) / 100
                seen.append(now)
            if now < end:
                self.gateway.set_timer(now + 100 * MILLISECOND)

    lobsim.run(day, Watch(), Config(data_latency_ns=delay))
    assert len(seen) > 5000


def test_label_by_hand():
    # The mid is 10.00, 10.00, ... and 10.01 from the 7th row; the 10th row is not valid.
    twice_mid = [200_000] * 6 + [200_200] * 6
    valid = [True] * 9 + [False] + [True] * 2
    rows = pd.DataFrame({"twice_mid": twice_mid, "valid": valid})
    labelled = dataset.add_label(rows.assign(row=range(12)))
    # Five rows ahead is half a second. Row 4 would need row 9, and 7 to 11 have no future.
    assert labelled["row"].tolist() == [0, 1, 2, 3, 5, 6]
    assert labelled["move"].tolist() == [0, 1, 1, 1, 1, 0]
    assert labelled["direction"].tolist() == [0, 1, 1, 1, 1, 0]


def test_training_ends_well_before_the_test(table):
    train, test = dataset.split(table)
    # The last label in training is known before the first test feature begins.
    reach_back = 10 * SECOND
    assert train["time_ns"].max() + dataset.HORIZON < test["time_ns"].min() - reach_back
    assert test["time_ns"].min() >= dataset.TEST_START
    assert test["time_ns"].max() < dataset.END
    assert len(train) > 50_000 and len(test) > 50_000


def test_time_of_day_is_not_a_feature(table):
    assert "time_of_day" in table
    assert not {"time_of_day", "time_ns", "move", "direction"} & set(dataset.FEATURES)


@pytest.mark.parametrize("name", models.MODELS)
def test_probabilities(fitted, table, name):
    _, test = dataset.split(table)
    chance = fitted[name].probabilities(test)
    assert chance.shape == (len(test), 3)
    assert (chance >= 0).all()
    assert np.allclose(chance.sum(axis=1), 1)


def test_models_learn_and_the_columns_are_down_same_up():
    # Up follows a high imbalance and down a low one, except for some noise.
    rng = np.random.default_rng(3)
    n = 30_000
    rows = pd.DataFrame(rng.normal(size=(n, len(dataset.FEATURES))), columns=dataset.FEATURES)
    score = rows["imbalance_1"] + rng.normal(scale=0.3, size=n)
    rows["direction"] = np.where(score > 1, 1, np.where(score < -1, -1, 0))
    rows["move"] = rows["direction"] * np.where(score > 0, 2.0, 0.5)
    rows["time_ns"] = np.arange(n) * 100 * MILLISECOND
    train, test = rows[:20_000], rows[20_600:]
    for name in ("logistic", "lightgbm"):
        model = models.MODELS[name]().fit(train)
        assert model.importance().abs().idxmax() == "imbalance_1"
        chance = model.probabilities(test)
        assert chance[test["direction"] == 1].mean(axis=0).argmax() == 2
        assert chance[test["direction"] == -1].mean(axis=0).argmax() == 0
        gain, error = evaluate.improvement(chance, models.Baseline().fit(train).probabilities(test),
                                           test)  # fmt: skip
        assert gain > 10 * error > 0
        # A rise is 2 cents and a fall 0.5.
        assert model.expected_move(test) == pytest.approx(2 * chance[:, 2] - 0.5 * chance[:, 0])


def test_lightgbm_stops_on_the_right_labels(fitted, table):
    """LightGBM 4.7 doesn't translate -1, 0, 1 in `eval_y`. Its stopping rule then saw wrong
    answers, and it kept 1 tree. So: is the loss it reports the real one?"""
    train, _ = dataset.split(table)
    trees = fitted["lightgbm"]
    check = train[train["time_ns"] >= train["time_ns"].iloc[int(len(train) * 0.8)]]
    real = evaluate.log_losses(trees.probabilities(check), check["direction"]).mean()
    assert trees.model.best_score_["valid_0"]["multi_logloss"] == pytest.approx(real)


def test_training_without_every_outcome_is_refused(table):
    with pytest.raises(ValueError, match="no example"):
        models.Baseline().fit(table[table["direction"] >= 0])


def test_scores_by_hand():
    rows = pd.DataFrame({"direction": [0, 1, -1, 1], "move": [0.0, 0.5, -2.0, 1.5]})
    chance = np.array([[0.1, 0.8, 0.1], [0.2, 0.5, 0.3], [0.6, 0.3, 0.1], [0.3, 0.5, 0.2]])
    s = evaluate.scores(chance, rows)
    assert s["accuracy"] == 0.5  # The first and the third.
    assert s["log_loss"] == pytest.approx(-np.log([0.8, 0.3, 0.6, 0.2]).mean())
    assert s["moved"] == 0.75
    assert s["right_side_if_moved"] == pytest.approx(2 / 3)
    assert (s["big_moves"], s["right_side_if_big"]) == (2, 0.5)


def test_improvement_counts_minutes_not_rows():
    # Two rows in each of three minutes. The gains are ln 2, 0 and ln 4 in every row.
    minutes = np.repeat([0, 1, 2], 2)
    rows = pd.DataFrame({"direction": 0, "time_ns": minutes * 60 * SECOND})
    chance = np.zeros((6, 3))
    chance[:, 1] = np.array([0.5, 0.25, 1.0])[minutes]
    gain, error = evaluate.improvement(chance, np.full((6, 3), 0.25), rows)
    assert gain == pytest.approx(np.log(2))
    assert error == pytest.approx(np.log(2) / np.sqrt(3))


def made_up_signal(n=5000):
    times = OPEN + 400 * SECOND + np.arange(n) * 700 * MILLISECOND
    return times, np.random.default_rng(5).choice([-1.5, -0.4, 0.0, 0.4, 1.5], n)


@pytest.mark.parametrize("latency", [0, 7 * MILLISECOND])
def test_python_and_cpp_agree_with_a_signal(day, latency):
    config = Config(data_latency_ns=latency, order_latency_ns=latency)
    settings = (OPEN + 300 * SECOND, CLOSE - 60 * SECOND, 1e-4)
    signal = dict(signal=made_up_signal(), signal_delay_ns=latency)
    a = lobsim.run(day, AvellanedaStoikov(*settings, **signal), config)
    b = lobsim.run(day, lobsim.CppAvellanedaStoikov(*settings, **signal), config)
    without = lobsim.run(day, lobsim.CppAvellanedaStoikov(*settings), config)
    assert len(a.fills) > 30
    assert not b.orders.equals(without.orders)
    for name in ("orders", "fills", "acks", "pnl"):
        assert getattr(a, name).equals(getattr(b, name)), name


def test_trades_use_the_right_signal_strength_and_delay(day, table, fitted):
    chosen = {"TEST": study.signals(table, fitted)}
    trades = study.trade_all([day], chosen)
    assert len(trades) == len(study.SIGNALS) * 3
    assert (trades.loc[trades["signal"] == "none", ["gain", "gain_error"]] == 0).all(axis=None)
    delay = study.LATENCY_US * MICROSECOND
    config = Config(data_latency_ns=delay, order_latency_ns=delay, response_latency_ns=delay)
    _, test = dataset.split(table)
    true_moves = test["move"].to_numpy()
    for strength in (1.0, 4.0):
        expected = lobsim.run(
            day,
            lobsim.CppAvellanedaStoikov(
                dataset.TEST_START, dataset.END, gamma=experiment.GAMMA,
                signal=(test["time_ns"].to_numpy(), strength * true_moves), signal_delay_ns=delay,
            ),
            config,
        )  # fmt: skip
        row = trades[(trades["signal"] == "oracle") & (trades["strength"] == strength)].iloc[0]
        assert row["net_profit"] == expected.profit / lobsim.PRICE_SCALE
        assert row["orders"] == len(expected.orders)


def test_each_hour_learns_only_from_earlier_ones(table, monkeypatch):
    seen = []

    def spy(symbol, rows, start, end):
        train, test = dataset.split(rows, start, end)
        seen.append((train["time_ns"].max(), test["time_ns"].min(), test["time_ns"].max()))
        return pd.DataFrame({"symbol": [symbol]}), None

    monkeypatch.setattr(study, "fit_and_score", spy)
    study.walk_forward("TEST", table)
    assert len(seen) == 5
    for last_train, first_test, last_test in seen:
        assert last_train + dataset.GAP <= first_test < last_test
    assert [first for _, first, _ in seen[1:]] > [last for _, _, last in seen[:-1]]


def test_a_gain_is_measured_against_the_same_stock(monkeypatch):
    # Per minute, "none" makes 1 on A and 10 on B, and each later signal 1 more.
    def fake(day, mids, signal, strength, name):
        minutes = np.array([1.0, 1.0]) * (1 if day.symbol == "A" else 10)
        row = {"symbol": day.symbol, "strategy": name, "strength": strength}
        return row, minutes + study.SIGNALS.index(name)

    monkeypatch.setattr(study, "trade", fake)
    monkeypatch.setattr(lobsim, "mid_prices", lambda day: None)
    days = [SimpleNamespace(symbol=symbol) for symbol in "AB"]
    trades = study.trade_all(days, {day.symbol: dict.fromkeys(study.SIGNALS) for day in days})
    assert trades["gain"].tolist() == [0, 2, 4, 6] * 6
