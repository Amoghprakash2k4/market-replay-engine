import numpy as np
import pytest

import lobsim
from itch_file import random_day
from lobsim import Config, FillModel
from research import experiment, metrics


@pytest.fixture(scope="module")
def day(tmp_path_factory):
    return lobsim.Day(random_day(tmp_path_factory.mktemp("itch") / "day"), "TEST")


def test_every_gap_compares_the_right_two_runs(day):
    runs, gaps = experiment.run_grid([day])
    assert len(runs) == 16
    assert len(gaps) == 8
    assert not runs.duplicated(["strategy", "fill_model", "latency_us"]).any()
    for gap in gaps.itertuples():
        for name, model in (("naive", FillModel.NAIVE), ("queue", FillModel.QUEUE_AWARE)):
            latency = gap.latency_us * 1_000
            result = lobsim.run(
                day,
                experiment.STRATEGIES[gap.strategy](),
                Config(
                    fill_model=model,
                    data_latency_ns=latency,
                    order_latency_ns=latency,
                    response_latency_ns=latency,
                ),
            )
            assert getattr(gap, name) == metrics.summary(result)["net_profit"]
        assert gap.overstated_by == pytest.approx(gap.naive - gap.queue)


def test_the_delay_applies_to_every_leg(day):
    # Two seconds, because this made-up market changes only about once a second.
    delay = 2 * lobsim.SECOND
    config = Config(data_latency_ns=delay, order_latency_ns=delay, response_latency_ns=delay)
    expected = lobsim.run(day, experiment.STRATEGIES["best"](), config)
    row, _ = experiment.run_one(day, lobsim.mid_prices(day), "best", "queue", 2_000_000)
    assert row["orders"] == len(expected.orders)
    assert row["net_profit"] == metrics.summary(expected)["net_profit"]


def test_standard_error_of_the_gap():
    row = {"symbol": "X", "strategy": "best", "latency_us": 0}
    # Differences 1, 3, 5: deviation 2, and the total is uncertain by 2 x sqrt(3).
    gap = experiment.overstatement(
        (row | {"net_profit": 19.0}, np.array([2.0, 7.0, 10.0])),
        (row | {"net_profit": 10.0}, np.array([1.0, 4.0, 5.0])),
    )
    assert gap["overstated_by"] == 9
    assert gap["standard_error"] == pytest.approx(2 * np.sqrt(3))


def test_robustness_includes_the_chosen_settings(day):
    table = experiment.run_robustness([day])
    assert len(table) == 6
    _, gaps = experiment.run_grid([day])
    chosen = table[(table["gamma"] == experiment.GAMMA) & (table["requote_ticks"] == 1)]
    same = gaps[(gaps["strategy"] == "model") & (gaps["latency_us"] == 10)]
    assert chosen["overstated_by"].iloc[0] == same["overstated_by"].iloc[0]
