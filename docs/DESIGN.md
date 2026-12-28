# Design decisions

Each entry: what was decided, what was rejected, and why. New decisions are added as milestones are built.

## M0

### Prices are integers in their own type
**Decision.** `Price` is a struct around an `int64_t` in units of 1/10,000 dollar.
**Rejected.** `double`: 0.10 has no exact form, and books look prices up by equality. A plain alias: a price could be passed as a quantity.
**Cost.** None at run time. Averages need care; hence `twice_mid()`.

### Three separate builds
**Decision.** Debug with sanitizers, release with `-O3 -march=native`, and a benchmark build.
**Why.** Sanitizers distort timing, and optimised builds hide bugs. Tests run in both of the first two.

### Dependencies pinned by commit
**Why.** Tags can move. Results must be reproducible.

### Data checked by size and CRC
**Why.** Nasdaq lists an MD5 file, but the link returns 404. The script checks the exact size, and gzip checks its own CRC.

## M1

### Memory-map the file
**Rejected.** `read()` into a buffer: an extra copy, and messages split across buffers.
**Cost.** Disk time hides inside parsing, so there's a separate in-memory benchmark. A disk error kills the program instead of returning an error; fine for an offline tool.

### Decode field by field
**Rejected.** Casting bytes to a packed struct: undefined behaviour, unaligned fields, and the byte order would still be wrong.
**Cost.** None measured as a problem: 11 ns per message for everything.

### Templates, not virtual functions
**Why.** The compiler knows the handler and can inline it.
**Cost.** The handler type is fixed at compile time. Calling through `NullHandler&` would silently reach the empty versions, so its comment warns against it.

### Stop at the first bad message
**Rejected.** Skip and continue: a book that missed one message is wrong for the rest of the day, without anyone noticing.

### Index by stock locate
**Why.** It's 2 bytes, dense, and in every message. The symbol isn't.

## M2

### The simple version first
**Decision.** `std::map` levels, `std::list` queues, `std::unordered_map` lookup.
**Why.** Its job is to be right. M3 will add a fast book and use this one as the referee.

### The lookup stores iterators
**Why.** Cancel goes straight to the list node. `std::list` guarantees iterators stay valid when others are removed.
**Cost.** A copied book would point into the original's queues, so `OrderBook` can't be copied.

### The book never matches orders
**Why.** The exchange already did, and ITCH reports it. A crossed book then becomes an alarm rather than something hidden.

### Refused operations return a result and change nothing
**Rejected.** Exceptions: slow when frequent, and the builder wants to count problems and carry on.

### Validation lives in `BookBuilder`, not `OrderBook`
**Why.** Halts, ticks and auctions are exchange rules. The book stays a pure data structure, testable without a data file.

### Full checks run every 10,000th change in release
**Why.** A full check walks every order. Debug builds do it after every change; cheap checks always run on every message.

### Crossing is allowed only if it began in a halt
**Decision.** Crossed messages count as violations unless the stock isn't trading, or the crossing started in a halt and
trading resumed at most 100 ms ago.
**Evidence.** All crossings in the data began in a halt or pause, and the slowest auction cleared in 1.2 ms. The limit is generous but still finds a stuck book.

### Executions may be one tick past the displayed price
**Evidence.** 95,739 of 99,917 `C` messages are within one cent past it; none are further. This fits orders displayed a tick away from the price they accept.

## M3

### Two books, one referee
**Decision.** `FastOrderBook` is used everywhere; M2's `OrderBook` stays unchanged. The same tests run on both, and `replay ... map` runs a full day on the old one.
**Why.** The fast book has more special cases. The simple one is what makes it trustworthy.

### Order ids index a flat array
**Rejected.** An open-addressing hash table: 64 MB instead of 1.2 GB, but about half the speed.
**Cost.** Memory, and it relies on NASDAQ handing out ids from near zero. A feed with scattered ids would need the hash table. Ids above 2³² throw rather than allocate absurd amounts.

### Price levels in a moving window, with a map for the rest
**Decision.** 512 ticks per side in an array, a bitmap to find the next used level, and the best price cached.
**Why a map as well.** Some orders sit far from the market, up to $199,999.99. They must be right, not fast. The map also takes prices between ticks, which the format allows; none of the day's 140 million prices was one.
**When it moves.** Only when a new best price falls outside it.

### Bids and asks share one piece of code
**Decision.** Prices become ranks, with bids negated, so lower is always better.
**Why.** Two mirrored copies are where mistakes hide.

### All books share one storage
**Why.** One block, sized once. **Cost.** Each order must record its stock, because the shared lookup would otherwise let one book change another's order.

### Validation is a layer, not a switch
**Decision.** `BookBuilder` adds the checks; the book itself has none to turn off.

## M4

### Exact queue position by default
**Decision.** On arrival, remember which orders are ahead, by id. Only those can move us forward.
**Rejected as the default.** The plan's three guesses (all ahead, proportional, none ahead). They're for feeds without order ids. They're kept as options, to measure how wrong they are.

### An execution out of turn doesn't fill us
**Why.** For 0.18% of executions, an order behind others trades first. If it was behind us while someone else is still ahead, we claim nothing. **Bias:** slightly too few fills.

### Hidden trades never fill us, but are counted
**Why.** ITCH doesn't say which side was hidden, so nobody can tell whether those shares would have come to us. Each order records how many traded at its price or through it.
**Bias:** too few fills.

### Continuous trading only
**Decision.** Orders are refused outside market hours and in halts, and waiting ones are cancelled. Auction trades don't fill us.
**Why.** An auction has its own rules and one price for everyone. Simulating it is another project.

### Three reasons to fill
**Decision.** We trade when shares trade at our price and nobody is ahead, when a worse price trades, or when an order arrives that would have matched ours.
**Why the last two.** If our bid is the only one at its price, nothing in the history can trade there. The history shows a trade at a worse price or a new offer instead.

### No look-ahead, by construction
**Decision.** The strategy reads its own copy of the book, updated only when a message reaches it.
**Rejected.** One shared book with rules about when to read it: a rule can be broken by accident.
**Cost.** Every message is applied twice.

### At equal times, the market goes first
**Why.** Some rule is needed for repeatable runs, and this one never helps us.

### The simple book, not the fast one
**Why.** One stock has around a million messages, so a run takes seconds. The fast book's id array would cost 1.2 GB for each of the two books in each run.

### Strategies use virtual functions
**Why.** The parser avoids them because it makes 268 million calls to a handler known at compile time. Strategies are chosen at run time, and Python must be able to override them.

### Results as CSV
**Rejected.** Parquet: a large dependency for files of a few megabytes.

## Open, to decide later

| When | Question | Leaning towards |
|---|---|---|
| M5 | How often should a Python strategy be called? | Every 1 ms of market time, with every event as an option |
| M6 | Should our market orders use up the shares they take? | Only if a strategy trades often enough for it to matter |
