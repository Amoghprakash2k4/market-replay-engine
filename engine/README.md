# engine

The C++20 core, built as the static library `lobsim_engine`. Include paths start
here: `#include "common/price.hpp"`.

- `common/`: prices, quantities, order ids, sides and timestamps
- `itch/`: ITCH 5.0 parser
  - `mapped_file`: memory-maps the data file
  - `reader.hpp`: `Parser::run(handler)` walks the messages and checks each one
  - `decode.hpp`, `big_endian.hpp`: turn raw bytes into the structs in `messages.hpp`
  - `handler.hpp`: the callbacks a handler can define
  - `symbols.hpp`: stock locate to symbol map, and a one-symbol filter
- `book/`: order book
  - `order_book`: the full-depth book for one symbol
  - `book_builder`: a parser handler that keeps one book per stock and checks the
    exchange's messages against it
- `backtest/`: simulator and fill models (Milestone 4)

Prices are integers in units of 1/10000 dollar. Floating point is not used for
prices or quantities anywhere in the engine.
