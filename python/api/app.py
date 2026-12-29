"""The HTTP interface.

LOBSIM_DATA=data/12302019.NASDAQ_ITCH50 uvicorn --factory api.app:create_app --port 8000

Only POST /backtests changes anything: it starts a run. http://localhost:8000/docs lists all.
"""

import os
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Annotated, Literal

import numpy as np
from fastapi import FastAPI, HTTPException, Query
from pydantic import BaseModel

from lobsim import SECOND, at

from .experiments import EXPERIMENTS, rows
from .runs import RunConfig, Runs, dollars

MAX_ROWS = 200  # What a language model reads costs money and attention.
Clock = Annotated[str, Query(pattern=r"^\d{1,2}:\d{2}(:\d{2})?$", examples=["10:30"])]


class Started(BaseModel):
    run_id: str
    status: str


class RunStatus(BaseModel):
    run_id: str
    status: Literal["queued", "running", "done", "failed", "interrupted"]
    config: dict
    summary: dict[str, float | None] | None = None
    error: str | None = None


def create_app(data_file: Path | None = None, runs_folder: Path | None = None) -> FastAPI:
    data = data_file or Path(os.environ.get("LOBSIM_DATA", "data/12302019.NASDAQ_ITCH50"))
    runs = Runs(data, runs_folder or Path(os.environ.get("LOBSIM_RUNS", "out/runs")))

    @asynccontextmanager
    async def lifespan(_: FastAPI):
        yield
        runs.close()

    app = FastAPI(title="lobsim", description=__doc__, lifespan=lifespan)

    def finished(run_id: str) -> str:
        status = known(run_id)
        if status != "done":
            raise HTTPException(409, f"run {run_id} is {status}, so it has no results")
        return run_id

    def known(run_id: str) -> str:
        try:
            return runs.status(run_id)
        except KeyError:
            raise HTTPException(404, f"no such run: {run_id}") from None

    @app.post("/backtests", status_code=202)
    def start_backtest(config: RunConfig) -> Started:
        run_id = runs.start(config)
        return Started(run_id=run_id, status=runs.status(run_id))

    @app.get("/backtests/{run_id}")
    def get_backtest(run_id: str) -> RunStatus:
        status = known(run_id)
        return RunStatus(
            run_id=run_id,
            status=status,
            config=runs.config(run_id),
            summary=runs.summary(run_id) if status == "done" else None,
            error=runs.error(run_id) if status == "failed" else None,
        )

    @app.get("/backtests/{run_id}/fills")
    def get_fills(
        run_id: str,
        start: Annotated[Clock, Query(alias="from")] = "9:30",
        end: Annotated[Clock, Query(alias="to")] = "16:00",
    ) -> dict:
        """Totals of all fills from `from` up to, but not at, `to`, and the first of them."""
        fills = runs.table(finished(run_id), "fills")
        chosen = fills[(fills["time_ns"] >= _time(start)) & (fills["time_ns"] < _time(end))]
        bought = chosen["side"] == "buy"
        return {
            "run_id": run_id,
            "from": start,
            "to": end,
            "fills": len(chosen),
            "shares_bought": int(chosen.loc[bought, "qty"].sum()),
            "shares_sold": int(chosen.loc[~bought, "qty"].sum()),
            "shares_taken": int(chosen.loc[chosen["liquidity"] == "taker", "qty"].sum()),
            "rows_shown": min(len(chosen), MAX_ROWS),
            "rows": [
                {
                    "time": clock(fill.time_ns),
                    "side": fill.side,
                    "price": dollars(fill.price),
                    "qty": fill.qty,
                    "liquidity": fill.liquidity,
                    "reason": fill.reason,
                    "shares_ahead_at_entry": fill.ahead_at_entry,
                }
                for fill in chosen.head(MAX_ROWS).itertuples()
            ],
        }

    @app.get("/backtests/{run_id}/pnl")
    def get_pnl(run_id: str, resolution: Annotated[int, Query(ge=60, le=23_400)] = 1800) -> dict:
        """Profit after fees and shares held every `resolution` seconds, and at the close."""
        pnl = runs.table(finished(run_id), "pnl")
        time = pnl["time_ns"].to_numpy()
        grid = np.append(np.arange(time[0], time[-1], resolution * SECOND), time[-1])
        if len(grid) > MAX_ROWS:
            raise HTTPException(422, f"more than {MAX_ROWS} rows: use a larger resolution")
        latest = np.searchsorted(time, grid, side="right") - 1
        return {
            "run_id": run_id,
            "resolution_seconds": resolution,
            "rows": [
                {
                    "time": clock(moment),
                    "net_profit": dollars(pnl["profit"].iloc[i]),
                    "position": int(pnl["position"].iloc[i]),
                }
                for moment, i in zip(grid, latest, strict=True)
            ],
        }

    @app.get("/comparisons")
    def compare(run_id: Annotated[list[str], Query(min_length=2, max_length=8)]) -> dict:
        """The summaries side by side, and each run's difference from the first one."""
        summaries = {i: runs.summary(finished(i)) for i in run_id}
        first = summaries[run_id[0]]
        return {
            "configs": {i: runs.config(i) for i in run_id},
            "summaries": summaries,
            "minus_first": {
                i: {
                    name: None if value is None or first[name] is None
                    else round(value - first[name], 4)
                    for name, value in summary.items()
                }
                for i, summary in summaries.items()
                if i != run_id[0]
            },
        }  # fmt: skip

    @app.get("/experiments")
    def list_experiments() -> dict[str, str]:
        return {name: description for name, (_, description) in EXPERIMENTS.items()}

    @app.get("/experiments/{name}")
    def get_experiment(
        name: str,
        symbol: str | None = None,
        strategy: str | None = None,
        fill_model: str | None = None,
        latency_us: int | None = None,
        model: str | None = None,
        signal: str | None = None,
        strength: float | None = None,
    ) -> dict:
        """One table. The other parameters keep only the rows with that value."""
        if name not in EXPERIMENTS:
            raise HTTPException(404, f"no such experiment. There are: {', '.join(EXPERIMENTS)}")
        given = {
            "symbol": symbol, "strategy": strategy, "fill_model": fill_model,
            "latency_us": latency_us, "model": model, "signal": signal, "strength": strength,
        }  # fmt: skip
        try:
            found = rows(name, {k: v for k, v in given.items() if v is not None})
        except KeyError as error:
            raise HTTPException(422, f"{name} has no column {error}") from None
        return {"name": name, "description": EXPERIMENTS[name][1], "rows": found}

    return app


def _time(text: str) -> int:
    try:
        return at(text)
    except ValueError as error:
        raise HTTPException(422, str(error)) from None


def clock(ns: int) -> str:
    seconds, rest = divmod(int(ns), SECOND)
    return f"{seconds // 3600:02}:{seconds // 60 % 60:02}:{seconds % 60:02}.{rest // 1000:06}"
