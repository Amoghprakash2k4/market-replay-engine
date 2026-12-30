from pathlib import Path

import pandas as pd
import pytest

from research import reproduce
from research.reproduce import RECORDED, dollars, number, percent


def recorded(name):
    return pd.read_csv(RECORDED / f"{name}.csv")


def test_the_documents_agree_with_the_recorded_experiment():
    lines = reproduce.experiment_lines(
        recorded("runs"), recorded("overstatement"), recorded("robustness")
    )
    assert len(lines) == 22
    assert reproduce.missing(lines) == []


def test_the_documents_agree_with_the_recorded_signal_study():
    lines = reproduce.signal_lines(
        recorded("signal/scores"), recorded("signal/trades"), recorded("signal/leaks")
    )
    assert len(lines) == 31
    assert reproduce.missing(lines) == []


def test_a_wrong_result_is_noticed():
    trades = recorded("signal/trades")
    trades.loc[0, "net_profit"] += 1
    lines = reproduce.signal_lines(recorded("signal/scores"), trades, recorded("signal/leaks"))
    assert [name for name, _ in reproduce.missing(lines)] == ["RESULTS.md", reproduce.FINDINGS]


def test_only_bold_type_spaces_and_kinds_of_minus_are_ignored(tmp_path: Path):
    (tmp_path / "a.md").write_text("| MSFT  | **−$5** | 50 µs |")
    lines = [("a.md", "| MSFT | -$5 | 50 us"), ("a.md", "| MSFT | $5 |"), ("a.md", "| MSFT | -$6")]
    assert reproduce.missing(lines, tmp_path) == lines[1:]


def test_differences_between_result_files(tmp_path: Path):
    def write(name, text):
        (tmp_path / name).write_text(text)
        return tmp_path / name

    old = write("old.csv", "a,b\n1,\n2,0.5\n")
    assert reproduce.differences(old, old) == []  # A missing value equals a missing value.
    changed = write("new.csv", "a,b\n1,\n2,0.6\n")
    assert reproduce.differences(changed, old) == ["old.csv, row 1, b: 0.6 instead of 0.5"]
    assert len(reproduce.differences(write("short.csv", "a,b\n1,\n"), old)) == 1
    assert len(reproduce.differences(write("gone.csv", "a,b\n1,\n2,\n"), old)) == 1


def test_halves_are_rounded_up():
    assert number(12336.5) == "12,337"
    assert number(224.785, 2, "+") == "+224.79"
    assert number(-0.5) == "-1"
    assert percent(0.94499) == "94%"
    assert percent(0.4535, 1) == "45.4%"
    assert dollars(-1234.565) == "-$1,234.57"


STATS = """\
C  execute, with price                  7

Messages counted      1000
Symbols           3
"""
REPLAY = """\
AAPL at 12:00:00.000000001
  orders   shares        bid | ask          shares orders
       2      200   290.4500 | 290.4900        100      1
       1      100   290.4400 | 290.5000        700      3
       2      200   290.4300 | 290.5100        110      2
       9      900   290.4200 | 290.5200        900      9

Messages                             1000
Orders left at the end                  0
Executions checked                     50
Full book checks                       12
Executions out of turn                  4
Executions past the price               5
Crossed while halted                    6
Failed executions                       1
Failed updates                          2
Crossed books                           3
Corrupt books                           8
"""


def test_replay_lines_read_the_right_counts():
    lines = [line for _, line in reproduce.replay_lines(STATS, REPLAY)]
    assert "| Messages replayed | 1,000, across 3 stocks |" in lines
    assert "or a bad price | 1 of 50 |" in lines
    assert "adds the book refused | 2 |" in lines
    assert "during normal trading | 3 |" in lines
    assert "in 12 full checks | 8 |" in lines
    assert "crossed after 6 messages" in lines
    assert "4 executions" in lines
    assert "5 of the 7 `C`" in lines
    # The first three levels of the book, and no more.
    assert len([line for line in lines if "290.4" in line]) == 3


def test_a_program_that_fails_stops_everything():
    with pytest.raises(SystemExit, match="failed"):
        reproduce.output_of("/usr/bin/false" if Path("/usr/bin/false").exists() else "/bin/false")
