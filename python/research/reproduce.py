"""Reproduces the numbers in README.md, RESULTS.md and FINDINGS.md from the raw ITCH file.

make reproduce          everything, about 20 minutes
make reproduce-exact    only the results that must be identical, about 2 minutes

Counts and backtests are exact. Each line of the documents' tables is made again from new
results and looked up in the document, so a wrong line in a document is found too. Speeds are
different every time. They are printed beside the recorded ones, for a person to judge.
"""

import argparse
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path

import pandas as pd

import lobsim
from lobsim import MICROSECOND, MILLISECOND, PRICE_SCALE, SECOND, CancelRule, Config, FillModel

from . import metrics
from .backtest import END, START

ROOT = Path(__file__).resolve().parents[2]
RECORDED = Path(__file__).resolve().parent / "results"
README, RESULTS, FINDINGS = "README.md", "RESULTS.md", "python/research/FINDINGS.md"
TOOLS = ROOT / "build/release/tools"
STOCKS = ("AAPL", "INTC", "BAC", "SIRI")

NOT_REPRODUCED = """\
- The speeds of Milestone 3's intermediate versions ("One change at a time"). They were never
  committed one by one. First and last version are measured.
- The assistant's 20 questions. They need API keys, and a language model answers differently
  each time: `make assistant-eval`.
- Two one-off analyses: the slowest auction to clear (1.2 ms), and the 8 AAPL messages
  within 50 us of a decision.
- The 100,000 random sequences are a test: `make test`."""

Line = tuple[str, str]  # A document, and text that must be in it.


def plain(text: str) -> str:
    """Without bold type, and with one kind of minus sign and space."""
    return re.sub(r"[ \t]+", " ", text.replace("**", "").replace("−", "-").replace("µ", "u"))


def missing(lines: list[Line], root: Path = ROOT) -> list[Line]:
    documents = {name: plain((root / name).read_text(encoding="utf-8")) for name, _ in lines}
    return [(name, line) for name, line in lines if plain(line) not in documents[name]]


def differences(new: Path, recorded: Path) -> list[str]:
    """Where two CSV files differ. The programs round them, so equal means equal."""
    a, b = pd.read_csv(new), pd.read_csv(recorded)
    if a.shape != b.shape or list(a.columns) != list(b.columns):
        return [f"{recorded.name}: {a.shape} instead of {b.shape}, or other columns"]
    changed = (a != b) & ~(a.isna() & b.isna())
    return [
        f"{recorded.name}, row {row}, {column}: {a.at[row, column]} instead of {b.at[row, column]}"
        for row, column in changed.stack()[lambda s: s].index
    ]


def row(*cells) -> str:
    # No last bar: some rows have a remark after the last number.
    return "| " + " | ".join(str(cell) for cell in cells)


def number(value: float, digits: int = 0, plus: str = "") -> str:
    """Rounds halves up, as people do. Python's own formatting makes 0.5 a 0."""
    exact_value = Decimal(str(float(value)))
    rounded = exact_value.quantize(Decimal(1).scaleb(-digits), rounding=ROUND_HALF_UP)
    return f"{rounded:{plus},}"


def percent(value: float, digits: int = 0) -> str:
    return f"{number(Decimal(str(float(value))) * 100, digits)}%"


def dollars(amount: float, digits: int = 2) -> str:
    return f"{'-' if amount < 0 else ''}${number(abs(amount), digits)}"


# --- The replay -------------------------------------------------------------------------


def counts(output: str) -> dict[str, int]:
    """`Some label      123` on each line, as the tools print them."""
    found = re.findall(r"^(\S.*?) {2,}(\d+)$", output, re.MULTILINE)
    return {label: int(count) for label, count in found}


def replay_lines(stats: str, replay: str) -> list[Line]:
    s, r = counts(stats), counts(replay)
    messages, executions = r["Messages"], r["Executions checked"]
    book = replay.split("AAPL at 12:00")[1].split("\n\n")[0].splitlines()[2:5]
    return [
        (RESULTS, f"{s['Messages counted']:,} messages"),
        (README, f"| Messages replayed | {messages:,}, across {s['Symbols']:,} stocks |"),
        (README, f"{r['Failed executions']} of {executions:,}"),
        (RESULTS, f"or a bad price | {r['Failed executions']} of {executions:,} |"),
        (RESULTS, f"adds the book refused | {r['Failed updates']} |"),
        (RESULTS, f"during normal trading | {r['Crossed books']} |"),
        (RESULTS, f"in {r['Full book checks']:,} full checks | {r['Corrupt books']} |"),
        (RESULTS, f"at the end of the day | {r['Orders left at the end']} |"),
        (RESULTS, f"crossed after {r['Crossed while halted']:,} messages"),
        (RESULTS, f"{r['Executions out of turn']:,} executions"),
        (RESULTS, f"{r['Executions past the price']:,} of the {s['C  execute, with price']:,} `C`"),
        *((README, line.strip()) for line in book),
    ]


# --- The simple strategies ----------------------------------------------------------------


def delayed(latency_ns: int, **options) -> Config:
    return Config(
        data_latency_ns=latency_ns,
        order_latency_ns=latency_ns,
        response_latency_ns=latency_ns,
        **options,
    )


def join_lines(day: lobsim.Day) -> list[Line]:
    """`join` with every fill model."""
    results = {
        name: lobsim.run(
            day,
            lobsim.CppJoinBestBid(START, END, 10 * SECOND, 5 * SECOND, 100),
            Config(fill_model=model, cancel_rule=rule),
        )
        for name, model, rule in (
            ("naive", FillModel.NAIVE, CancelRule.EXACT),
            ("none", FillModel.QUEUE_AWARE, CancelRule.NONE_AHEAD),
            ("exact", FillModel.QUEUE_AWARE, CancelRule.EXACT),
            ("proportional", FillModel.QUEUE_AWARE, CancelRule.PROPORTIONAL),
            ("all", FillModel.QUEUE_AWARE, CancelRule.ALL_AHEAD),
        )
    }
    bids = {name: r.orders[r.orders["limit"].notna()] for name, r in results.items()}
    filled = {name: float((b["filled"] == b["qty"]).mean()) for name, b in bids.items()}
    cents = {
        name: 100 * r.profit / PRICE_SCALE / bids[name]["filled"].sum()
        for name, r in results.items()
    }
    ahead = number(bids["exact"]["ahead_at_entry"].median())
    naive, exact = percent(filled["naive"], 1), percent(filled["exact"], 1)
    ratio = filled["naive"] / filled["exact"]
    many = f"{number(ratio)}x" if ratio >= 10 else f"{number(ratio, 2)}x"
    unit = " cents" if day.symbol == "AAPL" else ""  # Named in the table's first row only.
    lines = [
        (README, row(day.symbol, ahead, naive, exact)),
        (RESULTS, row(day.symbol, ahead, naive, exact, many)),
        (
            RESULTS,
            row(day.symbol, *(f"{number(cents[name], 2)}{unit}" for name in ("naive", "exact"))),
        ),
    ]
    if day.symbol == "SIRI":
        return lines  # Too few fills for the other tables.
    rules = ("none", "exact", "proportional", "all")
    lines.append((RESULTS, row(day.symbol, *(percent(filled[name], 1) for name in rules))))
    mids = lobsim.mid_prices(day)
    for name, label in (("naive", "naive"), ("exact", "queue-aware")):
        result = results[name]
        horizons = (0, 10 * MILLISECOND, SECOND, 10 * SECOND)
        curve = metrics.mark_outs(result.fills, mids, metrics.session(result)[1], horizons)
        cells = (number(cents, 2, "+") for cents in curve["maker"])
        lines.append((RESULTS, row(day.symbol, label, *cells)))
    return lines


def follow_lines(day: lobsim.Day) -> list[Line]:
    """`follow` with three delays."""
    results = [
        lobsim.run(day, lobsim.CppFollowBid(START, END, 100), delayed(us * MICROSECOND))
        for us in (0, 50, 1000)
    ]
    profits = [r.profit / PRICE_SCALE for r in results]
    rates = " / ".join(percent(metrics.fill_rate(r.orders), 1) for r in results)
    lines = [(RESULTS, row(day.symbol, *(dollars(p) for p in profits), rates))]
    if day.symbol == "AAPL":
        lost = [dollars(-p, 0) for p in profits]
        text = f"loses {lost[0]} with no delay, {lost[1]} at 50 us and {lost[2]} at 1 ms"
        lines.append((README, text))
    return lines


def tool_lines(cross: str, late: str, on_time: str) -> list[Line]:
    """AAPL with the C++ program `backtest`."""

    def profit(output: str, model: str) -> float:
        return float(re.search(rf"^{model} .*?(-?\d+\.\d{{4}})", output, re.MULTILINE)[1])

    naive, queue = profit(cross, "naive"), profit(cross, "queue, exact")
    return [
        (RESULTS, f"{dollars(naive)} / {dollars(queue)}"),
        (RESULTS, f"Walking the book costs {dollars(naive - queue)}"),
        (
            RESULTS,
            f"{dollars(profit(late, 'queue, exact'))} against "
            f"{dollars(profit(on_time, 'queue, exact'))}",
        ),
    ]


# --- The market maker ---------------------------------------------------------------------


def experiment_lines(runs: pd.DataFrame, gaps: pd.DataFrame, others: pd.DataFrame) -> list[Line]:
    gap = gaps.set_index(["symbol", "strategy", "latency_us"])
    names = {"best": "best price", "model": "model"}
    lines = []
    for symbol, strategy, latency in (
        ("AAPL", "best", 0), ("AAPL", "model", 0), ("MSFT", "best", 0), ("MSFT", "model", 0),
        ("MSFT", "model", 10), ("INTC", "best", 0), ("INTC", "model", 0), ("INTC", "model", 10),
        ("INTC", "model", 200), ("BAC", "model", 0), ("SIRI", "model", 0),
    ):  # fmt: skip
        g = gap.loc[(symbol, strategy, latency)]
        delay = f"{latency} us" if latency else "0"
        difference = f"{number(g['overstated_by'], 2, '+')} ± {number(g['standard_error'])} |"
        money = (number(g["naive"], 2, "+"), number(g["queue"], 2, "+"))
        lines.append((RESULTS, row(symbol, names[strategy], delay, *money, difference)))
    for symbol in ("MSFT", "INTC"):
        g = gap.loc[(symbol, "model", 0)]
        text = row(
            symbol, f"+{dollars(g['naive'], 0)}", dollars(g["queue"], 0),
            f"${number(g['overstated_by'])} ± {number(g['standard_error'])} |",
        )  # fmt: skip
        lines += [(README, text), (FINDINGS, text)]
        for strategy, name in (("best", "baseline"), ("model", "model")):
            at_10, now, late = (gap.loc[(symbol, strategy, us)] for us in (10, 0, 200))
            costs = (dollars(at_10["overstated_by"], 0), dollars(now["queue"] - late["queue"], 0))
            lines.append((FINDINGS, row(f"{symbol}, {name}", *costs)))

    # The two fill models of the same run are neighbours.
    naive, queue = (
        runs[runs["fill_model"] == model].reset_index(drop=True) for model in ("naive", "queue")
    )
    better = naive["cents_per_share"] > queue["cents_per_share"]
    for column in ("mark_out_0s", "mark_out_0.01s", "mark_out_1s"):
        better &= naive[column] > queue[column]
    lines.append((RESULTS, f"naive looks better in {better.sum()} of {len(better)} pairs"))
    others = others.reset_index(drop=True)
    losses = (others["queue"] < 0).sum()
    lines.append((RESULTS, f"queue-aware loses in {losses} of {len(others)}"))
    rest = others[others["symbol"] != "AAPL"]
    over = (rest["overstated_by"] > 0).sum()
    lines.append((RESULTS, f"naive overstates in {over} of {len(rest)}"))
    return lines


# --- The signal ---------------------------------------------------------------------------


def signal_lines(scores: pd.DataFrame, trades: pd.DataFrame, leaks: pd.DataFrame) -> list[Line]:
    score = scores.set_index(["symbol", "model"])
    trade = trades.set_index(["symbol", "strength", "signal"])
    leak = leaks.set_index(["symbol", "how"])
    models, signals = ("baseline", "logistic", "lightgbm"), ("none", "logistic", "lightgbm")
    lines = []
    for symbol in scores["symbol"].unique():
        s = {model: score.loc[(symbol, model)] for model in models}
        gains = [
            " ± ".join(number(s[model][f"{what}_{other}"], 4) for what in ("better_than", "error"))
            for model, other in (("logistic", "baseline"), ("lightgbm", "logistic"))
        ]
        losses = [number(s[model]["log_loss"], 4) for model in models]
        lines.append((RESULTS, row(symbol, *losses, *gains)))
        t = {name: trade.loc[(symbol, 1.0, name)] for name in (*signals, "oracle")}
        cells = [number(t["none"]["net_profit"], 2)]
        for name in ("logistic", "lightgbm"):
            cells += [
                number(t[name]["net_profit"], 2),
                f"{number(t[name]['gain'], 2, '+')} ± {number(t[name]['gain_error'])}",
            ]
        lines.append((RESULTS, row(symbol, *cells, number(t["oracle"]["net_profit"], 2, "+"))))
        short = [
            f"{number(t[n]['gain'], 0, '+')} ± {number(t[n]['gain_error'])}" for n in signals[1:]
        ]
        cells = (
            dollars(t["none"]["net_profit"], 0),
            *short,
            number(t["oracle"]["gain"], 0, "+"),
        )
        lines.append((FINDINGS, row(symbol, *cells)))
        if symbol == "SIRI":
            continue  # 35 moves: the other tables leave it out or say so.
        right = [percent(s[model]["right_side_if_moved"], 1) for model in models[1:]]
        big = [percent(s[model]["right_side_if_big"], 1) for model in models[1:]]
        accuracy = [percent(s[model]["accuracy"], 1) for model in models]
        moves = number(s["baseline"]["big_moves"])
        lines.append((RESULTS, row(symbol, *accuracy, *right, moves, *big)))
        rates = " / ".join(percent(t[name]["fill_rate"], 1) for name in signals)
        marks = " / ".join(number(t[name]["mark_out_0.01s"], 2) for name in signals)
        lines.append((RESULTS, row(symbol, rates, marks)))
        losses = [number(s[model]["log_loss"], 3) for model in models]
        right = " / ".join(percent(s[model]["right_side_if_moved"]) for model in models[1:])
        lines.append((FINDINGS, row(symbol, percent(s["baseline"]["moved"], 1), *losses, right)))
    for symbol in ("MSFT", "AAPL"):
        kinds = [
            leak.loc[(symbol, how)] for how in ("honest", "random split", "feature that peeks")
        ]
        lines += [
            (FINDINGS, row(f"{symbol} log loss", *(number(k["log_loss"], 3) for k in kinds))),
            (
                FINDINGS,
                row(
                    f"{symbol} right direction",
                    *(percent(k["right_side_if_moved"]) for k in kinds),
                ),
            ),
        ]
    return lines


# --- Running everything -------------------------------------------------------------------


def output_of(*command) -> str:
    done = subprocess.run([str(part) for part in command], cwd=ROOT, capture_output=True, text=True)
    if done.returncode:
        raise SystemExit(f"{command} failed:\n{done.stdout[-2000:]}{done.stderr[-2000:]}")
    return done.stdout


def exact(file: Path, output: Path) -> list[str]:
    """Everything that must be identical. Returns what isn't."""

    def studies() -> None:  # One after the other: both keep five stocks' days in memory.
        output_of(sys.executable, "-m", "research.experiment", file, output / "experiment")
        output_of(sys.executable, "-m", "research.ml.study", file, output / "signal")

    with ThreadPoolExecutor(3) as pool:
        both = pool.submit(studies)
        stats = pool.submit(output_of, TOOLS / "itch_stats", file)
        replay = pool.submit(output_of, TOOLS / "replay", file)
        lines = []
        for stock in STOCKS:
            day = lobsim.Day(str(file), stock)
            lines += join_lines(day) + follow_lines(day)
        aapl = (TOOLS / "backtest", file, "AAPL")
        runs = [output_of(*aapl, *rest) for rest in (("cross",), ("join", 1000), ("join",))]
        lines += tool_lines(*runs) + replay_lines(stats.result(), replay.result())
        both.result()

    problems = []
    tables = {}
    folders = {output / "experiment": RECORDED, output / "signal": RECORDED / "signal"}
    for new, recorded in folders.items():
        for path in sorted(recorded.glob("*.csv")):
            tables[path.stem] = pd.read_csv(new / path.name)
            problems += differences(new / path.name, path)
    lines += experiment_lines(tables["runs"], tables["overstatement"], tables["robustness"])
    lines += signal_lines(tables["scores"], tables["trades"], tables["leaks"])
    wrong = missing(lines)
    print(f"{len(lines) - len(wrong)} of {len(lines)} document lines found again")
    print(f"{len(tables)} result files compared, {len(problems)} different values")
    return problems + [f"not in {name}: {line}" for name, line in wrong]


def speed(file: Path) -> list[tuple[str, str, str]]:
    """Name, recorded, now. One program at a time, so that none slows another down."""
    bench = output_of(TOOLS.parents[1] / "bench/bench/lobsim_bench",
                      "--benchmark_filter=ParseFullDay")  # fmt: skip

    def parse(name: str) -> str:
        rate = re.search(rf"{name}\S*_median .*items_per_second=([\d.]+)M/s", bench)[1]
        return f"{number(rate, 1)} M messages/s"

    def book(kind: str, what: str, pattern: str) -> tuple[str, ...]:
        return re.search(pattern, output_of(TOOLS / "book_bench", file, kind, what)).groups()

    rate = r"([\d.]+) M messages/s"
    delays = r"warm-up (\d+)\n.*mean (\d+)  p50 (\d+)  p99 (\d+)  p99.9 (\d+)"
    rows = [
        ("Parse only", "88.6 M messages/s", parse("InMemory")),
        ("Parse from disk", "16.1 M messages/s", parse("FromDisk")),
    ]
    fast = sorted(float(book("fast", "throughput", rate)[0]) for _ in range(3))
    rows.append(("Fast book, median of 3", "9.8 M messages/s", f"{fast[1]} M messages/s"))
    simple = book("map", "throughput", rate)[0]
    rows.append(("Simple book, 1 run", "1.54 M messages/s", f"{simple} M messages/s"))
    names = ("allocations after warm-up", "mean ns", "p50 ns", "p99 ns", "p99.9 ns")
    for kind, recorded in (
        ("fast", ("0", "103", "42", "834", "2,291")),
        ("map", ("315,147,829", "631", "500", "2,416", "4,041")),
    ):
        now = book(kind, "latency", delays)
        rows += [
            (f"{'Fast' if kind == 'fast' else 'Simple'} book, {name}", old, f"{int(new):,}")
            for name, old, new in zip(names, recorded, now, strict=True)
        ]
    for kind, recorded in (("fast", "52.6 s"), ("map", "209 s")):
        text = output_of(TOOLS / "replay", file, "AAPL", kind)
        taken = re.search(r"Replay time +([\d.]+) s", text)[1]
        rows.append((f"Replay with every check, {kind} book", recorded, f"{float(taken):.1f} s"))
    # Compares the languages too, and fails if their results differ.
    print(output_of(sys.executable, "-m", "research.speed", file, "AAPL", "--repeat", 7))
    return rows


def main() -> None:
    parser = argparse.ArgumentParser(description="Reproduce the numbers in the documents.")
    parser.add_argument("file", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--exact-only", action="store_true", help="leave out the speeds")
    args = parser.parse_args()
    file, output = args.file.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)

    problems = exact(file, output)
    for problem in problems:
        print(f"  {problem}")
    if not args.exact_only:
        print("\n| Speed | Recorded | Now |\n| --- | --- | --- |")
        for name, recorded, now in speed(file):
            print(f"| {name} | {recorded} | {now} |")
    print(f"\nNot reproduced here:\n{NOT_REPRODUCED}\n")
    print("FAILED: see the differences above" if problems else "OK: every exact result is the same")
    raise SystemExit(1 if problems else 0)


if __name__ == "__main__":
    main()
