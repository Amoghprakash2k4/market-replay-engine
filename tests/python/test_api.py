import json
import time

import pytest
from fastapi.testclient import TestClient

import lobsim
from api import runs as api_runs
from api.app import create_app
from itch_file import random_day
from lobsim import MICROSECOND, Config
from research import experiment, metrics


@pytest.fixture(scope="module")
def file(tmp_path_factory):
    return random_day(tmp_path_factory.mktemp("itch") / "day")


@pytest.fixture(scope="module")
def folder(tmp_path_factory):
    return tmp_path_factory.mktemp("runs")


@pytest.fixture(scope="module")
def client(file, folder):
    with TestClient(create_app(file, folder)) as client:
        yield client


def finish(client, **config):
    started = client.post("/backtests", json={"symbol": "TEST", "strategy": "best"} | config)
    assert started.status_code == 202, started.text
    run_id = started.json()["run_id"]
    for _ in range(600):
        run = client.get(f"/backtests/{run_id}").json()
        if run["status"] not in ("queued", "running"):
            return run
        time.sleep(0.05)
    raise TimeoutError(run_id)


def test_a_run_gives_the_same_numbers_as_python(client, file):
    run = finish(client, strategy="model", fill_model="naive", latency_us=70, requote_ticks=2)
    assert run["status"] == "done"
    latency = 70 * MICROSECOND
    expected = lobsim.run(
        lobsim.Day(file, "TEST"),
        lobsim.CppAvellanedaStoikov(
            experiment.START, experiment.END, gamma=experiment.GAMMA, requote_ticks=2
        ),
        Config(
            fill_model=lobsim.FillModel.NAIVE,
            data_latency_ns=latency,
            order_latency_ns=latency,
            response_latency_ns=latency,
        ),
    )
    s = metrics.summary(expected)
    assert run["summary"]["net_profit"] == s["net_profit"]
    assert run["summary"]["shares_traded"] == s["shares_traded"]
    assert run["summary"]["taker_share_percent"] == round(100 * (1 - s["maker_share"]), 4)
    assert run["config"]["gamma"] == experiment.GAMMA
    assert s["shares_traded"] > 1000

    fills = client.get(f"/backtests/{run['run_id']}/fills").json()
    assert fills["fills"] == len(expected.fills)
    assert fills["shares_bought"] + fills["shares_sold"] == s["shares_traded"]
    pnl = client.get(f"/backtests/{run['run_id']}/pnl").json()["rows"]
    assert pnl[-1] == {"time": "16:00:00.000000", "net_profit": s["net_profit"], "position": 0}


def test_the_same_settings_are_the_same_run(client, folder):
    a = finish(client, strategy="model")
    written = (folder / a["run_id"] / "summary.json").stat().st_mtime_ns
    b = finish(client, strategy="model", gamma=experiment.GAMMA, qty=100)
    assert b["run_id"] == a["run_id"]
    assert (folder / a["run_id"] / "summary.json").stat().st_mtime_ns == written
    assert a["run_id"].startswith("TEST-model-queue-0us-")
    ids = {finish(client, **c)["run_id"] for c in ({}, {"qty": 50}, {"latency_us": 1})}
    assert len(ids) == 3


def test_fills_in_a_period(client):
    run_id = finish(client)["run_id"]
    whole = client.get(f"/backtests/{run_id}/fills").json()
    parts = [
        client.get(f"/backtests/{run_id}/fills", params={"from": a, "to": b}).json()
        for a, b in (("9:30", "11:00"), ("11:00", "16:00"))
    ]
    assert sum(p["fills"] for p in parts) == whole["fills"]
    assert all(p["fills"] > 0 for p in parts)
    assert all("11:00:00" <= row["time"] < "16:00:00" for row in parts[1]["rows"])
    assert whole["rows_shown"] == len(whole["rows"]) == min(whole["fills"], 200)
    assert client.get(f"/backtests/{run_id}/fills", params={"from": "25:00"}).status_code == 422


def test_pnl_resolution(client):
    run_id = finish(client)["run_id"]
    rows = client.get(f"/backtests/{run_id}/pnl", params={"resolution": 3600}).json()["rows"]
    assert [r["time"][:5] for r in rows] == [
        "09:30", "10:30", "11:30", "12:30", "13:30", "14:30", "15:30", "16:00"
    ]  # fmt: skip
    assert client.get(f"/backtests/{run_id}/pnl", params={"resolution": 60}).status_code == 422


def test_comparison_subtracts_the_first(client):
    a, b = finish(client, fill_model="queue"), finish(client, fill_model="naive")
    ids = [a["run_id"], b["run_id"]]
    result = client.get("/comparisons", params={"run_id": ids}).json()
    assert result["summaries"] == {ids[0]: a["summary"], ids[1]: b["summary"]}
    assert list(result["minus_first"]) == [ids[1]]
    difference = b["summary"]["net_profit"] - a["summary"]["net_profit"]
    assert difference != 0
    assert result["minus_first"][ids[1]]["net_profit"] == pytest.approx(difference, abs=1e-4)
    assert client.get("/comparisons", params={"run_id": ids[:1]}).status_code == 422


def test_what_does_not_exist(client):
    for path in ("", "/fills", "/pnl"):
        assert client.get(f"/backtests/TEST-best-queue-0us-000000{path}").status_code == 404
    assert client.get("/backtests/..%2F..%2Fsecret").status_code == 404
    failed = finish(client, symbol="NOPE")
    assert failed["status"] == "failed"
    assert "symbol not found" in failed["error"]
    assert client.get(f"/backtests/{failed['run_id']}/pnl").status_code == 409


@pytest.mark.parametrize(
    "bad",
    [
        {"symbol": "../x"},
        {"strategy": "magic"},
        {"latency_us": -1},
        {"gamma": 0.1},  # Not a setting of `best`.
        {"start": "9:30"},
    ],
)
def test_bad_settings_are_refused(client, bad):
    config = {"symbol": "TEST", "strategy": "best"} | bad
    assert client.post("/backtests", json=config).status_code == 422


def test_results_survive_a_restart(client, file, folder):
    run = finish(client, latency_us=33)
    interrupted = folder / "TEST-best-queue-9us-abcdef"
    interrupted.mkdir()
    (interrupted / "config.json").write_text(json.dumps({}))
    with TestClient(create_app(file, folder)) as later:
        assert later.get(f"/backtests/{run['run_id']}").json() == run
        assert later.get(f"/backtests/{interrupted.name}").json()["status"] == "interrupted"


def test_only_a_few_days_stay_in_memory(monkeypatch, file, tmp_path):
    loaded = []
    monkeypatch.setattr(lobsim, "Day", lambda path, symbol: loaded.append(symbol) or symbol)
    monkeypatch.setattr(lobsim, "mid_prices", lambda day: None)
    runs = api_runs.Runs(file, tmp_path)
    for symbol in ("A", "B", "C", "A", "D", "A", "B"):
        runs._day(symbol)
    assert loaded == ["A", "B", "C", "D", "B"]  # D pushed out B, the longest unused.


def test_experiments(client):
    names = client.get("/experiments").json()
    for name in names:
        table = client.get(f"/experiments/{name}").json()
        assert table["rows"], name
        assert table["description"] == names[name]
    row = client.get(
        "/experiments/maker_overstatement",
        params={"symbol": "MSFT", "strategy": "model", "latency_us": 50},
    ).json()["rows"]
    assert [r["overstated_by"] for r in row] == [701.68]
    assert client.get("/experiments/nothing").status_code == 404
    wrong = client.get("/experiments/maker_runs", params={"signal": "oracle"})
    assert wrong.status_code == 422
