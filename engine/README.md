# engine

The C++20 core, built as the static library `lobsim_engine`. Include paths start
here: `#include "common/price.hpp"`.

- `common/`: prices, quantities, order ids, sides and timestamps
- `itch/`: ITCH 5.0 parser (Milestone 1)
- `book/`: order book (Milestone 2)
- `backtest/`: simulator and fill models (Milestone 4)

Prices are integers in units of 1/10000 dollar. Floating point is not used for
prices or quantities anywhere in the engine.
