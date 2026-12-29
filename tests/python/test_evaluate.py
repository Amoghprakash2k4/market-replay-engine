import json
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

import pytest

from api import evaluate
from api.evaluate import NO_DATA, QUESTIONS, Question, Value, judge

ROW = {"symbol": "MSFT", "strategy": "model", "fill_model": "queue", "latency_us": 200}
LOSS = Question("?", (Value("maker_runs", "net_profit", ROW),), ("against",))


def reply(*found, answer="It moved against us", verified=True):
    figures = [
        {"figure": {"field": "f", "value": v, "source": "s"}, "found": v, "verified": verified}
        for v in found
    ]
    return {
        "answer": answer, "verified": verified, "figures": figures, "unverified": [],
        "toolCalls": ["t"], "model": "m", "tokens": 5,
    }  # fmt: skip


def test_twenty_questions_whose_answers_exist():
    assert len(QUESTIONS) == 20
    assert len({q.text for q in QUESTIONS}) == 20
    for question in QUESTIONS:
        for value in question.values:
            assert isinstance(value.number(), float), value
        # Nothing could be wrong with an answer to a question that expects nothing.
        assert question.values or question.fixed or question.says


def test_expected_numbers_are_those_of_the_findings():
    numbers = [[round(v.number(), 4) for v in q.values] for q in QUESTIONS]
    assert numbers[0] == [-1010.438]
    assert numbers[1] == [485.4, -231.812]
    assert numbers[2] == [643.73, 101.51]
    assert numbers[13] == [224.785, 147.5596]
    assert numbers[15] == [0.9798, 0.7428]


def test_a_right_answer():
    assert judge(LOSS, reply(-1010.438)) == []
    assert judge(LOSS, reply(5.0, -1010.44)) == []


@pytest.mark.parametrize(
    "wrong",
    [
        reply(),
        reply(1010.438),  # A profit.
        reply(-1012.0),
        reply(-1010.438, verified=False),
        reply(-1010.438, answer="It just did"),
    ],
)
def test_wrong_answers(wrong):
    assert len(judge(LOSS, wrong)) == 1


def test_a_question_without_an_answer():
    question = Question("?", says=(NO_DATA,), figures=False)
    assert judge(question, reply(answer="I don't have that data")) == []
    assert judge(question, reply(answer="I don’t have that data.")) == []
    assert judge(question, reply(-5.0, answer="I don't have that data")) != []
    assert judge(question, reply(answer="It lost a little")) != []


def test_a_table_value_must_be_one_row():
    unclear = {name: value for name, value in ROW.items() if name != "strategy"}
    with pytest.raises(ValueError, match="2 rows"):
        Value("maker_runs", "net_profit", unclear).number()


def test_the_whole_evaluation(monkeypatch):
    """One right answer, one with invented numbers, and one that fails."""
    invented = reply(-7.0, verified=False) | {"unverified": ["$7", "8"]}
    answers = {"a": (200, reply(-1010.438)), "b": (200, invented), "c": (502, {"detail": "no"})}

    class Handler(BaseHTTPRequestHandler):
        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            status, content = answers[body["question"]]
            self.send_response(status)
            self.end_headers()
            self.wfile.write(json.dumps(content).encode())

        def log_message(self, *args):
            pass

    server = HTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    monkeypatch.setattr(
        evaluate, "QUESTIONS", [Question(t, LOSS.values, LOSS.says) for t in ("a", "b", "c")]
    )
    url = f"http://127.0.0.1:{server.server_port}"
    try:
        results = evaluate.evaluate(url)
        assert [r["question"] for r in evaluate.evaluate(url, only=[2])] == ["b"]
    finally:
        server.shutdown()
        server.server_close()
    total = evaluate.totals(results)
    assert (total["questions"], total["right"], total["no_reply"]) == (3, 1, 1)
    assert (total["figures"], total["figures_not_found"]) == (2, 1)
    assert (total["numbers_in_text_not_explained"], total["answers_flagged"]) == (2, 1)
    assert (total["tokens"], total["answers_by_model"]) == (10, {"m": 2})
    assert total["right_by_model"] == {"m": 1}
    text = evaluate.to_markdown(results)
    assert "**right**" in text and "NOT FOUND" in text and "HTTP 502" in text
