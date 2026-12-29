# Explanation: learning notes

These notes explain what was built in each milestone and why, so you can re-learn it later without the
original conversation. Each milestone gets a chapter, added when the milestone is done.

**How to read this.** Read the matching [prerequisites](prerequisites) PDF first if the words are new.
Keep the code open next to the chapter; every section names its file. Try the study questions at the end before
opening the answers.

Every example marked **real** was taken from the project's data file, NASDAQ's full message stream for 30 December
2019. Every measured number is in [RESULTS.md](../RESULTS.md) with the commit that produced it.

---

# The big picture

A stock exchange keeps a list of everyone's waiting orders for each stock. That list is the **order book**. NASDAQ
publishes every change to every book as a stream of small binary messages called **ITCH**. This project reads one full
day of that stream and rebuilds the books of all 8,906 stocks as the exchange published them.

Once you have the exact book, you can ask the question this project exists for: **if my strategy had placed an order
here, would it really have filled?** Most backtesters answer "yes, if the price touched it". The honest answer depends
on how many shares were already waiting in front of you, and on how late your order arrived.

```mermaid
flowchart TB
    FILE[("ITCH file: 8.25 GB, 268.7 M messages")]
    FILE --> PAR["Parser: turns bytes into structs (M1)"]
    PAR --> BB["BookBuilder: one book per stock, checks every message (M2)"]
    BB --> OB["Order book: price levels, each with a queue (M2, made fast in M3)"]
    PAR --> BT["Backtester: queue position and latency (M4)"]
    BT --> PY["Python: strategies and reports (M5)"]
    PY --> MM["Market maker experiment (M6)"]
    MM --> ML["ML signal (M7)"]
    ML --> AI["Spring AI assistant (M8)"]
```

| Milestone | Question it answers | Status |
|---|---|---|
| M0 Setup | Can I build, test and benchmark with one command? | Done |
| M1 Parser | Can I read every message correctly and fast? | Done |
| M2 Order book | Can I rebuild every book, and prove it is right? | Done |
| M3 Performance | How fast can it go, and what made the difference? | Done |
| M4 Backtester | Would my order really have filled? | Done |
| M5 Python | Can I write a strategy in Python, and judge it fairly? | Done |
| M6 Market maker | How much does a naive backtest overstate? | Done |
| M7 ML signal | Can the next price move be predicted, and does it pay? | Done |
| M8 Assistant | Can a language model explain the results without inventing numbers? | Done |

**The layering rule.** Each layer knows only the one below it. The parser has never heard of an order book; the order
book has never heard of ITCH. `BookBuilder` is the only piece that knows both. That is why the book can be tested with
random operations and no data file, and why M3 can replace the book without touching the parser.

---

# M0: Repo, build and basic types

**Status:** done (2026-12-24). 14 tests, both builds, CI green on Linux.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **compiler / linker** | The compiler turns each `.cpp` into machine code; the linker joins the pieces into a program. Java's `javac` + JVM class loading does roughly this at run time |
| **CMake** | Describes the project and generates build files. Think Maven, except it generates instructions for another tool |
| **Ninja** | The tool that actually runs the compiler, rebuilding only what changed |
| **preset** | A named set of CMake options, like a Maven profile |
| **undefined behaviour (UB)** | Code the C++ standard gives no meaning to, such as reading past an array. It may crash, work by luck, or be silently miscompiled. Java has no equivalent: it throws an exception |
| **sanitizer** | Extra checks compiled into the program that turn silent UB into a loud crash |
| **fixed point** | Storing 190.25 as the integer 1902500 with an agreed scale of 10,000 |

## 1. Three builds of the same code

| Preset | Flags | Used for |
|---|---|---|
| `debug` | no optimisation, ASan + UBSan | finding bugs |
| `release` | `-O3 -march=native -g` | real speed, still profilable |
| `bench` | same as release | benchmarks only |

Why not one build? The sanitizers make a program several times slower, so you can't measure with them on. The release
build hides bugs, so you can't trust it alone. Every test runs in both.

**`-O3`** optimises hard. **`-march=native`** lets the compiler use every instruction this CPU has; the program may not
run on an older one. **`-g`** keeps symbol names so a profiler can point at source lines; it doesn't slow the code.
**`-DNDEBUG`** removes `assert`s, and here it also selects how often books are fully checked (M2, section 6).

## 2. What each sanitizer catches

**AddressSanitizer (ASan)** surrounds every memory block with a poisoned zone and checks each access. It finds reads
past the end of a buffer, use after free, and double free.

```cpp
std::vector<int> v{1, 2, 3};
int x = v[3];   // Java: ArrayIndexOutOfBoundsException
                // C++: silently reads whatever is there. ASan: stops with "heap-buffer-overflow"
```

**UndefinedBehaviorSanitizer (UBSan)** finds operations with no defined result: signed overflow, bad shifts,
misaligned pointers.

```cpp
int big = 2'147'483'647;
big + 1;        // Java: wraps to -2147483648, guaranteed.
                // C++: undefined. The compiler may assume it never happens. UBSan reports it.
```

They only see code that actually runs. That is why tests must reach every branch, and why M1 cuts a message at
*every* byte rather than at one convenient place.

## 3. Why prices are integers

A `double` stores numbers in base 2, and 0.10 has no exact base-2 form, just as 1/3 has no exact decimal form.

```
double:   0.10 + 0.20 == 0.30   is false (0.30000000000000004)
integer:  1000 + 2000 == 3000   is true, always
```

An order book looks prices up by **equality**: "add 100 shares to the level at 190.25". If two calculations of the
same price differ in the last bit, one price level silently becomes two. Integers can't do that.

ITCH already sends prices as integers with 4 implied decimals, so the engine keeps them that way and no conversion
is ever needed.

```cpp
struct Price { std::int64_t raw = 0; };   // engine/common/price.hpp: $190.25 is raw = 1902500
```

**Why a struct, not `using Price = int64_t`?** With an alias, `add(id, side, qty, price)` in the wrong order compiles
and corrupts the book. With a struct it's a compile error, and it costs nothing: the struct is exactly 8 bytes.

**Why signed?** Differences can be negative. **Why 64-bit when ITCH sends 32?** So sums and products such as
price × quantity don't overflow.

## 4. Parsing text is where the edge cases live

`parse_price` refuses anything it can't store exactly, including a fifth decimal. Rounding silently would be a
wrong price that looks right. The overflow check happens **before** the multiplication:

```cpp
if (magnitude > (limit - digit) / 10) return false;   // would overflow: refuse
magnitude = magnitude * 10 + digit;                   // now known to be safe
```

Checking afterwards is too late, because the overflow has already happened.

## 5. Study questions (with answers)

**Q1. Your tests pass in release but crash under ASan. Which build is right?**
<details><summary>Answer</summary>

ASan. The release build has the same bug and got lucky: the stray read hit memory that happened to be harmless. Change
the compiler, the flags or the input and the luck can run out.
</details>

**Q2. Why are GoogleTest and Google Benchmark pinned by commit, not by version tag?**
<details><summary>Answer</summary>

A tag can be moved to different code. A commit hash can't. Numbers in RESULTS.md should stay reproducible.
</details>

**Q3. Why is `Side` one byte?**
<details><summary>Answer</summary>

It sits inside every order. Smaller orders mean more of them fit in a 64-byte cache line, which starts to matter in M3.
</details>

---

# M1: The ITCH 5.0 parser

**Status:** done (2026-12-25). 268,744,780 messages parsed to the last byte; 88.6 M messages/s.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **feed** | A stream of messages an exchange publishes |
| **ITCH** | NASDAQ's feed of every order event. It's one-way: it tells you what happened, you can't trade through it |
| **binary format** | Fields at fixed byte positions, not text. Smaller and faster than JSON |
| **big-endian** | Most significant byte first. Most CPUs, including yours, are little-endian |
| **framing** | How you know where one message ends and the next begins |
| **stock locate** | A small number identifying a stock for one day |
| **mmap** | Asking the OS to make a file look like memory |
| **page** | The unit the OS loads from disk, 16 KB on Apple silicon |
| **dispatch** | Choosing which function to call: at compile time (static) or at run time (dynamic) |
| **inlining** | Pasting a function's body into the caller, removing the call |

## 1. One real message, byte by byte

**Real:** the first add order of the day, at 04:00:00.000724386, when pre-market opens. It's 38 bytes in the file:

```
00 24 | 41 | 01 f0 | 00 00 | 0d 18 c2 ed 8d a2 | 00 00 00 00 00 00 22 b1
 len   type locate  track     time (6 bytes)         order id

42 | 00 00 07 d0 | 41 52 47 58 20 20 20 20 | 00 18 80 a8
side    shares            symbol                price
```

| Field | Bytes | Value | Meaning |
|---|---|---|---|
| length | `00 24` | 36 | 36 bytes follow |
| type | `41` | `'A'` | Add order |
| locate | `01 f0` | 496 | ARGX, today only |
| time | `0d 18 c2 ed 8d a2` | 14,400,000,724,386 | ns since midnight = 04:00:00.000724386 |
| order id | `... 22 b1` | 8881 | Later messages use only this |
| side | `42` | `'B'` | Buy |
| shares | `00 00 07 d0` | 2000 | |
| symbol | `41 52 47 58 20...` | `ARGX` | Padded with spaces |
| price | `00 18 80 a8` | 1,605,800 | $160.5800 |

In words: *someone wants to buy 2,000 shares of ARGX at $160.58.*

**Reading big-endian by hand.** `07 d0` = 7 × 256 + 208 = 2000. `load_be` in `engine/itch/big_endian.hpp` does the
same: shift left by 8 bits, add the next byte, repeat.

**Why 6-byte timestamps?** A day is about 86,400,000,000,000 ns, too big for 4 bytes (4.29 billion). Six bytes are
enough, and across 268 million messages the two saved bytes add up to about half a gigabyte.

## 2. What each message does to a book

| Type | Name | Effect on the book | Real count |
|---|---|---|---|
| `A` / `F` | add order | New order at the back of its price level's queue | 118,631,456 |
| `D` | delete | Remove the order | 114,360,997 |
| `U` | replace | Remove it, then add a new one with a new id | 21,639,067 |
| `E` | execute | Shares traded; reduce the order | 5,722,824 |
| `X` | partial cancel | Reduce the order; it keeps its place | 2,787,676 |
| `P` | trade | None: it matched a hidden order | 1,218,602 |
| `C` | execute with price | Like `E`, at a different price | 99,917 |
| `R`, `H`, `S` | directory, trading status, system events | None directly | 17,878 |

Look at the first two rows. **Nearly every order added is deleted, not traded**: 118.6 million adds, 114.4 million
deletes. Market makers constantly place, cancel and re-place quotes as the price moves. Two consequences:

- Add and delete are the operations worth optimising in M3, not execute.
- An execution is rare and valuable information, which is why M2 checks every one.

**What isn't in the message** matters too. `E`, `X` and `D` carry only an order id: no price, no side, no symbol. You
*must* remember every live order to understand them. That's why the book needs an id lookup.

## 3. Reading 8 GB without an 8 GB buffer: mmap

With `read()`, the OS loads file data into its own cache, then copies it into your buffer. With `mmap`, the file
appears as an address range and nothing is loaded yet. Touching an address for the first time causes a **page fault**;
the OS loads that page and your code continues, unaware.

```
read():   disk  ->  OS page cache  -- copy -->  your buffer  ->  parser
mmap:     disk  ->  OS page cache (which is your memory)     ->  parser
```

| | `read()` | `mmap` |
|---|---|---|
| Copies | One extra | None |
| Your code | A loop, plus messages split across two buffers | One long array |
| I/O error | An error code you can handle | The program is killed with a signal |
| Good for | Streams, sockets, small files | One big file read front to back |

`MappedFile` (`engine/itch/mapped_file.hpp`) is **RAII**: the constructor maps, the destructor unmaps. It's
try-with-resources without the `try`; leaving the scope is enough, even when an exception is thrown. It can be
**moved** (ownership transfers) but not **copied**, because two owners would unmap the same memory twice.

## 4. Why not just cast the bytes to a struct?

The tempting version:

```cpp
#pragma pack(1)
struct RawAdd { char type; uint16_t locate; /* ... */ uint32_t price; };
auto* m = reinterpret_cast<const RawAdd*>(bytes);   // Don't.
```

1. **Byte order is still wrong.** Every field would need swapping anyway.
2. **Undefined behaviour.** No `RawAdd` object exists at that address; the compiler may assume you never do this.
3. **Alignment.** The shares field sits at an odd address. Some CPUs fault or slow down.

Reading byte by byte looks slow but isn't. Compilers recognise the loop and emit one load plus one byte swap. The
safe version costs nothing.

## 5. The parser loop

`Parser::run` (`engine/itch/reader.hpp`) in plain steps:

```mermaid
flowchart TD
    A{"Any bytes left?"} -- no --> C[Complete]
    A -- yes --> B{"2 bytes for<br/>the length?"}
    B -- no --> T[Truncated]
    B -- yes --> D{"Whole message<br/>present?"}
    D -- no --> T
    D -- yes --> E{"Exact length<br/>for this type?"}
    E -- no --> X[Malformed]
    E -- yes --> F[Decode, call the handler] --> A
```

**One length check makes everything safe.** Once the parser knows an `A` message has exactly 36 bytes, every fixed
offset in `decode.hpp` is inside the buffer, so the decoder itself needs no checks.

**Why stop at the first bad message instead of skipping it?** Suppose you skip one add order. Later its delete
arrives: unknown order. Its price level is short by its size, and every queue position behind it is wrong for the rest of the day.
A stopped replay is obvious. A slightly wrong book isn't.

## 6. Static dispatch: calling the handler without a virtual call

In Java you'd write an interface `ItchHandler` and let the JVM find the method. The C++ equivalent is a `virtual`
function: load the object's table pointer, load the function address, jump. That's cheap once, but at about 11 ns per
message it matters, and worse, the compiler can't see through it to **inline**.

Here `run` is a template:

```cpp
template <std::derived_from<NullHandler> Handler>
ParseResult run(Handler& handler) const { /* ... */ handler.on_add(decode::add_order(m)); }
```

The compiler generates a separate copy of `run` for each handler type and knows exactly which `on_add` is meant. It
can paste the body in, and if the handler ignores a message type, it can drop the decoding as well.

| | Static (template) | Dynamic (`virtual`) |
|---|---|---|
| Chosen | At compile time | At run time |
| Inlining | Yes | Rarely |
| Cost | Longer compile, more machine code | An indirect jump per call |
| Choose the handler while running? | No | Yes |

`NullHandler` gives empty defaults so a handler defines only what it needs. Its functions are deliberately **not**
virtual: a derived class *hides* them. So never call through a `NullHandler&`; you'd reach the empty versions.

> Java's JIT often does this trick for you at run time, by noticing that only one implementation is ever used. C++
> makes you ask for it, and then guarantees it.

## 7. How it's tested

| Test | What it proves |
|---|---|
| Encode, then decode every message type | Each field comes from the right bytes. The encoder shares no code with the decoder, so a wrong offset can't cancel itself out |
| Cut the data at **every** byte | Truncation is always reported, and nothing is read past the end. ASan turns one extra byte into a crash |
| Wrong length for the type | Rejected as malformed |
| Length of zero | Doesn't loop forever |
| Random corruption | Never crashes, whatever the bytes |

**Do the tests work?** Four bugs were planted in a scratch copy, one at a time:

| Planted bug | Caught by |
|---|---|
| Length check forgets the 2-byte prefix | ASan: heap-buffer-overflow |
| Length read with only 1 byte left | ASan: heap-buffer-overflow |
| Participant field read one byte early | 1 failing test |
| Buy and sell swapped | 3 failing tests |

## 8. Results, and a benchmark lesson

| Measurement | Result |
|---|---|
| Parse only (data already in memory) | **88.6 M messages/s**, about 11 ns each |
| From disk | 16.1 M messages/s |

The same code differs by 5×. The file doesn't fit in free memory, so "from disk" mostly measures the SSD.

The first theory was that the `MADV_SEQUENTIAL` hint made the OS throw pages away too early. Measuring with and without it
showed the opposite: the hint helped slightly. The theory was wrong, so the hint stayed, and a second benchmark was
added that loads each chunk with the clock stopped. **Always know what a benchmark is really timing.**

A related trap: the benchmark's handler adds up every decoded number. If nothing used the fields, the compiler would
delete the decoding and report a wonderful, meaningless speed.

## 9. Study questions (with answers)

**Q1. How do you know the parser never reads past the end?**
<details><summary>Answer</summary>

Two arguments. By design: the frame must fit in the remaining bytes, and the length must be exact for the type, before
any field is read. By test: every prefix of a stream containing each message type is parsed under ASan, with the buffer
allocated at exactly that size, so one byte too far crashes. Planting an over-read confirmed that the test notices.
</details>

**Q2. Why does the filter compare the locate rather than the symbol?**
<details><summary>Answer</summary>

Most messages don't contain the symbol at all; `D` has only the locate and the order id. Comparing a 2-byte number is
also cheaper than comparing 8 characters.
</details>

**Q3. When would you choose a virtual function here instead?**
<details><summary>Answer</summary>

If the handler had to be chosen while running, for example from a plugin or a config file, or if the callback did so
much work that the call cost disappeared.
</details>

---

# M2: The order book and full-day validation

**Status:** done (2026-12-26). All 5,822,741 executions matched an order in the rebuilt book. 70 tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **bid / ask** | A waiting buy order / sell order. Also the best price on each side |
| **spread** | Best ask minus best bid |
| **mid** | Halfway between them |
| **price level** | All orders on one side at the same price |
| **depth** | How many shares wait at each level |
| **FIFO** | First in, first out: a normal queue |
| **shares ahead** | Shares in front of an order at its own price |
| **crossed / locked** | Bid above ask / bid equal to ask. Impossible in normal trading, because they'd have matched |
| **halt** | Trading in one stock is stopped. Orders are still accepted, but not matched |
| **invariant** | Something that must always be true |
| **iterator** | A pointer-like handle to an element in a container |

## 1. Price-time priority

**Real:** AAPL's book at 10:00:00, best levels in the middle:

```
orders   shares        bid | ask          shares orders
     1      100   286.8300 | 286.8600          1      1
     1      100   286.8200 | 286.8700        100      1
     2      200   286.8100 | 286.8900        100      1
     1      100   286.8000 | 286.9000        100      1
     3      400   286.7900 | 286.9100        100      1
```

The spread is 3 cents. If you send "buy 50 shares now", you get 1 share at 286.86 and 49 at 286.87. You ate the first
level and moved the price.

Who trades first follows two rules:

1. **Better price first.** A buyer at 286.83 trades before one at 286.82.
2. **At the same price, earlier first.** That's the FIFO queue.

The second rule is why **being early is worth money**, and why this project exists. An order at the back of a long
queue fills only when everyone ahead has filled or left, which often means the price is about to move *through* that
level, against you.

## 2. A real order's life

**Real:** one AAPL sell order for 100 shares, 30 December 2019, traced with this project's own code:

```
10:01:09.880552564   add      sell 100 @ 287.0200                     0 shares ahead
10:01:10.085660107   replace  now id 41127849 @ 287.0000              0 ahead
10:01:10.145541346   replace  now id 41128833 @ 286.9800              0 ahead (was 1st of 200 shares)
10:01:10.201098978   execute  100                                     gone
```

The seller wants out and lowers the price twice, 2 cents at a time, until a buyer takes it. The whole story takes
**0.32 seconds**. Look at the second replace: 100 other shares had already queued behind this order at 287.00. By moving, the
seller gave up first place there. Here it didn't matter, because it became first at a better price.

## 3. Why a replace loses its place, but a partial cancel doesn't

| Change | Queue position | Why |
|---|---|---|
| Partial cancel (`X`) | Kept | You only want less. Nobody behind you is harmed; they move closer |
| Replace (`U`) | Lost, even at the same price | You could now want more, or a different price. Keeping your place would let you jump the queue |

Imagine being allowed to keep it. Everyone would join the queue with 1 share, wait to reach the front, then replace it
with 10,000. Queue position would mean nothing.

In code, `replace` is literally *erase the old order, add the new one at the back*. ITCH's replace message doesn't
repeat the side, so the book takes it from the old order.

## 4. The data structure

`engine/book/order_book.hpp`. Three containers, each chosen for one job:

```
bids_ : map<Price, Level>                          lookup_ : unordered_map<OrderId, Location>

  286.81   qty 200   [id 4, 100] <-> [id 7, 100]     id 4 -> level 286.81, first node
  286.82   qty 100   [id 9, 100]                     id 7 -> level 286.81, second node
  286.83   qty 100   [id 5, 100]                     id 9 -> level 286.82, first node
     ^                                               id 5 -> level 286.83, first node
     best bid = last level
```

| Need | Container | Cost |
|---|---|---|
| Levels sorted by price, best one quickly | `std::map` (balanced tree, like `TreeMap`) | O(log levels) |
| Queue where the middle can be removed | `std::list` (doubly linked, like `LinkedList`) | O(1) |
| Order by id | `std::unordered_map` (like `HashMap`) | O(1) average |

**How a cancel is O(1).** The lookup stores an *iterator*: a direct handle to the order's node in the list. So a cancel
is: hash the id, follow the handle, unlink the node, subtract from the level's total. No searching. Java's
`LinkedList.remove(Object)` has to walk the list because it doesn't give you such a handle.

**Why does this work with `std::list` but not `std::vector`?** Removing from the middle of a vector shifts everything
after it, so stored handles would point at the wrong order. A list never moves its nodes.

**The careful part.** Three containers describe the same orders, so every operation must update all three. An erase
removes the order from the queue, reduces the level's total, removes the level if it's now empty, and removes the
lookup entry. Forgetting one is exactly the kind of bug section 7 hunts for.

**Small decisions worth knowing**
- *Level totals are 64-bit.* Two orders of 4 billion shares overflow 32 bits.
- *`twice_mid()`, not `mid()`.* The mid of 286.83 and 286.84 at 4 decimals is fine, but sub-penny prices can fall between two
  integers. Bid + ask is always exact.
- *Replace checks everything first.* A refused replace must not have already deleted the old order.
- *Operations return a `BookResult`*, not an exception. A refused operation changes nothing.

This version is meant to be **right, not fast**. Every order is a separate heap allocation, scattered in memory. M3
replaces it and uses this one as the referee.

## 5. BookBuilder: from messages to books

`engine/book/book_builder.hpp` is a parser handler with one book per stock.

```mermaid
sequenceDiagram
    participant P as Parser
    participant BB as BookBuilder
    participant B as OrderBook (one stock)
    P->>BB: on_execute(locate 13, id 41128833, 100)
    BB->>B: is this order next to trade?
    BB->>B: execute(id, 100)
    B-->>BB: Ok, UnknownOrder or NotEnoughQty
    BB->>B: is_crossed()?
    BB->>B: every Nth change: find_corruption()
```

Books sit in an array indexed by stock locate, because locates are small and dense. No hashing needed.

## 6. How do you know the book is right?

There's no answer file. So we use the data against itself: **the exchange can only execute an order that exists.** If a
rebuilt book is missing an order, has the wrong size, or has it at the wrong price, some later execution won't fit.

| Check | When | Result over the full day |
|---|---|---|
| The executed order exists, has enough shares, at an allowed price | Every `E` and `C` | **0 failures of 5,822,741** |
| Every cancel, delete, replace and add is accepted | Every message | 0 refused |
| Book not crossed in normal trading | Every message | 0 |
| Lookup, queues and totals agree | Every 10,000th change per book, plus the end | 0 corrupt in 32,297 checks |
| No orders left at the end of the day | End | 0 left |

Fully checking a book walks every order in it, so it can't run after each of 260 million changes. The debug build
checks after every change. For one stock, AAPL, that was also done on the full real day: 1,512,179 changes, 0 problems.

The last row is stronger than it looks. Every one of 118 million added orders was accounted for: deleted, cancelled or
filled.

## 7. The property test

`tests/book/order_book_property_test.cpp` makes up random operations, applies them to the real book and to a
**reference book** (`reference_book.hpp`), and compares everything after each step. 100,000 sequences of 40 steps.

The reference is deliberately stupid: one vector of orders, searched from the start every time. No lookup, no levels,
no cached totals, so it can't share a bookkeeping bug with the real one.

**Why only 20 ids and 6 prices?** With realistic ranges, random operations would almost never touch the same order
twice. A tiny range forces the interesting cases: emptied levels, exact fills, reused ids, unknown ids.

**What it proves:** two very different programs agree on 4 million random steps. **What it doesn't:** that both understand
ITCH correctly. If I'd believed a partial cancel loses its place, both books would be wrong together. The real
data covers that gap, and that's why both kinds of test exist.

**Planted bugs.** Six were tried, each in a scratch copy. All were caught:

| Planted bug | Failing tests |
|---|---|
| New orders join the *front* of the queue | 7 |
| A locked book isn't reported as crossed | 4 |
| Empty price levels are kept | 3 |
| Level total not reduced on delete | 1 |
| Any crossing after a halt is excused, even a new one | 2 |
| Price tolerance slightly too wide | 2 |

## 8. The first full run failed: a detective story

The first replay of the full day reported **95,739 bad-price executions** and **8,649 crossed books**. Either the book was
wrong, or the checks were. The plan's rule is *never change a test just to make it pass*, so each had to be explained first.

**Clue 1: crossed books.** Every crossing *began* in a stock that was halted or paused. In a halt the exchange accepts
orders but doesn't match them, so buyers and sellers pile up past each other. Trading restarts with an **auction** that matches
the pile at one price. 22 such auctions occurred; the slowest cleared its crossed book in 1.2 ms. During normal trading, not one book crossed.

**Clue 2: bad prices.** All of them were `C` messages, 95,739 of 99,917, and all were within one cent of the displayed
price. That fits NASDAQ orders that are *displayed* one tick away from the price they truly accept, to avoid locking another
exchange's quote.

So the checks held a wrong assumption. They were made **more precise, not weaker**: crossing is excused only if it began
in a halt, and only for 100 ms after trading resumes; the price may be off by at most one tick. Tests cover both sides
of each limit.

**What's still unexplained.** 10,565 executions (0.18% of `E` messages) hit an order that was at the best price but not
first in line, mostly just after the open. ITCH doesn't say why. It's counted and reported, not hidden, because M4
relies on queue order: the queue model is very good, not perfect.

## 9. Results

| | |
|---|---|
| Messages replayed | 268,744,780 |
| Failed checks | 0 |
| Time | 204 s, 1.3 M messages/s, about 760 ns per message |

The parser alone needs 11 ns of those 760. Nearly all the time is the book and its checks. That is M3's job.

## 10. What M2 doesn't do
- It isn't fast, on purpose.
- Hidden orders don't appear in the book; ITCH reveals them only when they trade (`P`).
- It hasn't been run on Linux yet.
- One day of data, one exchange. Other US exchanges had their own books for the same stocks.

## 11. Study questions (with answers)

**Q1. How do you cancel an order in O(1)?**
<details><summary>Answer</summary>

A hash map goes from order id to a handle on the order's node in its level's linked list. Unlinking a node from a doubly
linked list is O(1), and the level's total is adjusted by subtraction. One exception: if the level becomes empty, it's
removed from the tree. Because the lookup also stores the level's position, even that is amortised O(1).
</details>

**Q2. If the reference book is obviously correct, why not use it?**
<details><summary>Answer</summary>

Every operation scans all live orders. Fine for 20 orders, hopeless for hundreds of thousands across 268 million messages.
</details>

**Q3. Your check found 8,649 crossed books. How did you decide the book wasn't wrong?**
<details><summary>Answer</summary>

By looking at when each crossing began. If the book were wrong, crossings would be spread across the trading day. All
began in halted or paused stocks and vanished within about a millisecond of the restart auction, which is how a halt is
supposed to look. And the executions still matched every order. The check was then narrowed to exactly that case, with
a test that a new crossing right after a halt still counts as a violation.
</details>

**Q4. Is 0 failures out of 5.8 million proof?**
<details><summary>Answer</summary>

Strong evidence, not proof. An execution checks only the order it touches. An error in an order that's never executed
would have to show up another way: as a refused cancel or delete, a crossed book, or an order left at the end. All of
those were also zero.
</details>

**Q5. Why must the order book not match orders itself?**
<details><summary>Answer</summary>

The exchange already did. ITCH reports the result. If our book matched too, each trade would be applied twice. It also
means a crossed book is a useful alarm, rather than something our code silently "fixes".
</details>

---

# M3: Making the book fast

**Status:** done (2026-12-27). About 6 times faster, no heap allocation, and the same answers. 95 tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **hot path** | The code that runs for every message |
| **cache miss** | The data wasn't in the CPU's fast memory and had to come from RAM: around 100 ns |
| **pool** | One big block of memory, handed out in equal slots |
| **slot** | An order's place in the pool: a 4-byte number used instead of a pointer |
| **intrusive list** | A linked list whose links are stored inside the items |
| **open addressing** | A hash table kept in one array, where a taken place means "try the next" |
| **ladder / window** | An array with one place per price tick, around the best price |
| **p99** | The time that 99% of messages beat |

The [M3 prerequisites](prerequisites) explain each from zero. This chapter tells what happened.

## 1. The result

**Real,** the full day, without validation checks:

| | Simple book (M2) | Fast book (M3) |
|---|---|---|
| Messages per second | 1.54 M | **9.8 M** |
| p50 | 500 ns | 42 ns |
| p99 | 2,416 ns | 834 ns |
| p99.9 | 4,041 ns | 2,291 ns |
| Heap allocations after warm-up | 315 million | **0** |

![p99 after each change](images/p99_by_change.png)

## 2. Measure before touching anything

M2's number, 1.3 M messages/s, mixed three things: parsing, the book, and all the checks. `tools/book_bench.cpp` separates them. It copies the
data into memory with the clock stopped, then times only the book.

The first surprise: without the checks the old book reached only 1.54 M. **The checks weren't the problem.** The book was.

Then a profile, with the `sample` tool that comes with macOS. About a quarter of the time was in `malloc` and `free`. Most of the rest was in `add`, `erase` and the hash
table, simple functions that shouldn't be slow unless they're waiting for memory.

## 3. The changes, one at a time

Each was tested and measured on the first 1.5 GB before the next began.

| Change | M msgs/s | p99 (ns) | Kept |
|---|---|---|---|
| Starting point | 1.7 | 2,625 | |
| 1. Nodes from a pool | 2.7 | 2,042 | yes |
| 2. Queue links inside orders | 2.6 | 2,208 | yes, but no gain |
| 3. Hash table in one array | 3.6 | 1,750 | later replaced |
| 4. Price levels in an array | 5.3 | 1,083 | yes |
| 5. Order ids index a flat array | 9.3 | 917 | yes |
| 6. Remaining memory set aside up front | 9.0 | 1,000 | yes, for the last 3 allocations |

**Change 2 didn't help, and that's a result.** It also moved all stocks into one shared hash table, so any gain was probably eaten by a much bigger table missing the cache more often. It stayed because
changes 3 and 5 need orders to have slot numbers.

## 4. The id lookup: my theory was wrong twice

NASDAQ gives out order ids in rising order, so orders added together have neighbouring ids. It seemed clever to keep them neighbours in the hash table too.

| Where an id goes | M msgs/s | p50 | p99.9 |
|---|---|---|---|
| Scattered by multiplying | 3.6 | 208 ns | 3,250 ns |
| In id order | 2.3 | **84 ns** | **47,375 ns** |
| Groups of 8 kept together | 3.5 | 167 ns | 2,833 ns |
| No hashing: one place per id | **6.0** | 42 ns | 4,625 ns |

*In id order* made the usual case quick and the worst case awful. Long runs of taken places formed, and a search that lands in one must walk to its end. **The median alone looked like a win; p99.9 showed why it wasn't.**

So I tried keeping only small groups together. That didn't beat plain scattering either.

The last row uses no hashing at all: an array with one 4-byte place for every possible id. At that point it had the best throughput but a worse p99.9, and it costs 1.2 GB, so it was put aside. After change 4 removed the
tree, it was tested again and won on everything: 9.3 M against 5.3 M. **The order of changes matters: a slow part can hide the benefit of another.**

## 5. The price ladder

`engine/book/price_ladder.hpp`. For each side, an array of 512 levels around the best price, one per tick:

```
asks, best 10.02:

place:    ...  128      129      130      131  ...  511   |   map for the rest
price:         10.02    10.03    10.04    10.05           |   25.00, 199,999.00, ...
shares:        200      400      0        150             |
bitmap:         1        1       0         1              one bit per place
```

- **Finding a level** is arithmetic: ticks between the price and the first place.
- **The next best price** after a level empties: look for the next 1 in the bitmap. One CPU instruction examines 64 places.
- **Too far away?** Those few go to a `std::map`, as before. Slow, but right. Prices between ticks would go there too, but the day had none in 140 million.
- **The market moves?** When a new best price falls outside the array, the window moves to it.

**One trick removes half the code.** For asks, lower is better; for bids, higher. Negate bid prices and lower is better for both. That number is called the *rank* in the code. So there's one `PriceLadder`, not two mirrored copies in which a fix could be forgotten.

**Two tick sizes.** Below $1 a tick is a hundredth of a cent, above it's a cent. The function `tick()` numbers all of them in one line: 0 to 10,000 below $1, then one per cent.

## 6. The shape of the new book

```
BookStorage (one, shared by all stocks)
   index:   id 8881 -> slot 2                     flat array
   orders:  [slot 0][slot 1][slot 2][slot 3]...   pool of 32-byte orders, linked by slot number
   far_levels                                     memory for the maps

FastOrderBook (one per stock)
   bids_, asks_ : PriceLadder     each level: first slot, last slot, total shares, number of orders
```

A cancel is now: `index[id]` → the order → two neighbours → the level. No tree, no hashing, no freeing.

**The cost of sharing.** One lookup for all stocks means stock A's book could find stock B's order. So every order records its `owner`, and `slot_of` checks it.

## 7. Zero allocations, proven

`tests/book/allocation_test.cpp` replaces `operator new` with a version that counts. The first run failed with **1** allocation: the pool for far-away levels asks for more memory whenever there's a new record number of them. The fix was to
give it its memory at the start. The test wasn't loosened. `book_bench` counts too: 0 over the full day after warm-up.

## 8. Is it still right?

- Every order book test runs on both books.
- The property test got **wider prices**: across $1, between ticks, and beyond the window. The old six prices would never have moved the window.
- The full day with every check on: 0 failures in 5,822,741 executions, and the output matches the old book's exactly, apart from the time.

**Planted bugs: 7.** Five were caught at once. The other two were the useful ones:

| Not caught | What it meant |
|---|---|
| Accept an order belonging to another stock | A missing test. Added |
| Stop too early when moving the window | The condition could never matter. It was removed, which made the code simpler |

## 9. A strange hang

One experiment asked for levels aligned to 32 bytes. The program finished its work and then hung for minutes. A sample of the running program showed it freeing memory: the C++ library's pool treats unusually aligned objects as special and
searches a long list for each one freed. So the experiment was measuring the library, not the layout. It was redone with plain padding, which made no difference.

## 10. What it doesn't tell us

- **Cache misses weren't counted.** That needs `perf` on Linux. The explanations fit the timings but aren't proven.
- The clock moves in 42 ns steps, so a p50 of 42 means "one step or less".
- Runs vary by 10 to 20%, on a laptop on battery.
- Mispredicted branches weren't looked at, so nothing was changed for them.

## 11. Study questions (with answers)

**Q1. Which change helped most, and which surprised you?**
<details><summary>Answer</summary>

Most: the flat array for order ids, from 5.3 to 9.3 M messages/s. The surprise: keeping ids in order inside a hash table improved the median and wrecked p99.9, 47 µs, because of long runs of taken places.
</details>

**Q2. Throughput rose 6 times, but p99.9 less than 2 times. Why?**
<details><summary>Answer</summary>

The common work got much cheaper. The rare slow messages are probably ones that touch memory nobody has used recently, such as a quiet stock or an old order. Those still go to RAM, however good the code is.
</details>

**Q3. When would the flat array be the wrong choice?**
<details><summary>Answer</summary>

When ids aren't small and dense: random ids, or a feed that puts a date in the high digits. Or when 1.2 GB is too much. Then use the scattered hash table.
</details>

**Q4. Why keep the slow book?**
<details><summary>Answer</summary>

It's the referee. The fast book has windows, bitmaps and shared memory, all places for bugs. The simple one has almost nothing to get wrong, and the exchange's data confirmed it.
</details>

**Q5. Why not just make the window huge and drop the map?**
<details><summary>Answer</summary>

Some orders are at absurd prices, up to $199,999.99. An array reaching that far, for 8,906 stocks, would be enormous. And 2,048 places gave no reliable gain over 512.
</details>

---

# M4: The backtester

**Status:** done (2026-12-27). A strategy can now trade against a real day, and its orders wait in the real queue. 139 tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **fill** | One of our orders trades, fully or partly |
| **fill model** | The rule that decides when that happens |
| **ahead** | Shares that must trade or leave before ours can |
| **resting order** | An order waiting in the book |
| **ack** | The exchange's answer: accepted, refused, or cancelled |
| **maker / taker** | We were waiting / we traded on arrival |
| **mid** | Halfway between best bid and best ask |

The [M4 prerequisites](prerequisites) explain each from zero.

## 1. The result

The same simple strategy, run twice on the same day. It bids for 100 shares at the best price every 10 seconds, and cancels after 5.

| Stock | Shares ahead (median) | Naive: filled | Queue-aware: filled |
|---|---|---|---|
| AAPL | 200 | 52.0% | **45.4%** |
| INTC | 1,800 | 21.4% | **17.3%** |
| BAC | 12,337 | 14.1% | **10.0%** |
| SIRI | 74,295 | 3.9% | **0.3%** |

**The longer the queue, the bigger the lie.** SIRI costs $7 and moves a cent at a time, so everyone waits at the same price. The naive model fills 13 times too many bids there.

## 2. The parts

```mermaid
flowchart TB
    EV["One stock's events, in memory"] --> SIM
    subgraph SIM["Simulation: the clock and all delays"]
        EX["Exchange: real book + our orders + fill rules"]
        SEEN["The strategy's own copy of the book"]
    end
    SEEN -- "after data delay" --> ST["Strategy"]
    ST -- "orders, after order delay" --> EX
    EX -- "acks and fills, after response delay" --> ST
    SIM --> R["RunResult: orders, acks, fills, P&L"]
```

| File in `engine/backtest/` | Job |
|---|---|
| `market_event` | Loads one stock's day into memory, once, for many runs |
| `simulator` | Moves the clock and delivers everything on time |
| `exchange` | Decides when our orders trade. Knows nothing about delays |
| `queue_position` | Counts the shares ahead of one order |
| `strategy.hpp` | What a strategy can see (`BookView`) and do (`OrderGateway`) |

## 3. The clock

`Simulation::run` has three sources of events and always takes the earliest:

1. The next market event, as it happens at the exchange.
2. The next market event, as it reaches the strategy. The same list, read later by a second position in it.
3. Our own waiting events, in a priority queue: an order arriving, an ack coming back, a timer.

**At equal times they go in that order.** So we never win a tie, and two runs always give the same result.

## 4. Our place in the queue

When our bid arrives, `QueuePosition` writes down the id and size of every order already there. After that:

| Event at our price | What happens to us |
|---|---|
| An order ahead trades or is cancelled | We move up |
| An order behind us is cancelled | Nothing |
| An order ahead is replaced | It loses its place, so we move up |
| An order behind us trades, and nobody is ahead | In reality we were first: **that's our fill** |
| An order behind us trades, though some are ahead | Out of turn (0.18% of executions). We claim nothing |

**Real,** AAPL at 09:40:20. Our bid for 100 at $286.84 joined behind 200 shares. The market touched the price 62 ms later, so the naive model filled us completely. In the
queue-aware run everyone ahead left or traded, the count reached 0, and nobody sold us anything. After 5 seconds we cancelled with nothing.

## 5. Two more ways to be filled

The plan had only "shares trade at our price". That misses a case. Say the best bid is 10.00 and we bid 10.01, alone:

- **Through.** Someone sells to the bid at 10.00. They'd have sold to us first, at a better price. So we're filled.
- **Incoming.** Someone offers to sell at 10.01. In the history that offer joined the book, since nobody was bidding 10.01. With us there, it would have traded.

Without these rules, a bid alone at its price could never fill. In AAPL's run, they explain more than half of the bid fills. The `reason` column in `fills.csv` names the rule each time.

## 6. Guessing about cancels

Without order ids you see only that 100 shares left the level. Were they ahead of us? We can measure how good each guess is:

| Stock | None ahead | **Exact** | Proportional | All ahead |
|---|---|---|---|---|
| AAPL | 45.1% | **45.4%** | 45.5% | 46.3% |
| BAC | 9.9% | **10.0%** | 10.2% | 11.2% |

*Proportional* is very close. *All ahead* is too kind. The truth lies between *none ahead* and *proportional*, which suggests that more cancels come from behind us than an even spread would give.

## 7. Making look-ahead impossible

The strategy never touches the real book. It has its **own copy**, which receives each message only after the data delay. There's no future in it to find.

The strongest test, `ChangingTheFutureDoesNotChangeThePast`: take two days that are identical until noon, say, and different after. Everything the strategy sees and does must be identical until then. If any
information leaked backwards, the two runs would differ.

## 8. How it's tested

- **Small made-up markets** with known answers, including the examples from the lesson.
- **A real queue as referee.** `exchange_property_test.cpp` runs 100,000 random sequences through two tiny matching engines. One never heard of us, like history. The other really has our order in its queue. The simulator sees only the
  first, and must work out exactly what happened in the second. It does, after every step.
- **16 planted bugs, all caught.** One needed a new test: rounding down meant that small cancels in big queues never counted.

**A bug the tests found.** The P&L for second 1 was written down only when the next market event came along, by which time a later fill had already changed it. Now `advance` records what's due *before* the clock moves.

## 9. Two results that looked wrong

**50 µs of delay changed nothing, to the cent.** That smelled like a delay that wasn't applied. But the log showed every order arriving exactly 50 µs late. So I counted: only 8 AAPL messages all day fell within 50 µs of the strategy's fixed decision
times, and none moved the best bid. The strategy races nobody, so being late costs nothing. A strategy that *reacts* should be different. M6 will test that.

**The naive total loss was sometimes smaller, sometimes bigger.** This strategy loses on every round, so more fills can mean more losses. Per share the picture is clear:

| Stock | Naive | Queue-aware |
|---|---|---|
| AAPL | −2.97 cents | **−3.68** |
| BAC | −0.74 | **−1.01** |

Honest fills are fewer *and* worse. When the price is about to rise, the people ahead take the few shares on offer. When it's about to fall, everyone gets filled, including us. That's adverse selection, measured.

## 10. Linux found what the Mac didn't

The first push of M1 to M3 failed on Linux. The engine was fine. The test that counts allocations replaces `operator new`, but not its rarely used *nothrow* version. Linux's `stable_sort` uses that one, so memory came from one allocator and
went back to another. The Mac's library and sanitizer never showed it.

Then the sanitizer became 1,000 times slower on Linux. A small program that only compared two numbers with `<=>` did the same, so it was the compiler's sanitizer, not our code. That one check now runs on the Mac instead.

## 11. How each model is wrong

| Model or choice | Error | Pushes P&L |
|---|---|---|
| Naive | Ignores the queue; market orders never walk the book | **Up**, per share |
| Queue-aware: hidden trades never fill us | Some would have | Fewer fills. Direction depends on the strategy |
| Queue-aware: out-of-turn trades never fill us | The same | The same, tiny |
| Both: nobody reacts to us | Large orders would move the price | **Up**, more with size |
| Both: shares we take are still there afterwards | We could take them twice | **Up**, for rapid market orders |

## 12. Study questions (with answers)

**Q1. An order behind us trades. Why can that be our fill?**
<details><summary>Answer</summary>

History was made without us. If nobody is ahead, those shares went to the first person in line. With us there, that's us.
</details>

**Q2. Why does the strategy need its own copy of the book?**
<details><summary>Answer</summary>

It must see the market as it was one data delay ago. A separate book holds only what has arrived, so looking ahead is impossible rather than forbidden.
</details>

**Q3. Why is the gap 1.15 times for AAPL but 13 for SIRI?**
<details><summary>Answer</summary>

AAPL has about 200 shares ahead; a few trades clear them. SIRI has 74,000. The price can be touched many times without the queue reaching us.
</details>

**Q4. If you had only level totals, which cancel guess would you use?**
<details><summary>Answer</summary>

Proportional. It was within 0.2 points of the exact answer on three stocks. But that's for bids that wait 5 seconds, on one day.
</details>

**Q5. Why virtual functions here, but not in the parser?**
<details><summary>Answer</summary>

The parser calls its handler 268 million times and knows it at compile time, so inlining pays. A strategy is chosen at run time, and later written in Python.
</details>

**Q6. What does the matching-engine test prove, and what not?**
<details><summary>Answer</summary>

That we work out our fills correctly if everyone else acts as they did. It can't prove that they would have acted the same with us there.
</details>

---

# M5: Python on top

**Status:** done (2026-12-28). Strategies can be written in Python, and every run gives a standard report. 147 C++ and 45 Python tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **extension module** | A compiled library that Python can import |
| **binding** | Code that makes a C++ class usable from Python |
| **trampoline** | A C++ class that passes virtual calls on to Python methods |
| **GIL** | The lock that lets only one thread run Python at a time |
| **zero-copy view** | A NumPy array that shows someone else's memory |
| **mark-out** | How far the mid moved in our favour some time after a fill |
| **drawdown** | The fall from the highest profit so far |

The [M5 prerequisites](prerequisites) explain each from zero.

## 1. The result

A whole strategy, from `python/strategies/join_best_bid.py`, is about 30 lines. The heart of it:

```python
class JoinBestBid(Strategy):
    def on_start(self, gateway, book):
        self.gateway, self.book = gateway, book
        gateway.set_timer(self.next_round)

    def on_timer(self, now):
        ...
        if best := self.book.best_bid:
            self.bid = self.gateway.send_limit(Side.BUY, best, self.qty)
```

Running it on AAPL's real day gives **−$3,892.16, the same to the cent as the C++ version in M4**. And one command makes a report:

```
python -m research.backtest data/12302019.NASDAQ_ITCH50 AAPL join out/aapl_join
```

![AAPL dashboard](images/aapl_join_dashboard.png)

## 2. The parts

```mermaid
flowchart LR
    S["Your strategy (Python)"] <--> B["bindings.cpp: trampoline, BookView, gateway"]
    B <--> E["C++ engine (M4)"]
    E --> R["Result: tables"]
    R --> M["metrics.py"] --> P["report.py: picture and table"]
```

| File | Job |
|---|---|
| `python/bindings.cpp` | Compiled into `lobsim._core`. The only file that knows both languages |
| `python/lobsim/__init__.py` | The friendly half: `run()`, tables, `price("190.25")`, `at("9:31")` |
| `python/strategies/` | `JoinBestBid` and `FollowBid`, each with a C++ twin |
| `python/research/metrics.py` | Every number in a report, each a small function |
| `python/research/report.py` | `save_report()`: the dashboard and the table |
| `python/research/backtest.py`, `speed.py` | Programs: one run with a report; the speed comparison |
| `pyproject.toml` | Tells pip to build with CMake |

## 3. One call, step by step

The engine wants to tell the strategy that the book changed:

1. C++ calls the virtual function `on_book_update`. For a Python strategy that lands in `PyStrategy`, the trampoline.
2. Does this strategy define the method at all? Checked once at the start. If not, return at once: no lock, no Python.
3. Take the GIL. The engine runs without it, so other Python threads can work meanwhile.
4. Find the Python method and call it.
5. If it raises, the exception travels through the C++ engine, ends the run, and arrives in your Python code as usual.

## 4. Two objects that could have been dangerous

The strategy keeps `gateway` and `book`. In C++ both are references to things that vanish when the run ends. Python doesn't know that, and would happily use them later: a dangling pointer, from Python.

So Python gets a small object holding a pointer, and the end of every run clears it, even after an exception. Using it later raises "the backtest is over". The planted bug that skips this **crashed Python outright**, which shows
what the check is worth.

**The depth arrays.** `book.bid_prices` is a NumPy view of C++ memory: read-only, and it keeps its owner alive. The plan said zero-copy. That's only half possible: the book is a tree, and NumPy needs numbers side by side. So C++ first
copies 10 levels into a flat array, and NumPy looks at that. What's avoided is a Python object per number.

## 5. Your orders, without looking ahead

`gateway.open_orders` shows your orders and `shares_ahead`. This is easy to get wrong: the engine knows the *true* queue position now, but with a delay you couldn't.

- A fill counts only once you've been **told** of it.
- A change of `shares_ahead` travels with the market data, equally late.
- Two messages can carry the same time. After hearing the first, you must not know the second. So each change also remembers how many messages come before it. A test has exactly this case.

## 6. What Python costs

AAPL, 1.52 million events, median of 7 runs:

| Strategy | Called | Seconds | Events/s |
|---|---|---|---|
| None | | 0.39 | 3.9 M |
| `follow` in C++ | Every change | 1.39 | 1.10 M |
| `follow` in Python | Every change | 2.71 | 0.56 M |
| Arithmetic on 10 levels, Python | Every change | 5.03 | 0.30 M |
| Arithmetic on 10 levels, Python | At most every 1 ms | 2.23 | 0.68 M |
| Arithmetic on 10 levels, Python | At most every 100 ms | 0.96 | 1.58 M |

**About 0.9 µs per call** for the small strategy: (2.71 − 1.39) s ÷ 1.51 million calls. The one that reads arrays costs about 3 µs.

**1 ms helps less than you'd think.** It cuts 1.51 million calls to 603,000, not to a few thousand, because AAPL often has quiet milliseconds with a single change. So every change is the default, and a whole day still takes seconds.

## 7. Reading a report

**Mark-outs answer a question P&L can't: when does the money go?** AAPL, `join`, cents per share for the bids that filled:

| After the fill | At once | 10 ms | 1 s | 10 s |
|---|---|---|---|---|
| Naive | **+0.47** | −0.55 | −1.20 | −1.22 |
| Queue-aware | **−0.39** | −1.10 | −1.73 | −1.69 |

A waiting bid buys below the mid, so it should start ahead. The naive model says it does. **Honestly simulated, the average fill is behind from its first instant**, because it often happens as the price level breaks. By 10 ms, most of
the damage is done. Nobody reacts by hand in 10 ms.

**Sharpe: −324 ± 16.** Is that real? Yes: it's 20 errors away from zero. This strategy pays the spread about 170 times an hour, so it loses steadily. But look at the ±16. It's the same for *every* one-day test:

```
the ratio per minute is uncertain by about 1 / √390
per year: √98,280 / √390 = √252 = 15.9
```

So a one-day Sharpe of 10, which would be sensational, can't be told apart from zero. The report prints this error next to the number.

## 8. Latency finally matters

In M4, 50 µs changed nothing, since `join` acts on a clock. `FollowBid` reacts: it keeps a bid at the best price, and moves it whenever that price moves.

| AAPL, queue-aware | No delay | 50 µs each way | 1 ms each way |
|---|---|---|---|
| Result | −$3,380 | **−$5,184** | **−$10,051** |
| Shares filled of those bid | 4.0% | 5.1% | 9.2% |

**Slower means more fills, and that's the problem.** When the price is about to drop, you want to cancel. If your cancel is late, someone sells to you first. The extra fills are the ones you were trying to avoid.

## 9. How it's tested

- **Both languages must agree.** Two strategies, each in Python and C++, with both fill models, with and without delays and sampling: every table identical. On AAPL's real day too.
- **Metrics by hand.** Tiny examples whose answers you can work out on paper, such as those in the lesson.
- **No market data needed.** `itch_file.py` writes small ITCH files, so this runs in Linux CI.
- **Under the memory checker.** The Python tests also pass with ASan built into the module. That's a manual step on the Mac, not part of CI.
- **27 planted bugs.** One got through: a strategy used twice remembered its last run. Another was stopped by the compiler before any test could see it. Both now have a test, and all 27 are caught.

**Things that went wrong.** The install failed because pybind11's symbol-stripping step can't handle a path with parentheses, like "iCloud Drive (Archive)"; it's switched off. And the first inventory chart sampled once a second, so `follow`, which holds shares for microseconds,
seemed to hold none. It's now calculated exactly from the fills.

## 10. What it doesn't do

- **No strategy here makes money**, and none is meant to. M6 brings a real one.
- **Mark-outs use NASDAQ's own mid price**, and ignore fees.
- **Threads don't speed up Python strategies**, because of the GIL. Use processes. C++ strategies do run in parallel threads.
- **One day of data**, as before.

## 11. Study questions (with answers)

**Q1. Why does the trampoline take the GIL, instead of holding it for the whole run?**
<details><summary>Answer</summary>

Most of a run is C++ that needs no Python. Without the lock, other threads can use it meanwhile, and C++ strategies can run in parallel.
</details>

**Q2. Why is `shares_ahead` delayed, when the engine knows the exact value?**
<details><summary>Answer</summary>

In reality you'd work it out from the market data, which reaches you late. Showing the current value would be looking ahead.
</details>

**Q3. `book.bid_prices` is a view. What are its two dangers, and what's done about each?**
<details><summary>Answer</summary>

The memory could vanish: the array keeps its owner alive. The numbers change later: that can't be prevented, so copy what you keep. It's also read-only.
</details>

**Q4. Why does a price of `190.25` raise a TypeError?**
<details><summary>Answer</summary>

Prices cross as whole numbers of 1/10000 dollar. Accepting a float would mean rounding silently. `price("190.25")` converts exactly.
</details>

**Q5. A mark-out starts at +0.47 and falls to −1.20 after a second. What happened?**
<details><summary>Answer</summary>

You bought below the mid, then the price dropped past your price: adverse selection.
</details>

**Q6. Why can more latency give a strategy more fills?**
<details><summary>Answer</summary>

Its cancels arrive late. Orders it wanted to pull are still there when the price moves through them. Those are the bad fills.
</details>

**Q7. A friend's one-day backtest has a Sharpe of 12. What do you say?**
<details><summary>Answer</summary>

One day can't show that. The error is about ±16 whatever the strategy. They'd need months of days.
</details>

---

# M6: The market maker experiment

**Status:** done (2026-12-28). The project's main question has an answer. 157 C++ and 65 Python tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **market maker** | Quotes a bid and an offer all the time, hoping to earn the spread |
| **quote** | One of those two orders |
| **inventory** | What it holds. A risk, not a goal |
| **skew / lean** | Moving both quotes to get rid of inventory |
| **reservation price** | The price it would really like to trade around |
| **baseline** | A simple strategy that shows whether the clever one adds anything |
| **standard error** | How far a measured number could be off by luck |

The [M6 prerequisites](prerequisites) explain each from zero.

## 1. The result

Avellaneda-Stoikov on 30 December 2019, without delay:

| | Naive fills | Queue-aware fills | Overstated by |
|---|---|---|---|
| MSFT | **+$485** | **−$232** | $717 ± 138 |
| INTC | **+$606** | **−$38** | $644 ± 102 |

**The same strategy, the same day, the same market. Only the rule for fills differs, and a profit becomes a loss.** The full write-up is [FINDINGS.md](../python/research/FINDINGS.md).

![Profit by fill model](images/maker_profit.png)

## 2. The parts

```mermaid
flowchart TB
    MM["MarketMaker: sends, moves and cancels two quotes, keeps the limit, ends flat"]
    MM --> QB["QuoteBest: at the best bid and offer"]
    MM --> AS["AvellanedaStoikov: measures volatility, asks model_quotes()"]
    QB --> EX["experiment.py: 80 runs"]
    AS --> EX
    EX --> T["Tables: runs, overstatement, robustness"]
    EX --> C["Two charts"]
```

| File | Job |
|---|---|
| `engine/backtest/market_maker` | Both strategies in C++, used for the experiment |
| `python/strategies/market_maker.py` | The same in Python. Results are identical |
| `python/research/experiment.py` | The grid, the differences and the charts |
| `python/research/results/` | Every number, as CSV |

**One class handles the orders, another decides the prices.** Sending and cancelling with delays is the tricky part, and it's the same for both strategies. So it's written and tested once.

## 3. Moving a quote, carefully

Each side is one of three things: nothing, working, or being cancelled. The rules:

1. Nothing there, and a price is wanted: send it.
2. Working, and the wanted price is a cent or more away: cancel. **Don't send the new one yet.**
3. Told that it's gone: now rule 1 applies again.

Why wait? The old order can still fill while the cancel is on its way. With both out, we could buy twice and break the limit. With this rule, 500 shares is a hard limit at any delay. A test checks that on 20 random markets.

At 15:55 it cancels both quotes, waits until both are gone, and only then sells what it holds.

## 4. The formula, on real numbers

```
r = mid − q × γ × σ² × (T − t)
half-spread = γ × σ² × (T − t) / 2 + ln(1 + γ × h) / γ
```

`q` is in lots of 100 shares, `σ²` in cents² per second, `T − t` in seconds. All are measured or known at that moment.

**What's `h`?** The paper has `1 / k`, where k says how quickly fills dry up further out. We'd have to guess k for each stock. Instead `h` is the stock's usual half-spread over the last five minutes. With no risk, the quotes then sit at the usual spread, on any stock.

**Choosing γ without peeking.** The rule was: at midday, one lot should move AAPL's quotes by about a cent. AAPL's σ² is then about 2, with some 14,000 seconds left. So γ = 1 / (2 × 14,000) ≈ 0.00004. This was fixed **before** any profit was calculated.

**It behaves very differently per stock.** σ² at midday is about 2 for AAPL, 0.05 for INTC and almost 0 for SIRI. Early in the day, AAPL's quotes are several cents wide and rarely fill. On SIRI, the model hardly leans at all.

## 5. A rounding trap

The first plan was to round bids down and offers up. For a stock with a 1-cent spread that's a disaster:

```
best bid 35.53, best offer 35.54      mid 35.535
model bid = 35.535 − 0.005 − a tiny bit for risk = 35.5299
rounded down: 35.52      one cent behind everyone, all day
nearest:      35.53      at the best bid
```

So it rounds to the nearest cent, and a tie goes away from the mid.

## 6. Why the naive model is too kind

![Mark-outs](images/maker_mark_outs.png)

The blue line starts lower and stays lower, in all ten panels. The queue explains it:

- **Price about to rise:** few people sell at our bid. Those shares go to the front of the queue. Naive gives them to us.
- **Price about to fall:** the whole level trades. We fill, in both models.

**The queue takes away good fills and leaves the bad ones.**

## 7. The result that didn't fit

On AAPL, the naive model loses *more*: −$12,778 against −$2,745. Doesn't that contradict everything?

No. It trades five times as many shares, and loses on each. Per share it's still the kinder one: −0.55 cents against −0.60. So the careful statement is: **naive fills overstate the profit per share, in 40 of 40 pairs. Whether the total is too high depends on
whether the extra trades win or lose.**

If you say only "naive backtests overstate profit", a good interviewer will ask about a strategy that loses. Now you have the answer, with numbers.

## 8. Is it luck?

The M5 chapter said that one day can't prove a profit. How can one day show this gap?

Because the two runs share the market. If INTC jumps at 11:20, both feel it. Subtract one from the other, minute by minute, and most of that noise is gone. What remains is the effect of the fill rule, and how much it varies gives the error: 644 ± 102.

It's like testing two tyres on the same car, on the same road, in the same rain. But it's still **one road**. The gap is certain for this day, not for every day.

BAC and SIRI: at most 1.4 errors. The direction fits, the evidence is weak, and the write-up says so.

## 9. Queue or delay?

On MSFT and INTC, switching the fill model costs $482 to $952. Going from 0 to 200 µs costs $269 to $779. Roughly equal.

Late quotes also change character: at 200 µs, up to 15% of INTC's volume comes from quotes that arrive after the price has moved, trade at once, and pay the spread instead of earning it.

## 10. How it's tested

- **The formula** against the lesson's example, worked by hand.
- **Promises on random markets, at three delays:** never past the limit, no quote before the start, flat at the end.
- **Python and C++ give identical results**, though the formula uses floating point. That needs one compiler setting: normally the compiler may join a multiplication and an addition into one step that rounds once instead of twice. Tiny, but enough to move a quote by a cent.
- **The experiment's own code:** each gap must subtract the right two runs.
- **22 planted bugs.** Four got through at first. For example, nothing noticed when the crossing guard was removed or when the model remembered yesterday's volatility. All have tests now.

**My made-up markets were wrong three times.** They left the book empty at whole seconds, or crossed for an instant. The strategies behaved oddly but correctly. Each time the trace of orders showed why, and the market was fixed, not the check.

## 11. What it doesn't show

- **One quiet day.** Certain for that day only.
- **No reaction to our orders,** and we don't use up shares.
- **Not that market making loses money.** Real makers have signals, several exchanges and better fees. It shows how wrong a *backtest* can be.

## 12. Study questions (with answers)

**Q1. Why wait for the cancel to be confirmed before sending the new quote?**
<details><summary>Answer</summary>

The old one can still fill. With both in the market, we could buy twice and break the position limit.
</details>

**Q2. You're long 3 lots. Which way do both quotes move, and why both?**
<details><summary>Answer</summary>

Down. The lower offer sells sooner, the lower bid buys later. Both reduce the inventory.
</details>

**Q3. Why was γ chosen before looking at the profits?**
<details><summary>Answer</summary>

The best of many settings on one day is mostly luck. A setting with a stated reason, fixed beforehand, can't be fitted to the result.
</details>

**Q4. The naive model loses more on AAPL. Does it still overstate?**
<details><summary>Answer</summary>

Per share, yes. The total is lower because it makes five times as many losing trades.
</details>

**Q5. One day can't prove a profit, but it can show this gap. Why?**
<details><summary>Answer</summary>

Both runs see the same market, so its ups and downs cancel in the difference. What's left varies much less.
</details>

**Q6. Which fills does the queue take away?**
<details><summary>Answer</summary>

The good ones. When the price is about to turn our way, few shares trade, and those ahead get them.
</details>

**Q7. So is market making unprofitable?**
<details><summary>Answer</summary>

This doesn't show that. Two simple makers lost on one day, at one exchange, with typical fees and no signals.
</details>

---

# M7: Predicting the next half second

**Status:** done (2026-12-29). 169 C++ and 82 Python tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **feature** | A number known now, given to a model |
| **label** | The right answer, known only later |
| **baseline** | A lazy model to beat: here, "it's usually no change" |
| **log loss** | Punishes confident wrong answers. Lower is better |
| **out of sample** | Judged on data the model never saw |
| **leakage** | The model learned something it couldn't have known |
| **oracle** | A cheat that knows the future, used to see what's possible |

The [M7 prerequisites](prerequisites) explain each from zero.

## 1. The result

- **Predictable? Yes.** On MSFT, 74% of the moves in an unseen afternoon were called correctly.
- **LightGBM better than logistic regression? No clear winner.**
- **More profit? Not proven.** The gains are smaller than two standard errors, and every run still loses.

The full write-up is Part 2 of [FINDINGS.md](../python/research/FINDINGS.md).

## 2. The parts

```mermaid
flowchart TB
    EV["Events of one stock"] --> FE["features.cpp: one row every 100 ms"]
    FE --> DS["dataset.py: adds the label, splits by time"]
    DS --> MO["models.py: baseline, logistic, LightGBM"]
    MO --> EVAL["evaluate.py: scores on the afternoon"]
    MO --> SIG["Signal: times and predicted cents"]
    SIG --> AS["AvellanedaStoikov: moves its centre price, 50 µs later"]
    AS --> ST["study.py: tables and chart"]
    EVAL --> ST
```

| File | Job |
|---|---|
| `engine/signal/features` | Turns the book and trades into numbers |
| `python/research/ml/dataset.py` | Label, split, Parquet files |
| `python/research/ml/models.py` | Three models with the same methods |
| `python/research/ml/evaluate.py` | Log loss, direction, and how sure we are |
| `python/research/ml/study.py` | Runs everything (`make signal`) |

## 3. Features: strictly before

A row for 13:00:00.0 knows every event **before** that nanosecond, and none at it. The line that decides:

```cpp
for (; event != events.end() && time_of(*event) < now; ++event) {
```

`<=` there would be a leak of one nanosecond. It sounds harmless, but the strategy might not have received that event yet.

**Sums that never drift.** "Order flow of the last second" is a queue of changes and a running sum: add the new ones, subtract the old. With `double`, each step rounds, and after millions of steps the sum is slightly wrong. These are whole shares in `int64_t`, so it's always exact. In Java you'd use an `ArrayDeque<Entry>` and a `long`.

## 4. The label is made somewhere else

C++ produces the features. Python adds the label by looking five rows ahead. So the feature code **has no future to look at**, just as M4's strategies had none.

## 5. Giving the prediction to the strategy

The plan was to run the models inside C++. There's a simpler way that's just as honest:

1. The prediction for 13:00:00.000000 uses data from before that moment.
2. With a delay of 50 µs, the strategy has that data at 13:00:00.000050.
3. So it's told the prediction then, not earlier.

A test proves that it's the same: a strategy looks at **its own delayed book** at each of those moments and compares it with the features. They match, thousands of times. Now any model works, without a line of C++.

## 6. Why accuracy is useless here

MSFT's price stays put in 85.3% of the half seconds.

| | Accuracy | Log loss | Direction, when it moved |
|---|---|---|---|
| Always "no change" | 85.3% | 0.588 | no idea |
| Logistic | 85.3% | **0.477** | **74%** |

Same accuracy, very different models. Even with a strong signal, "no change" is usually still the likeliest answer. The knowledge is in the probabilities.

## 7. The bug that looked like a finding

In the first run, LightGBM was *worse than the lazy baseline* on nearly every stock. It would have made a neat story: "simple beats complex".

But logistic regression found a strong signal in the same data. A model that can express more shouldn't find nothing. So I checked how it had trained: **one tree**, where it should have used about a hundred.

LightGBM adds trees until a check on separate data stops improving. I had passed labels −1, 0, 1. It translates them to 0, 1, 2 for training, but in version 4.7 not for that check. So it was marked against the wrong answers: it reported a loss of 1.64, and the real one was 0.66.

**The lesson:** be as suspicious of a bad result as of a good one. A test now compares the reported loss with one worked out by hand.

## 8. Why a right prediction earns so little

![Profit with and without a signal](images/signal_profit.png)

**The prediction is smaller than a tick.** On MSFT it's worth 0.06 cents on average, and a quote moves by a whole cent. It's like knowing that a 100-rupee note will be worth 100.06: true, and hard to use.

**It's also late.** The harm after a fill mostly happens within 10 ms. Our samples are 50 ms old on average.

The grey bar is the **oracle**, which knows the real future. It turns AAPL's loss of $693 into a profit of $1,209. Without that bar you couldn't tell "the signal is weak" from "the wiring is broken".

## 9. How it's tested

- **By hand:** the lesson's order flow example, and a small market with every feature worked out.
- **The future is replaced:** two markets are equal up to a moment and different from that very nanosecond. All earlier rows must match exactly.
- **The same numbers two ways:** ten windows of 100 ms must add up to the one-second window.
- **26 planted bugs.** One got through: comparing a run with another *stock's* run. My test had only one stock. It's caught now.

## 10. What it doesn't show

- **One afternoon.** INTC's +$55 ± 31 could be real or luck.
- **The model takes no time to compute.**
- **One way to use the signal.** Cancelling when it turns against us wasn't tried.

## 11. Study questions (with answers)

**Q1. All three models have 85.3% accuracy on MSFT. Are they equally good?**
<details><summary>Answer</summary>

No. "No change" is nearly always the likeliest answer, so all say it. Log loss and direction show the difference.
</details>

**Q2. Why must a feature use events before the moment, and not at it?**
<details><summary>Answer</summary>

An event with the same time stamp may not have reached the strategy when the prediction does. Then the prediction would know more than the strategy could.
</details>

**Q3. Why is there a gap between training and test?**
<details><summary>Answer</summary>

Labels look 500 ms ahead and features 10 s back. Without a gap, both parts would share some of the same moments.
</details>

**Q4. Why is time of day not used by the models?**
<details><summary>Answer</summary>

They learn from the morning. Afternoon times never occur there, so a weight on time would be stretched to values it has never seen.
</details>

**Q5. What's the oracle for, if it cheats?**
<details><summary>Answer</summary>

It shows the most a signal could earn, and that predictions really reach the quotes. If even the oracle didn't help, the wiring would be suspect.
</details>

**Q6. The error counts minutes, not rows. Why?**
<details><summary>Answer</summary>

Neighbouring rows look at almost the same half second, so 105,000 rows aren't 105,000 pieces of evidence. Counting them all would make the result look far too certain.
</details>

**Q7. k = 4 looks best on MSFT. Why not use it?**
<details><summary>Answer</summary>

It was chosen after seeing the result, on the same afternoon. AAPL gets clearly worse with it. To choose k, use other days, and then test on a new one.
</details>

---

# M8: An assistant that can't make up numbers unnoticed

**Status:** done (2026-12-29). 51 Java and 107 Python tests.

## 0. Words you need first

| Term | Meaning |
|---|---|
| **LLM** | A language model: gets text, predicts what comes next |
| **token** | A piece of a word. Limits and prices are counted in tokens |
| **tool** | A method of ours that the model may ask us to call |
| **hallucination** | A believable answer that is simply invented |
| **structured output** | The answer as JSON that fits a Java record, not free text |
| **quota** | How much a provider lets you use, per minute or per day |

The [M8 prerequisites](prerequisites) explain each from zero.

## 1. The result

**17 of 20 right in the first full run, and 3 without an answer** because the free quotas ran out. All 70 listed figures were real. Gemini answered 5 questions and Qwen 12.

**The check flagged 15 numbers in the text.** I looked at each:

| What it was | How many |
|---|---|
| A real mistake: "−33 cents per share" for −0.33 | 1 |
| Correct, but worked out by the model or missing from its list | 10 |
| False alarms, such as the "0.01" in "at 0.01s". Fixed | 4 |

**What slipped through** is more interesting. I read all the answers:

- "Paid $217.80 in fees". It was a rebate, so money *earned*.
- Asked again about Tesla, the model ran a backtest with **naive** fills and reported a profit of $337 without saying so. With queue-aware fills and no delay, Tesla **lost $897**.

Both use real numbers. The second is the exact mistake this project is about. No check of numbers can find it.

All answers, unedited: [first run](../python/research/results/assistant/first_run.md), [unanswered questions again](../python/research/results/assistant/unanswered_again.md).

## 2. The parts

```mermaid
flowchart TB
    Q["Your question"] --> AS["Assistant.java: time limit, main model, backup"]
    AS <-->|"asks for tools"| M["Gemini, or Qwen on Groq"]
    AS --> TO["BacktestTools: 6 tools, limits, keeps the evidence"]
    TO -->|HTTP| PY["Python API: runs, comparisons, tables of M6 and M7"]
    AS --> NC["NumberCheck: is every number in the evidence?"]
    NC --> P["Page: answer, table of figures, warning if needed"]
```

| File | Job |
|---|---|
| `python/api/runs.py` | Runs backtests in the background, one folder each |
| `python/api/experiments.py` | Serves the finished tables and explains their columns |
| `python/api/evaluate.py` | The 20 questions and their marking |
| `assistant/.../BacktestTools.java` | What the model may do, and how often |
| `assistant/.../NumberCheck.java` | Compares the answer with the evidence |
| `assistant/.../Assistant.java` | One question from start to end |

## 3. One question, step by step

"Why did the market maker lose money at 200 µs?"

1. Spring sends the rules, the question and a description of six tools.
2. The model answers: *call `get_experiment` with `latency_us = 200`*. It runs nothing itself.
3. Our method asks the Python API, **writes the table down as evidence**, and returns it.
4. The model wants the table for 0 µs too, to compare.
5. Now it answers, as JSON: a text, and a list of figures with their sources.
6. `NumberCheck` looks up every figure in the evidence.

In the first real run it found the reason you know from M6: prices moved against the market maker after its fills, more than without delay, and fees weren't the cause, because they were rebates.

## 4. Why a prompt isn't enough

The prompt says "never use numbers from memory". That's a request, not a guarantee. So the model must name for each number a **field** and a **source**, and code checks it:

```
{ field: net_profit, value: -1010.44, source: maker_runs }
        ↓ look only in that field, of that table, from this question
   -1010.438   → rounded the same way → found
```

**Why not look for the number anywhere?** One table has hundreds of numbers. An invented 0.12 would match something by luck. Field and source make luck unlikely.

Then the text is read. Each number in it must be a figure that was found, or a setting like "200 µs". In a test with a scripted model, "about $430 came from the open" was flagged. No tool had said it.

**What it can't see:** meaning. "MSFT *earned* $1,010" passes, because the number exists. So the page shows the figures beside the answer, with their signs.

## 5. Mistakes go to the model, failures to you

| What happened | Who is told | Why |
|---|---|---|
| Unknown stock, wrong filter | The model | It can correct itself |
| Python API is down | You | The model can't fix it, and would invent an excuse |
| 8 tool calls used | The model: "answer with what you have" | It may still have enough |
| It keeps calling anyway | You | Stop paying for a loop |

In Spring terms: the first is a 400, the second a 503.

## 6. What Spring AI hides

In your On-Call Copilot you wrote the loop by hand: call the model, look for tool requests, run them, add the results, repeat. Here it's one call:

```java
client.prompt().user(question).tools(tools).call().responseEntity(AnswerWithEvidence.class, ...)
```

| By hand | In Spring AI |
|---|---|
| JSON description of each tool | Made from `@Tool` and the method's parameters |
| The `while` loop | `ToolCallingAdvisor` |
| Finding and calling the method | `ToolCallingManager` |
| Reading the JSON answer, asking again if it's broken | `responseEntity` with `validateSchema` |

**What you lose is sight.** Four things surprised me, and none was visible in our own code: tools run only if the model's options say it can use them; a failed call is retried up to ten times, with growing pauses; our timeout for the Python API would also have cut off a slow local model; and the model's earlier reasoning is sent back, which Groq refuses.

## 7. The bug that looked like a wrong key

Google said: *API key not valid*. The easy conclusion is that the key was pasted badly. But the same key worked when sent directly to Google. So the app was sending something else. A small listener on the Mac compared the two without printing them: **different, 33 characters long**.

33 is the length of `${spring.ai.google.genai.api-key}`. The setting's *name* was sent instead of its value, because Spring made that object too early, before it could fill in placeholders.

All tests were green. The fake Gemini in my tests **never looked at the key**.

**The lesson:** a fake only tests what it checks. It checks the key now. And before blaming the input, look at what's really sent.

## 8. Two models, never mixed

If Gemini fails, Groq starts the question **again from the beginning**, with new tools and empty evidence. Continuing halfway would give an answer that rests on two models, and nobody could say which one was right or wrong.

`gpt-oss-120b` was the first backup. It failed three of three questions: it "called" its final answer as if it were a tool. Qwen answered the same three.

## 9. How it's tested

- **A scripted model** says exactly what the test wants, such as calling tools forever. Real models are too moody for a test.
- **Real HTTP** to fake servers, so timeouts and errors are real ones.
- **Tests never see your keys.** The build removes them, so a test can't cost money.
- **42 planted bugs.** 41 were caught. The last one showed that a precaution of mine did nothing, so it's gone.

## 10. What it doesn't do

- **It can't judge explanations.** Real numbers can support a wrong story, as with Tesla.
- **It remembers nothing** between questions.
- **Free quotas are small.** In December 2026: 20 requests a day for `gemini-helium`, about seven questions.
- **The score is of one day.** Models change, and so do their answers.

## 11. Study questions (with answers)

**Q1. Who runs the backtest: the model or your code?**
<details><summary>Answer</summary>

Your code. The model only writes a request with a tool's name and arguments. That's why limits belong in the tools: the model can't get around them.
</details>

**Q2. The prompt forbids invented numbers. Why check as well?**
<details><summary>Answer</summary>

A prompt makes them rarer, not impossible. Code finds those that remain, and counts them.
</details>

**Q3. Why must a figure name its field and source?**
<details><summary>Answer</summary>

Otherwise any number in hundreds could match by luck. It also catches a real number given to the wrong run.
</details>

**Q4. The answer says "MSFT earned $1,010". The real value is −1,010.44. What happens?**
<details><summary>Answer</summary>

If the figure is listed as −1010.44, the check passes: text writes "lost $1,010" without a sign, so signs in the text can't be compared. The table beside it shows the minus. If the figure itself is listed as +1010, it's flagged.
</details>

**Q5. Why does `compare_runs` do the subtraction?**
<details><summary>Answer</summary>

Models make mistakes in arithmetic, and a number that they worked out has no source. The tool's difference has one.
</details>

**Q6. Why is a run's id made from its settings?**
<details><summary>Answer</summary>

Asking twice gives the same run, not a second one. And from an id in an old answer you can always find the settings and results.
</details>

**Q7. The Tesla answer passed the check. Why was it still a bad answer?**
<details><summary>Answer</summary>

It came from naive fills, and didn't say so. The number was real; what it stood for was missing.
</details>

**Q8. All tests passed, and the first real call failed. What was missing?**
<details><summary>Answer</summary>

The fake server accepted any key. A fake is only as strict as you make it, so one real call is still needed at the end.
</details>

---

# Glossary

| Term | Meaning |
|---|---|
| **ack** | The exchange's answer to an order or cancel |
| **adverse selection** | Getting filled mostly when the price is about to move against you |
| **ASan / UBSan** | Sanitizers for memory errors / undefined behaviour |
| **auction (cross)** | Many orders matched at once at a single price: at the open, the close, and after a halt |
| **best bid / best ask** | Highest waiting buy / lowest waiting sell |
| **cache line** | The 64- or 128-byte block a CPU moves between memory and cache |
| **FIFO** | First in, first out |
| **fill** | An order trading, fully or partly |
| **handler** | An object whose functions the parser calls, one per message type |
| **GIL** | The lock that lets only one thread run Python at a time |
| **hidden order** | An order not shown in the book; visible only when it trades |
| **iterator** | A handle to an element in a container |
| **ITCH** | NASDAQ's order-by-order data feed |
| **ladder** | An array of price levels, one place per tick |
| **look-ahead** | Using information before it could have been known |
| **maker / taker** | The side that was waiting / the side that traded on arrival |
| **mark-out** | How far the mid moved in our favour some time after a fill |
| **leakage** | A model learned something it couldn't have known at the time |
| **log loss** | A score for probabilities that punishes confident mistakes. Lower is better |
| **market maker** | A trader who quotes both sides and hopes to earn the spread |
| **pool** | A block of memory handed out in equal slots, avoiding the heap |
| **quote** | A bid or offer that a market maker keeps in the market |
| **RAII** | Tying a resource to an object's lifetime, so the destructor always releases it |
| **reference book** | The slow, simple implementation used as the referee in tests |
| **reservation price** | The price a market maker would like to trade around, given what it holds |
| **Sharpe ratio** | Average profit divided by its wobble, per year |
| **standard error** | How far a measured number could be off by luck |
| **stock locate** | A stock's number for the day |
| **template** | Code the compiler generates per type; Java generics share one copy instead |
| **trampoline** | A C++ class that passes virtual calls on to Python |
| **tick** | The smallest price step: 1 cent for stocks at $1 or more |
