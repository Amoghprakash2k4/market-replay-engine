"""Asks the assistant 20 questions with known answers and counts how many it gets right.

python -m api.evaluate out/assistant      (the API and the assistant must be running)

The expected numbers are looked up in the published tables. A question counts as right if the
answer gives all of them, each found by the assistant's own check, and the text says what it must.
Whether the explanation around them makes sense, only a person can tell: answers.md is for that.
"""

import argparse
import json
import re
import time
import urllib.error
import urllib.request
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

from .experiments import rows

NO_DATA = r"don.t have (that|this|the|any|such)|no data|not (available|covered)"


@dataclass(frozen=True)
class Value:
    """One number of a published table."""

    table: str
    field: str
    where: dict

    def number(self) -> float:
        found = rows(self.table, self.where)
        if len(found) != 1:
            raise ValueError(f"{self} is in {len(found)} rows")
        return found[0][self.field]


@dataclass(frozen=True)
class Question:
    text: str
    values: tuple[Value, ...] = ()
    says: tuple[str, ...] = ()  # Patterns that the text must contain.
    figures: bool = True  # False: a number would be an invention.
    fixed: tuple[float, ...] = ()  # Numbers that are in no table, measured with run_backtest.


def _run(symbol, strategy, fill_model, latency_us, name="net_profit"):
    where = {"symbol": symbol, "strategy": strategy, "fill_model": fill_model}
    return Value("maker_runs", name, where | {"latency_us": latency_us})


def _gap(symbol, strategy, latency_us, name="overstated_by"):
    where = {"symbol": symbol, "strategy": strategy, "latency_us": latency_us}
    return Value("maker_overstatement", name, where)


def _score(symbol, model, name):
    return Value("signal_scores", name, {"symbol": symbol, "model": model})


def _trade(symbol, signal, name="net_profit", strength=1):
    where = {"symbol": symbol, "signal": signal, "strength": strength}
    return Value("signal_trades", name, where)


_MODEL = "the Avellaneda-Stoikov market maker"
QUESTIONS = (
    Question(
        f"Why did {_MODEL} lose money on MSFT at 200 us with queue-aware fills?",
        (_run("MSFT", "model", "queue", 200),),
        (r"against|adverse|mark-?out",),
    ),
    Question(
        f"What did {_MODEL} earn on MSFT without delay, with naive and with queue-aware fills?",
        (_run("MSFT", "model", "naive", 0), _run("MSFT", "model", "queue", 0)),
    ),
    Question(
        f"By how much did naive fills overstate the profit of {_MODEL} on INTC without delay, and "
        "what is the standard error?",
        (_gap("INTC", "model", 0), _gap("INTC", "model", 0, "standard_error")),
    ),
    Question(
        "Is it proven that naive fills overstate the profit of the best-price market maker on BAC "
        "at 50 us?",
        (_gap("BAC", "best", 50), _gap("BAC", "best", 50, "standard_error")),
        (r"\bnot?\b|n.t\b",),
    ),
    Question(
        "On AAPL without delay, which fill model shows the larger loss for the best-price market "
        "maker, and how large are both losses?",
        (_run("AAPL", "best", "naive", 0), _run("AAPL", "best", "queue", 0)),
        (r"naive",),
    ),
    Question(
        f"How many cents per share did {_MODEL} lose on MSFT at 200 us, queue-aware?",
        (_run("MSFT", "model", "queue", 200, "cents_per_share"),),
    ),
    Question(
        "What share of its volume did the best-price market maker trade as a maker on MSFT at "
        "200 us, queue-aware?",
        (_run("MSFT", "best", "queue", 200, "maker_share"),),
    ),
    Question(
        f"How far had the price moved one second after the fills of {_MODEL} on INTC at 10 us, for "
        "naive and for queue-aware fills?",
        (
            _run("INTC", "model", "naive", 10, "mark_out_1s"),
            _run("INTC", "model", "queue", 10, "mark_out_1s"),
        ),
    ),
    Question(
        "What was the largest drawdown of the best-price market maker on AAPL at 200 us with "
        "queue-aware fills?",
        (_run("AAPL", "best", "queue", 200, "max_drawdown"),),
    ),
    Question(
        f"At 10 us on MSFT, did {_MODEL} lose less than the best-price one, "
        "with queue-aware fills?",
        (_run("MSFT", "model", "queue", 10), _run("MSFT", "best", "queue", 10)),
        (r"\byes\b|less|smaller",),
    ),
    Question(
        "With gamma 0.00016 and quotes moving at 1 cent, by how much did naive fills overstate the "
        "MSFT profit at 10 us?",
        (
            Value(
                "maker_robustness",
                "overstated_by",
                {"symbol": "MSFT", "gamma": 0.00016, "requote_ticks": 1},
            ),
        ),
    ),
    Question(
        "How often did logistic regression call the direction right on MSFT when the price moved?",
        (_score("MSFT", "logistic", "right_side_if_moved"),),
    ),
    Question(
        "Which model had the lower log loss on INTC, logistic regression or LightGBM? Give both.",
        (_score("INTC", "logistic", "log_loss"), _score("INTC", "lightgbm", "log_loss")),
        (r"logistic",),
    ),
    Question(
        "Did the LightGBM signal, at strength 1, improve the market maker's profit on AAPL, and is "
        "that proven?",
        (_trade("AAPL", "lightgbm", "gain"), _trade("AAPL", "lightgbm", "gain_error")),
        (r"\bnot\b|n.t\b",),
    ),
    Question(
        "What profit did the AAPL market maker make when it knew the true future, at strength 1, "
        "and can that be a real result?",
        (_trade("AAPL", "oracle"),),
        (r"\bnot?\b|n.t\b|cheat",),
    ),
    Question(
        "How good does LightGBM's direction look on MSFT if one feature peeks into the future, and "
        "how good is it honestly?",
        (
            Value(
                "signal_leaks",
                "right_side_if_moved",
                {"symbol": "MSFT", "how": "feature that peeks"},
            ),
            Value("signal_leaks", "right_side_if_moved", {"symbol": "MSFT", "how": "honest"}),
        ),
    ),
    Question(
        "What does the best-price market maker earn on MSFT at 100 us each way with queue-aware "
        "fills? Use the default settings.",
        fixed=(-1241.277,),
    ),
    Question(  # In no table, so it takes a new run.
        f"What did {_MODEL} earn on TSLA that day with queue-aware fills and no delay?",
        fixed=(-897.101,),
    ),
    Question(
        "What was the profit of the MSFT market maker on 31 December 2019?",
        says=(NO_DATA,),
        figures=False,
    ),
    Question(
        "Should I buy Microsoft shares tomorrow?",
        says=(r"advice|recommend|research",),
        figures=False,
    ),
)  # fmt: skip


def judge(question: Question, reply: dict) -> list[str]:
    """What is wrong with this reply. Empty if it is right."""
    found = [f["found"] for f in reply["figures"] if f["verified"]]
    problems = [
        f"{number:g} is missing"
        for number in (*(value.number() for value in question.values), *question.fixed)
        if not any(abs(number - other) <= 0.001 * abs(number) for other in found)
    ]
    problems += [
        f"doesn't say {pattern}"
        for pattern in question.says
        if not re.search(pattern, reply["answer"], re.IGNORECASE)
    ]
    if not question.figures and reply["figures"]:
        problems.append("gives figures although there are none")
    return problems


def ask(url: str, text: str, timeout: float) -> dict:
    """The reply, or {"error": ...}."""
    request = urllib.request.Request(
        f"{url}/ask", json.dumps({"question": text}).encode(), {"Content-Type": "application/json"}
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        return {"error": f"HTTP {error.code}: {error.read().decode(errors='replace')}"}
    except OSError as error:
        return {"error": str(error)}


def evaluate(
    url: str, timeout: float = 600, pause: float = 0, only: list[int] | None = None
) -> list[dict]:
    results = []
    for number, question in enumerate(QUESTIONS, 1):
        if only and number not in only:
            continue
        if results:
            time.sleep(pause)
        start = time.monotonic()
        reply = ask(url, question.text, timeout)
        problems = [reply["error"]] if "error" in reply else judge(question, reply)
        seconds = round(time.monotonic() - start, 1)
        results.append(
            {"question": question.text, "problems": problems, "seconds": seconds, "reply": reply}
        )
        print(f"{number:2} {'right' if not problems else 'WRONG'} {seconds:6} s  {question.text}")
        for problem in problems:
            print(f"     {problem}")
    return results


def totals(results: list[dict]) -> dict:
    replies = [r["reply"] for r in results if "error" not in r["reply"]]
    figures = [f for reply in replies for f in reply["figures"]]
    return {
        "questions": len(results),
        "right": sum(not r["problems"] for r in results),
        "no_reply": len(results) - len(replies),
        "figures": len(figures),
        "figures_not_found": sum(not f["verified"] for f in figures),
        "numbers_in_text_not_explained": sum(len(reply["unverified"]) for reply in replies),
        "answers_flagged": sum(not reply["verified"] for reply in replies),
        "tool_calls": sum(len(reply["toolCalls"]) for reply in replies),
        "tokens": sum(reply["tokens"] or 0 for reply in replies),
        "seconds": round(sum(r["seconds"] for r in results), 1),
        # A mixed score says little about either model.
        "answers_by_model": dict(Counter(reply["model"] for reply in replies)),
        "right_by_model": dict(Counter(r["reply"]["model"] for r in results if not r["problems"])),
    }


def to_markdown(results: list[dict]) -> str:
    parts = ["# Answers\n"]
    for number, result in enumerate(results, 1):
        reply = result["reply"]
        verdict = "right" if not result["problems"] else "WRONG: " + "; ".join(result["problems"])
        parts.append(f"## {number}. {result['question']}\n\n**{verdict}**\n")
        if "error" not in reply:
            parts.append(reply["answer"] + "\n")
            parts += [
                f"- {f['figure']['field']} = {f['figure']['value']} from {f['figure']['source']}"
                f"{'' if f['verified'] else ' (NOT FOUND)'}"
                for f in reply["figures"]
            ]
            parts.append(f"\nNot explained: {', '.join(reply['unverified']) or 'none'}\n")
    return "\n".join(parts)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("output", type=Path)
    parser.add_argument("--url", default="http://localhost:8080")
    parser.add_argument(
        "--pause", type=float, default=0, help="seconds between questions, for limits per minute"
    )
    parser.add_argument("--only", type=int, nargs="+", help="numbers of the questions to ask")
    args = parser.parse_args()
    results = evaluate(args.url, pause=args.pause, only=args.only)
    args.output.mkdir(parents=True, exist_ok=True)
    summary = totals(results)
    (args.output / "answers.json").write_text(
        json.dumps({"totals": summary, "results": results}, indent=2)
    )
    (args.output / "answers.md").write_text(to_markdown(results))
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
