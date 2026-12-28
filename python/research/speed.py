"""What does a strategy in Python cost, against the same one in C++?

python -m research.speed data/12302019.NASDAQ_ITCH50 AAPL

Also checks that both languages give identical results on this real day.
"""

import argparse
import statistics
import time

import lobsim
from lobsim import MICROSECOND, MILLISECOND, SECOND, Config, Strategy
from strategies.follow_bid import FollowBid
from strategies.join_best_bid import JoinBestBid

from .backtest import END, START


class ReadDepth(Strategy):
    """Does what a real signal would: some arithmetic on the best 10 levels."""

    def on_book_update(self, book, now):
        bids, asks = book.bid_qtys.sum(), book.ask_qtys.sum()
        if bids + asks:
            self.imbalance = (bids - asks) / (bids + asks)


class Count(Strategy):
    calls = 0

    def on_book_update(self, book, now):
        self.calls += 1


def check_same(day: lobsim.Day) -> None:
    join = (START, END, 10 * SECOND, 5 * SECOND, 100)
    pairs = [
        (JoinBestBid, lobsim.CppJoinBestBid, join),
        (FollowBid, lobsim.CppFollowBid, (START, END, 100)),
    ]
    for in_python, in_cpp, arguments in pairs:
        for latency in (0, 50 * MICROSECOND):
            config = Config(
                data_latency_ns=latency, order_latency_ns=latency, response_latency_ns=latency
            )
            a = lobsim.run(day, in_python(*arguments), config)
            b = lobsim.run(day, in_cpp(*arguments), config)
            same = all(
                getattr(a, table).equals(getattr(b, table))
                for table in ("orders", "fills", "acks", "pnl")
            )
            if not same or a.profit != b.profit:
                raise SystemExit(f"{in_python.__name__} differs between the languages")
            print(
                f"Identical in both languages: {in_python.__name__}, {latency / 1000:g} us, "
                f"{len(a.fills):,} fills, ${a.profit / lobsim.PRICE_SCALE:,.2f}"
            )


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("file")
    parser.add_argument("symbol")
    parser.add_argument("--repeat", type=int, default=3)
    args = parser.parse_args()
    day = lobsim.Day(args.file, args.symbol)
    check_same(day)

    cases = [
        ("no strategy", Strategy, 0),
        ("C++ follow", lambda: lobsim.CppFollowBid(START, END, 100), 0),
        ("Python follow", lambda: FollowBid(START, END, 100), 0),
        ("Python depth", ReadDepth, 0),
        ("C++ follow", lambda: lobsim.CppFollowBid(START, END, 100), MILLISECOND),
        ("Python follow", lambda: FollowBid(START, END, 100), MILLISECOND),
        ("Python depth", ReadDepth, MILLISECOND),
        ("Python depth", ReadDepth, 100 * MILLISECOND),
    ]
    calls = {}
    for interval in {interval for _, _, interval in cases}:
        counter = Count()
        lobsim.run(day, counter, Config(book_update_interval_ns=interval))
        calls[interval] = counter.calls

    # In turns, so that a slow moment of the computer hits every case alike.
    seconds = [[] for _ in cases]
    for _ in range(args.repeat):
        for times, (_, make, interval) in zip(seconds, cases, strict=True):
            strategy = make()
            started = time.perf_counter()
            lobsim.run(day, strategy, Config(book_update_interval_ns=interval))
            times.append(time.perf_counter() - started)

    print(f"\n{args.symbol}: {len(day):,} events, median of {args.repeat} runs\n")
    print("| Strategy | Book updates | Calls | Seconds | Range | Events/s |")
    print("| --- | --- | --- | --- | --- | --- |")
    for (name, _, interval), times in zip(cases, seconds, strict=True):
        median = statistics.median(times)
        when = f"every {interval / MILLISECOND:g} ms" if interval else "all"
        print(
            f"| {name} | {when} | {calls[interval]:,} | {median:.3f} "
            f"| {min(times):.3f}-{max(times):.3f} | {len(day) / median / 1e6:.2f} M |"
        )


if __name__ == "__main__":
    main()
