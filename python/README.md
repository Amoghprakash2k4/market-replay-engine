# python

Strategies in Python on the C++ engine. `make python` installs everything into `.venv`.

- `bindings.cpp`: the compiled module `lobsim._core`, made with pybind11
- `lobsim/`: what you import. `Day`, `Config`, `Strategy`, `run()`, and tables as DataFrames
- `strategies/`: `join_best_bid` and `follow_bid`, test tools; `market_maker`, the two in the experiment.
  All also exist in C++
- `research/`: `metrics` (every number in a report), `report` (picture and table),
  `experiment` (naive against queue-aware) with its [findings](research/FINDINGS.md)
- `research/ml/`: `dataset` (features, labels, split by time), `models`, `evaluate`, and `study`, which runs it all

```
.venv/bin/python -m research.backtest FILE SYMBOL join|follow OUTPUT [--latency-us N] [--naive]
.venv/bin/python -m research.speed FILE SYMBOL
.venv/bin/python -m research.experiment FILE OUTPUT
make signal
```

On a Mac, LightGBM finds its OpenMP library only through `make signal` and `make python-test`.

Prices are whole numbers of 1/10000 dollar and times are nanoseconds since midnight, as in C++.
Use `price("190.25")` and `at("9:31")` to write them.

Arrays such as `book.bid_prices` are views that change with the market. `copy()` what you want to keep.
