"""Starts backtests in the background and keeps their results as files.

One folder per run: config.json, then summary.json, fills.parquet and pnl.parquet. The id is
made from the settings, so the same request always means the same run.
"""

import hashlib
import json
import math
import threading
from collections import OrderedDict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Literal

import pandas as pd
from pydantic import BaseModel, ConfigDict, Field, model_validator

import lobsim
from lobsim import MICROSECOND, PRICE_SCALE, Config
from research import experiment, metrics

MAX_DAYS_IN_MEMORY = 3  # One stock's day takes up to a few hundred MB.


class RunConfig(BaseModel):
    """What to run. The names are those of the Milestone 6 experiment."""

    model_config = ConfigDict(extra="forbid", frozen=True)

    symbol: str = Field(pattern=r"^[A-Z]{1,5}$")
    strategy: Literal["best", "model"]
    fill_model: Literal["naive", "queue"] = "queue"
    latency_us: int = Field(default=0, ge=0, le=1_000_000, description="Each way.")
    qty: int = Field(default=100, ge=1, le=10_000)
    max_position: int = Field(default=500, ge=1, le=100_000)
    requote_ticks: int = Field(default=1, ge=1, le=100)
    gamma: float | None = Field(default=None, gt=0, le=1, description="Only for `model`.")

    @model_validator(mode="after")
    def _gamma_belongs_to_the_model(self):
        if self.strategy == "best" and self.gamma is not None:
            raise ValueError("gamma is a setting of the strategy `model` only")
        return self

    def run_id(self) -> str:
        settings = json.dumps(self.settings(), sort_keys=True)
        short = hashlib.sha256(settings.encode()).hexdigest()[:6]
        return f"{self.symbol}-{self.strategy}-{self.fill_model}-{self.latency_us}us-{short}"

    def settings(self) -> dict:
        """With the default filled in, so that leaving it out gives the same id."""
        settings = self.model_dump()
        if self.strategy == "model" and self.gamma is None:
            settings["gamma"] = experiment.GAMMA
        return settings

    def make_strategy(self) -> lobsim.Strategy:
        settings = self.settings()
        common = {name: settings[name] for name in ("qty", "max_position", "requote_ticks")}
        if self.strategy == "best":
            return lobsim.CppQuoteBest(experiment.START, experiment.END, **common)
        return lobsim.CppAvellanedaStoikov(
            experiment.START, experiment.END, gamma=settings["gamma"], **common
        )


class Runs:
    def __init__(self, data_file: Path, folder: Path, workers: int = 2):
        self.data_file, self.folder = data_file, folder
        self._pool = ThreadPoolExecutor(workers)  # The engine doesn't hold the GIL.
        self._lock = threading.Lock()
        self._status: dict[str, str] = {}
        self._days: OrderedDict[str, tuple] = OrderedDict()
        self._loading = threading.Lock()

    def close(self) -> None:
        self._pool.shutdown(cancel_futures=True)

    def start(self, config: RunConfig) -> str:
        """Returns at once. Does nothing if this run is done or on its way."""
        run_id = config.run_id()
        with self._lock:
            if self._status_of(run_id) in ("queued", "running", "done"):
                return run_id
            path = self.folder / run_id
            path.mkdir(parents=True, exist_ok=True)
            (path / "error.txt").unlink(missing_ok=True)
            _write_json(path / "config.json", config.settings())
            self._status[run_id] = "queued"
        self._pool.submit(self._work, run_id, config)
        return run_id

    def status(self, run_id: str) -> str:
        """queued, running, done, failed, or interrupted if the program ended before it did.
        KeyError if there is no such run."""
        with self._lock:
            status = self._status_of(run_id)
        if status is None:
            raise KeyError(run_id)
        return status

    def _status_of(self, run_id: str) -> str | None:
        path = self.folder / run_id
        if run_id in self._status:
            return self._status[run_id]
        if not (path / "config.json").exists():
            return None
        if (path / "summary.json").exists():
            return "done"
        return "failed" if (path / "error.txt").exists() else "interrupted"

    def config(self, run_id: str) -> dict:
        return json.loads((self.folder / run_id / "config.json").read_text())

    def summary(self, run_id: str) -> dict:
        return json.loads((self.folder / run_id / "summary.json").read_text())

    def error(self, run_id: str) -> str:
        return (self.folder / run_id / "error.txt").read_text()

    def table(self, run_id: str, name: Literal["fills", "pnl"]) -> pd.DataFrame:
        return pd.read_parquet(self.folder / run_id / f"{name}.parquet")

    def _work(self, run_id: str, config: RunConfig) -> None:
        self._set(run_id, "running")
        path = self.folder / run_id
        try:
            day, mids = self._day(config.symbol)
            latency = config.latency_us * MICROSECOND
            result = lobsim.run(
                day,
                config.make_strategy(),
                Config(
                    fill_model=experiment.MODELS[config.fill_model],
                    data_latency_ns=latency,
                    order_latency_ns=latency,
                    response_latency_ns=latency,
                ),
            )
            result.fills.to_parquet(path / "fills.parquet", index=False)
            result.pnl.to_parquet(path / "pnl.parquet", index=False)
            # Last, because it is what says that the run is complete.
            _write_json(path / "summary.json", summarize(result, mids))
            self._set(run_id, "done")
        except Exception as error:  # Whatever it was, the caller has to hear about it.
            (path / "error.txt").write_text(str(error))
            self._set(run_id, "failed")

    def _set(self, run_id: str, status: str) -> None:
        with self._lock:
            self._status[run_id] = status

    def _day(self, symbol: str) -> tuple:
        """The day and its mid prices. The least recently used one makes room."""
        with self._loading:
            if symbol not in self._days:
                day = lobsim.Day(self.data_file, symbol)
                self._days[symbol] = (day, lobsim.mid_prices(day))
                if len(self._days) > MAX_DAYS_IN_MEMORY:
                    self._days.popitem(last=False)
            self._days.move_to_end(symbol)
            return self._days[symbol]


def summarize(result: lobsim.Result, mids: pd.DataFrame) -> dict[str, float | None]:
    """Dollars, unless the name says otherwise. None where a number can't be calculated."""
    s = metrics.summary(result)
    shares = s["shares_traded"]
    curve = metrics.mark_outs(
        result.fills, mids, metrics.session(result)[1], experiment.CURVE_NS
    )["maker"]  # fmt: skip
    numbers = {
        "net_profit": s["net_profit"],
        "gross_profit_before_fees": s["gross_profit"],
        "fees_paid": s["fees"],
        "cents_per_share": 100 * s["net_profit"] / shares if shares else math.nan,
        "trades": s["trades"],
        "shares_traded": shares,
        "fill_rate_percent": 100 * s["fill_rate"],
        "maker_share_percent": 100 * s["maker_share"],
        "taker_share_percent": 100 * (1 - s["maker_share"]),
        "max_drawdown": s["max_drawdown"],
        "largest_inventory_shares": s["inventory_largest"],
    }
    numbers |= {f"mark_out_cents_after_{seconds:g}s": cents for seconds, cents in curve.items()}
    return {name: rounded(value) for name, value in numbers.items()}


def rounded(value, digits: int = 4):
    if isinstance(value, float):
        return round(value, digits) if math.isfinite(value) else None
    return value


def dollars(units) -> float:
    return round(float(units) / PRICE_SCALE, 4)


def _write_json(path: Path, content: dict) -> None:
    # Under another name first, so that nobody reads half a file.
    part = path.with_suffix(".part")
    part.write_text(json.dumps(content, indent=2))
    part.replace(path)
