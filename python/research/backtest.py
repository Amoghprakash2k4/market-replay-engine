"""Runs a Python strategy on one stock's day and saves the report.

python -m research.backtest data/12302019.NASDAQ_ITCH50 AAPL join out/aapl_join
"""

import argparse

import lobsim
from lobsim import MICROSECOND, SECOND, Config, FillModel, at
from strategies.follow_bid import FollowBid
from strategies.join_best_bid import JoinBestBid

from .report import save_report

START, END = at("9:31"), at("15:55")  # Away from the auctions.

STRATEGIES = {
    "join": lambda: JoinBestBid(START, END, every=10 * SECOND, hold=5 * SECOND, qty=100),
    "follow": lambda: FollowBid(START, END, qty=100),
}


def main() -> None:
    parser = argparse.ArgumentParser(description="Run a strategy and save a report.")
    parser.add_argument("file")
    parser.add_argument("symbol")
    parser.add_argument("strategy", choices=STRATEGIES)
    parser.add_argument("output")
    parser.add_argument("--latency-us", type=int, default=0, help="each way")
    parser.add_argument("--naive", action="store_true", help="fill as soon as the price touches")
    args = parser.parse_args()

    latency = args.latency_us * MICROSECOND
    config = Config(
        fill_model=FillModel.NAIVE if args.naive else FillModel.QUEUE_AWARE,
        data_latency_ns=latency,
        order_latency_ns=latency,
        response_latency_ns=latency,
    )
    day = lobsim.Day(args.file, args.symbol)
    result = lobsim.run(day, STRATEGIES[args.strategy](), config)
    model = "naive fills" if args.naive else "queue-aware fills"
    title = f"{args.symbol}, {args.strategy}, {model}, {args.latency_us} µs each way"
    save_report(result, lobsim.mid_prices(day), args.output, title)
    print(f"{title}: {len(result.fills)} fills, report in {args.output}")


if __name__ == "__main__":
    main()
