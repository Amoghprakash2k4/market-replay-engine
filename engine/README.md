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
  - `fast_order_book`: the book to use, for one symbol, with no allocation per message. Built from
    `price_ladder` (levels), `order_pool` (orders) and `order_index` (id to order)
  - `order_book`: the simple version that the fast one is tested against
  - `books`: one book per stock, fast or simple
  - `book_builder`: a parser handler that keeps one book per stock and checks the
    exchange's messages against it
- `backtest/`: simulator and fill models, for one stock
  - `simulator`: `run_backtest(config, events, strategy)`, the clock and all delays
  - `exchange`: the real book, our orders beside it, and the rules for filling them
  - `queue_position`: how many shares are ahead of one of our orders
  - `strategy.hpp`: the interface a strategy implements, and all it may see or do
  - `strategies`: three simple strategies for testing. `market_maker`: the two in the experiment
  - `market_event`: one stock's day, loaded into memory. `results`: CSV files
- `signal/`: `features`, what the book and trades looked like every 100 ms, for predicting the next move

Prices are integers in units of 1/10000 dollar. Prices and quantities are never
floating point; the market maker's formula and the features are.
