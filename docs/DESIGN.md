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

## M5

### Strategies are called on every change, with sampling as an option
**Decision.** `book_update_interval_ns` limits calls to one per interval, at multiples of it, and only after a change.
**Why not 1 ms by default, as first planned.** It removes only 60% of AAPL's calls, and a full day takes seconds either way. Reacting late by default would be a hidden cost.

### Queue positions travel with the market data
**Decision.** `shares_ahead` reaches the strategy after the data delay, and never before the message that caused it.
**Rejected.** Showing the exchange's current value: that's looking ahead. Recomputing it on the strategy's side: a second copy of the fill rules that could disagree.

### Prices and times cross as whole numbers
**Why.** A float would be rounded silently. Now it's a TypeError, and `price("190.25")` is exact. Dollars appear only in reports.

### Python never holds a bare pointer into the engine
**Decision.** The book and gateway given to a strategy are emptied when the run ends. Using them later raises an error.

### The GIL is released for the run and taken per call
**Why.** C++ strategies then run in parallel. **Cost.** Taking the lock on each call, part of the 0.9 µs.

### The same strategies in both languages
**Why.** Identical results are the only convincing test of the crossing, and the pair measures its cost.

### Metrics are separate small functions of tables
**Why.** Each can be tested on an example worked by hand. The report only formats.

## M6

### One class moves the orders, another chooses the prices
**Why.** Handling cancels and delays is the risky part and is the same for every market maker.

### A new quote waits until the old one is gone
**Rejected.** Sending both at once: faster, but both can fill, so the position limit would no longer be certain.

### The usual spread replaces the paper's k
**Decision.** `1 / k` is the average half-spread of the last five minutes.
**Why.** Otherwise k has to be guessed for each stock, and that's a hidden way to tune.

### Quotes round to the nearest cent
**Rejected.** Bids down, offers up: in a stock with a 1-cent spread that is always one cent behind.

### Floating point in the model only
**Decision.** The formula uses `double`; prices, positions and the sums behind volatility stay whole numbers. The file is compiled without fused multiply-add, so that C++ and Python agree exactly.

### Threads, not processes, for the experiment
**Why.** The strategies are C++ and don't need the GIL, and threads share one copy of each day.

### The error of a gap comes from paired minutes
**Why.** Both runs see the same market. Comparing them minute by minute removes most of its noise.

### Taken shares are still not used up
**Why.** At 10 µs, about 3% or less of the volume on the liquid stocks is taken rather than made. At 200 µs it reaches 15%, so those results are slightly too kind.

## M7

### Predictions are made beforehand and delivered with the data delay
**Rejected.** Running the models inside the C++ strategy, the earlier idea.
**Why.** A prediction made from events before t, delivered at t + delay, is what a live model would say, if computing took no time. A test compares the features with the strategy's own delayed book. And any Python model works without new C++.

### Features come from C++, labels from Python
**Why.** The feature code then has no future to look at by mistake.

### A row knows events before its time, not at it
**Why.** An event with the same time stamp may not have been delivered yet.

### Time of day is exported but not used
**Why.** The models learn from the morning. Afternoon values never occur there.

### Strength 1
**Why.** The prediction is an expected change in cents of the price the quotes are centred on. Others are reported, not chosen.

### "No signal" is a signal of zeros
**Why.** It then has the same timers, so only the predictions differ.

### LightGBM uses scikit-learn's OpenMP library on macOS
**Rejected.** Asking everyone to install one with Homebrew. Two copies in one program can clash.

## M8

### Runs are folders, named after their settings
Each run is a folder with its settings, summary, fills and profit. The id contains a hash of the settings, so asking twice gives the same run, and any figure can be traced long after the program ended.
**Rejected.** Keeping results in memory: a restart would lose the evidence.

### The answer is checked by code, not by a prompt
The prompt asks the model to use only numbers from tools. `NumberCheck` finds out whether it did: each figure must be in the named field of the named source, among the results of this question.
**Rejected.** Accepting a number that occurs anywhere in the results. With hundreds of numbers, an invented one would often match by chance.

### Flag, don't hide
An answer with an unexplained number is shown with a warning. Hiding it would also hide how often it happens.

### Differences are calculated by a tool
`compare_runs` subtracts, so that the model never has to. A number that it worked out itself is flagged, even if it's right.

### Limits live in the tools
The object with the tools is made anew for each question. It counts calls and collects evidence, so nothing leaks into the next question. Spring AI has its own limits (40 calls per tool, 150 in all), far above ours.

### Mistakes go to the model, failures to the user
An unknown stock is told to the model, which can correct itself. If the Python API is down, the question ends with an error. Otherwise the model would have to explain a failure it can't see.

### The provider is a setting
All four providers are included, and one property picks one. That costs a larger program.

### The backup starts the question again
If Gemini fails, Groq gets the question from the beginning, with new tools and no earlier results.
**Rejected.** Continuing halfway: the answer would rest on two models, and the formats of their tool calls differ.

## M9

### The documents are the expected values
`make reproduce` writes each table line again from new results and looks for it in the document.
**Rejected.** A list of expected values in the script: a second copy, which can be right while the document is wrong.
**Evidence.** The first run found four wrong or outdated numbers.

### Results must be identical, speeds are only shown
**Rejected.** Limits for speeds. They fail on slower machines, or are too loose to mean anything.

### Python libraries: "at least" in `pyproject.toml`, exact in `requirements.lock`
**Why.** Users can install beside other packages. Whoever wants the recorded models can install the recorded versions.

## The playground

### The real engine in the browser, compiled to WebAssembly
**Rejected.** Rewriting the rules in JavaScript: a second engine that could be wrong in its own way. A server: it costs money, sleeps on free plans, and has to be protected.
**Cost.** A compiled file of about 460 KB in the repo.

### A made-up market, written as real ITCH bytes
**Why.** NASDAQ's data isn't ours to publish. Because the generator writes bytes, the parser and all checks run too.
**Its settings** were chosen to match INTC's queues and fills. **Rejected:** choosing them so that the market maker's result looks like the real one. That would be painting the answer.

### The page asks again from the beginning
At each click, the engine replays the visitor's orders from the start, under both rules (about 50 ms). The page then shows only what has happened by now.
**Rejected.** A simulation that can be stopped and changed halfway: new code in the core, only for a demo.
