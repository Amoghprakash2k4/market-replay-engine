# Explanation: learning notes

These notes explain what was built in each milestone and why, so you can re-learn it later without the
original conversation. Each milestone gets a chapter, added when the milestone is done.

**How to read this.** Read the matching [prerequisites](prerequisites) PDF first if the words are new.
Each chapter has two halves. The first sections tell the story: what was built, why, and what came out. The **code
walkthrough** near the end goes through the real code, function by function, with examples worked by hand and a table of
what would break if a line were different. Read it with the file open. Try the study questions at the end before opening the answers.

`exchange.cpp:134` means line 134 of that file, as of the version these notes belong to. Lines move when code changes, so
look for the function's name if a number doesn't fit.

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
| M9 Polish | Can a stranger get the same numbers? | Done |

**The layering rule.** Each layer knows only the one below it. The parser has never heard of an order book; the order
book has never heard of ITCH. `BookBuilder` is the only piece that knows both. That is why the book can be tested with
random operations and no data file, and why M3 can replace the book without touching the parser.

---

# M0: Repo, build and basic types

**Status:** done (2026-12-24). 14 tests, both builds, CI green on Linux.

## Contents
0. [Words you need first](#m0-0)
1. [Three builds of the same code](#m0-1)
2. [What each sanitizer catches](#m0-2)
3. [Why prices are integers](#m0-3)
4. [Parsing text is where the edge cases live](#m0-4)
5. [Study questions (with answers)](#m0-5)

<a id="m0-0"></a>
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

<a id="m0-1"></a>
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

<a id="m0-2"></a>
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

<a id="m0-3"></a>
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

<a id="m0-4"></a>
## 4. Parsing text is where the edge cases live

`parse_price` refuses anything it can't store exactly, including a fifth decimal. Rounding silently would be a
wrong price that looks right. The overflow check happens **before** the multiplication:

```cpp
if (magnitude > (limit - digit) / 10) return false;   // would overflow: refuse
magnitude = magnitude * 10 + digit;                   // now known to be safe
```

Checking afterwards is too late, because the overflow has already happened.

<a id="m0-5"></a>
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

## Contents
0. [Words you need first](#m1-0)
1. [One real message, byte by byte](#m1-1)
2. [What each message does to a book](#m1-2)
3. [Reading 8 GB without an 8 GB buffer: mmap](#m1-3)
4. [Why not just cast the bytes to a struct?](#m1-4)
5. [The parser loop](#m1-5)
6. [Static dispatch: calling the handler without a virtual call](#m1-6)
7. [How it's tested](#m1-7)
8. [Results, and a benchmark lesson](#m1-8)
9. [Code walkthrough](#m1-9)
10. [Study questions (with answers)](#m1-10)

<a id="m1-0"></a>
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

<a id="m1-1"></a>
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

<a id="m1-2"></a>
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

<a id="m1-3"></a>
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

<a id="m1-4"></a>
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

<a id="m1-5"></a>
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

<a id="m1-6"></a>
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

<a id="m1-7"></a>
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

<a id="m1-8"></a>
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

<a id="m1-9"></a>
## 9. Code walkthrough

Open the files next to this. The order is the order in which the program runs: map the file, walk the messages, check one,
decode it, hand it over.

```mermaid
sequenceDiagram
    participant M as main (a tool)
    participant F as MappedFile
    participant P as Parser::run
    participant D as dispatch
    participant X as decode.hpp
    participant H as Your handler
    M->>F: open(path)
    F-->>M: span of 8.25 GB, nothing loaded yet
    M->>P: run(handler)
    loop until the bytes end
        P->>P: read the 2-byte length, does it fit?
        P->>D: dispatch(m, length, handler)
        D->>D: is this the exact length for type U?
        D->>X: replace_order(m)
        X-->>D: ReplaceOrder struct
        D->>H: on_replace(message)
        D->>H: on_message('U', header)
    end
    P-->>M: Complete, 268,744,780 messages, offset
```

### Step 1: `MappedFile` opens the file (`mapped_file.cpp:14`)

```cpp
// mapped_file.cpp, lines 35 to 43
void* const address = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
const int error = errno;
::close(fd);  // The mapping keeps the file open by itself.
if (address == MAP_FAILED) {
    fail(error);
}
// Only a hint to read ahead, so a failure doesn't matter.
(void)::madvise(address, size, MADV_SEQUENTIAL);
bytes_ = {static_cast<const std::byte*>(address), size};
```

Read it as a list of questions:

- **`mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0)`**: "put `size` bytes of this file somewhere in my address space, you choose where, I'll only read". Writing to it would crash the program, which is what we want: nobody can damage 8 GB of data by accident.
- **Why is `errno` copied before `close`?** `errno` is one global error number (per thread). `close` may overwrite it. So the line at `mapped_file.cpp:36` saves it first. In Java, the exception object carries the error for you.
- **Why close the file at once?** The mapping keeps its own hold on the file. One thing less to clean up later.
- **`fail` throws `std::system_error`** (`mapped_file.cpp:15`), with the path as the text, so you read *"No such file or directory: data/..."* and not just *"error 2"*.

An empty file is a special case (`mapped_file.cpp:30`): `mmap` refuses length 0, though an empty file is a perfectly valid stream with no messages.

**Moving.** `MappedFile(MappedFile&& other)` at `mapped_file.cpp:52` uses `std::exchange(other.bytes_, {})`: take the other's bytes *and leave it empty*, in one step. The destructor at `mapped_file.cpp:46` skips empty ones. Without that exchange, both objects would unmap the same memory: the second time, perhaps memory that now belongs to something else.

### Step 2: the loop, with every check (`reader.hpp:33`)

```cpp
// reader.hpp, lines 33 to 52
ParseResult run(Handler& handler) const {
    std::uint64_t messages = 0;
    std::size_t offset = 0;
    while (offset < data_.size()) {
        const std::size_t remaining = data_.size() - offset;
        if (remaining < kLengthPrefix) {
            return {ParseStatus::Truncated, messages, offset};
        }
        const std::size_t length = load_be16(data_.data() + offset);
        if (remaining - kLengthPrefix < length) {
            return {ParseStatus::Truncated, messages, offset};
        }
        if (!dispatch(data_.data() + offset + kLengthPrefix, length, handler)) {
            return {ParseStatus::Malformed, messages, offset};
        }
        offset += kLengthPrefix + length;
        ++messages;
    }
    return {ParseStatus::Complete, messages, offset};
}
```

`data_` is a `std::span`: a pointer and a length, 16 bytes. It doesn't own the memory. A Java `ByteBuffer.slice()` is the nearest relative.

Let's cut the data off at every place, with a delete message (2 + 19 bytes):

| Bytes left | What happens | Line |
|---|---|---|
| 0 | The loop ends: `Complete` | `reader.hpp:36` |
| 1 | Not even a length: `Truncated` | `reader.hpp:38` |
| 2 to 20 | The length says 19, fewer are there: `Truncated` | `reader.hpp:42` |
| 21 | Whole message: decode, move on by 21 | `reader.hpp:48` |

**The trap in the second check.** The natural way to write it is `offset + 2 + length > data_.size()`. Here it's `remaining - kLengthPrefix < length`. These are unsigned numbers: subtracting too much wraps around to a huge value instead of going negative. It's safe only because the line before made sure that `remaining` is at least 2. Swap the two checks and one leftover byte gives `1 - 2` = 18,446,744,073,709,551,615 bytes "left", and the parser runs off the end.

**`offset` in the result** points at the start of the bad message, not at the byte where the problem was noticed. So you can open the file there in a hex viewer and look.

### Step 3: `dispatch` picks the type (`reader.hpp:60`)

```cpp
// reader.hpp, lines 84 to 101
case 'A':
    if (length != 36 || !decode::is_side(m + 19)) {
        return false;
    }
    handler.on_add(decode::add_order(m));
    break;
case 'F':
    if (length != 40 || !decode::is_side(m + 19)) {
        return false;
    }
    handler.on_add(decode::add_order_with_participant(m));
    break;
case 'E':
    if (length != 31) {
        return false;
    }
    handler.on_execute(decode::execute_order(m));
    break;
```

For each type the same three steps: exact length, decode, call. Three details:

- **`length != 36`, not `length < 36`.** A longer `A` message would mean that the format isn't what we think. Better to stop.
- **`is_side(m + 19)`**: here a wrong value would silently get a meaning. `side()` at `decode.hpp:26` turns anything that isn't `'B'` into a sell. So a damaged byte is caught here first.
- **`default: break`** (`reader.hpp:132`): types we don't use, such as auction information, are skipped, not refused. The length prefix makes that possible without knowing what's in them. They still reach `on_message`, so `make stats` counts them.

`F` is an `A` with a name attached, so both end in `on_add`. A handler doesn't have to care.

### Step 4: decode, with a real message

**Real:** the second replace from chapter M2's story, 37 bytes at position 1,280,700,745 of the file:

```
00 23 | 55 | 00 0d | 00 00 | 20 ce 3c 36 44 e2 | 00 00 00 00 02 73 8f a9
 len   'U'  locate  track     time                 old id
 +0     m+0  m+1     m+3      m+5                  m+11

00 00 00 00 02 73 93 81 | 00 00 00 64 | 00 2b ca 28
 new id                   shares        price
 m+19                     m+27          m+31
```

```cpp
// decode.hpp, lines 101 to 107
[[nodiscard]] constexpr ReplaceOrder replace_order(const std::byte* m) noexcept {
    return {.header = header(m),
            .old_id = load_be<8>(m + 11),
            .new_id = load_be<8>(m + 19),
            .qty = load_be32(m + 27),
            .price = price(m + 31)};
}
```

Follow each field:

- `load_be<8>(m + 11)`: `02 73 8f a9` = 2 × 16,777,216 + 115 × 65,536 + 143 × 256 + 169 = **41,127,849**, the old id.
- `load_be<8>(m + 19)`: `02 73 93 81` = **41,128,833**, the new one.
- `load_be32(m + 27)`: `64` = **100** shares.
- `price(m + 31)`: `00 2b ca 28` = 2,869,800 = **$286.98**.

What's missing? **The side and the symbol.** The sender expects you to remember them. That's the reason why `OrderBook::replace` looks up the old order first.

Now the message that ends this order, 0.06 seconds later:

```
00 1f | 45 | 00 0d | 00 02 | 20 ce 3f 86 02 e2 | 00 00 00 00 02 73 93 81 | 00 00 00 64 | 00 00 00 00 00 10 d6 4f
       'E'  locate                                 order 41,128,833          100 shares   match number
```

No price either. The trade happened at the price of the order, $286.98, and only someone who kept the book knows it.

**`load_be` itself** (`big_endian.hpp:15`) is a loop of "shift left 8 bits, add the next byte". `N` is a template parameter, so the compiler knows the count, unrolls the loop, and for 2, 4 and 8 bytes emits one load and one byte-swap instruction. `static_assert(N >= 1 && N <= 8)` refuses a nonsense size when compiling, not at run time.

### Step 5: following one stock (`symbols.hpp:45`)

`SymbolFilter` is a handler that wraps another handler, like a servlet filter. It passes on only one stock's messages:

```mermaid
flowchart LR
    P[Parser] --> F["SymbolFilter 'AAPL'"]
    F -- "R message says AAPL = 13" --> F
    F -- "locate is 13" --> H[Your handler]
    F -- "any other locate" --> X[dropped]
    F -- "system events" --> H
```

- **It learns the number while reading.** The directory message `R` for AAPL comes before any order, and sets `locate_ = 13` (`symbols.hpp:58`). Until then `locate_` is empty.
- **`wanted()`** (`symbols.hpp:109`) compares an *optional* with a number: an empty optional equals no number. So before the directory message nothing passes, without an extra `if`.
- **System events always pass** (`symbols.hpp:55`), because "the market is open" holds for every stock.

A filter in Java would hold an interface. Here the wrapped handler's type is a template parameter, so filter and handler are still compiled into one loop.

### What would go wrong if...

| Change | Consequence |
|---|---|
| Remove `length != 36` for `A` | A 20-byte "add" at the end of the file reads 16 bytes past it |
| `offset += length` without the prefix | The next length is read from the middle of a message. Usually an absurd size, so `Truncated` or `Malformed` at once |
| Skip a bad message instead of returning | The book is silently wrong for the rest of the day |
| Make `NullHandler`'s functions virtual | Same results, but an indirect call per message and no inlining |
| Call through a `NullHandler&` | Your callbacks are never reached. No error, just an empty result. `handler.hpp:7` warns about it |
| Keep a pointer into the message instead of copying the symbol | Works while the file is mapped, then dangles. `FixedText` holds its characters itself (`messages.hpp:21`) |

<a id="m1-10"></a>
## 10. Study questions (with answers)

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

**Q4. The second check is `remaining - 2 < length`. Why must the check for 2 bytes come first?**
<details><summary>Answer</summary>

The numbers are unsigned. With one byte left, 1 − 2 wraps around to a huge number, the check passes, and the parser reads past the end.
</details>

**Q5. A replace message has no side. What does that force the book to do?**
<details><summary>Answer</summary>

Look up the old order and take the side from it, before removing it. So the book must keep every live order.
</details>

---

# M2: The order book and full-day validation

**Status:** done (2026-12-26). All 5,822,741 executions matched an order in the rebuilt book. 70 tests.

## Contents
0. [Words you need first](#m2-0)
1. [Price-time priority](#m2-1)
2. [A real order's life](#m2-2)
3. [Why a replace loses its place, but a partial cancel doesn't](#m2-3)
4. [The data structure](#m2-4)
5. [BookBuilder: from messages to books](#m2-5)
6. [How do you know the book is right?](#m2-6)
7. [The property test](#m2-7)
8. [The first full run failed: a detective story](#m2-8)
9. [Results](#m2-9)
10. [What M2 doesn't do](#m2-10)
11. [Code walkthrough](#m2-11)
12. [Study questions (with answers)](#m2-12)

<a id="m2-0"></a>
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

<a id="m2-1"></a>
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

<a id="m2-2"></a>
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

<a id="m2-3"></a>
## 3. Why a replace loses its place, but a partial cancel doesn't

| Change | Queue position | Why |
|---|---|---|
| Partial cancel (`X`) | Kept | You only want less. Nobody behind you is harmed; they move closer |
| Replace (`U`) | Lost, even at the same price | You could now want more, or a different price. Keeping your place would let you jump the queue |

Imagine being allowed to keep it. Everyone would join the queue with 1 share, wait to reach the front, then replace it
with 10,000. Queue position would mean nothing.

In code, `replace` is literally *erase the old order, add the new one at the back*. ITCH's replace message doesn't
repeat the side, so the book takes it from the old order.

<a id="m2-4"></a>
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

<a id="m2-5"></a>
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

<a id="m2-6"></a>
## 6. How do you know the book is right?

There's no answer file. So we use the data against itself: **the exchange can only execute an order that exists.** If a
rebuilt book is missing an order, has the wrong size, or has it at the wrong price, some later execution won't fit.

| Check | When | Result over the full day |
|---|---|---|
| The executed order exists, has enough shares, at an allowed price | Every `E` and `C` | **0 failures of 5,822,741** |
| Every cancel, delete, replace and add is accepted | Every message | 0 refused |
| Book not crossed in normal trading | Every message | 0 |
| Lookup, queues and totals agree | Every 10,000th change per book, plus the end | 0 corrupt in 32,306 checks |
| No orders left at the end of the day | End | 0 left |

Fully checking a book walks every order in it, so it can't run after each of 260 million changes. The debug build
checks after every change. For one stock, AAPL, that was also done on the full real day: 1,512,179 changes, 0 problems.

The last row is stronger than it looks. Every one of 118 million added orders was accounted for: deleted, cancelled or
filled.

<a id="m2-7"></a>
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

<a id="m2-8"></a>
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

<a id="m2-9"></a>
## 9. Results

| | |
|---|---|
| Messages replayed | 268,744,780 |
| Failed checks | 0 |
| Time | 204 s, 1.3 M messages/s, about 760 ns per message |

The parser alone needs 11 ns of those 760. Nearly all the time is the book and its checks. That is M3's job.

<a id="m2-10"></a>
## 10. What M2 doesn't do
- It isn't fast, on purpose.
- Hidden orders don't appear in the book; ITCH reveals them only when they trade (`P`).
- It hasn't been run on Linux yet.
- One day of data, one exchange. Other US exchanges had their own books for the same stocks.

<a id="m2-11"></a>
## 11. Code walkthrough

`order_book.hpp` declares two small structs that everything rests on. Learn these and the rest follows:

```cpp
// order_book.hpp, lines 93 to 104
struct Level {
    std::list<Order> queue;
    std::uint64_t qty = 0;
};
using Levels = std::map<Price, Level>;

// Where an order lives, so finding it never searches a level or a queue.
struct Location {
    Levels::iterator level;
    std::list<Order>::iterator order;
};
using Lookup = std::unordered_map<OrderId, Location>;
```

- A **`Level`** is one price: the queue, and the total so that nobody has to add it up.
- A **`Location`** is *where an order lives*: which level, and which node of that level's list. Both are iterators. Think of them as pointers that know how to step to the next element.
- **`Lookup`** maps an order id to its location.

Drawn with the data from section 4, for order 7:

```
lookup_[7] = Location{ level ---------------+ , order --------------+ }
                                            |                       |
                                            v                       v
bids_:   286.82 -> ...        286.81 -> Level{ qty 200, queue: [id 4] <-> [id 7] }
```

That's why the copy constructor is deleted (`order_book.hpp:50`). A copied `lookup_` would hold iterators into the *original's* lists. In Java a shallow copy has the same problem, but the garbage collector keeps the old lists alive. In C++ they'd be freed, and the copy would point at nothing.

### `add`: a new order joins (`order_book.cpp:7`)

```cpp
// order_book.cpp, lines 7 to 20
BookResult OrderBook::add(OrderId id, Side side, Price price, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    if (lookup_.contains(id)) {
        return BookResult::DuplicateOrder;
    }
    const auto level = levels(side).try_emplace(price).first;
    std::list<Order>& queue = level->second.queue;
    queue.push_back({.id = id, .side = side, .price = price, .qty = qty});
    level->second.qty += qty;
    lookup_.emplace(id, Location{.level = level, .order = std::prev(queue.end())});
    return BookResult::Ok;
}
```

Line by line:

1. **Refuse nonsense first.** Zero shares, or an id that's already there. Nothing has changed yet.
2. **`try_emplace(price)`**: find the level, or create an empty one. One tree search, not two. Java: `computeIfAbsent`. `.first` is the iterator to the level, new or old.
3. **`push_back`**: to the back of the queue. *This single word is time priority.* `push_front` here would put every newcomer first, and it was one of the planted bugs: 7 tests failed.
4. **The level's total** grows by the order's shares.
5. **`std::prev(queue.end())`**: `end()` is one past the last element, so one step back is the order we just added. That's stored in the lookup.

### `reduce`: execute and cancel are the same thing (`order_book.cpp:22`)

An execution and a partial cancel do the same to the book: some shares of one order are gone. So `execute` and `cancel` are both one-line calls to `reduce` (`order_book.hpp:55`).

```cpp
// order_book.cpp, lines 26 to 41
    const auto entry = lookup_.find(id);
    if (entry == lookup_.end()) {
        return BookResult::UnknownOrder;
    }
    Order& order = *entry->second.order;
    if (qty > order.qty) {
        return BookResult::NotEnoughQty;
    }
    if (qty == order.qty) {
        erase(entry);
        return BookResult::Ok;
    }
    order.qty -= qty;
    entry->second.level->second.qty -= qty;
    return BookResult::Ok;
}
```

Three outcomes, by size:

| Asked for | Order has 100 | What happens |
|---|---|---|
| 150 | too few | `NotEnoughQty`, nothing changes |
| 100 | exactly | `erase`: the order leaves completely |
| 30 | more | 70 stay, *in the same place in the queue*. Only two numbers change |

The third row is why a partial cancel keeps its priority: the code doesn't touch the list at all.

`Order& order = *entry->second.order` deserves a slow read. `entry` points at a pair in the hash map. `->second` is the `Location`. `.order` is the list iterator. `*` follows it to the order. The `&` makes `order` another name for the real thing, not a copy. Forget the `&` and `order.qty -= qty` changes a copy that's thrown away. It compiles without a warning. In Java this can't happen with objects, since variables always hold references.

### `erase`: four places, one order (`order_book.cpp:69`)

```cpp
// order_book.cpp, lines 69 to 79
void OrderBook::erase(Lookup::iterator entry) {
    const Location location = entry->second;
    const Side side = location.order->side;
    Level& level = location.level->second;
    level.qty -= location.order->qty;
    level.queue.erase(location.order);
    if (level.queue.empty()) {
        levels(side).erase(location.level);
    }
    lookup_.erase(entry);
}
```

```mermaid
flowchart TD
    A["Copy the Location and the side"] --> B["Subtract the shares from the level's total"]
    B --> C["Unlink the node from the queue"]
    C --> D{"Queue empty?"}
    D -- yes --> E["Remove the level from the map"]
    D -- no --> F
    E --> F["Remove the entry from the lookup"]
```

**The order of these lines matters.**

- `side` is read *before* the node is erased (`order_book.cpp:71`). Afterwards `location.order` points at freed memory.
- `location` is a **copy**, not a reference, for a similar reason: it must survive `lookup_.erase(entry)`.
- The total is reduced before the node goes, because it needs the node's quantity.

Get one of these wrong and it may still *seem* to work, because freed memory usually keeps its old contents for a moment. AddressSanitizer turns that luck into an error. That's the main reason why every test runs under it.

**Why remove empty levels?** `best_bid()` simply takes the last level (`order_book.cpp:81`). If an empty one stayed, the best bid would be a price at which nobody is buying.

### `replace`: check everything, then two steps (`order_book.cpp:52`)

```cpp
// order_book.cpp, lines 52 to 67
BookResult OrderBook::replace(OrderId old_id, OrderId new_id, Price price, Qty qty) {
    // Check everything first, so a refused replace doesn't lose the old order.
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const auto entry = lookup_.find(old_id);
    if (entry == lookup_.end()) {
        return BookResult::UnknownOrder;
    }
    if (lookup_.contains(new_id)) {
        return BookResult::DuplicateOrder;
    }
    const Side side = entry->second.order->side;
    erase(entry);
    return add(new_id, side, price, qty);
}
```

Follow the real order from section 2. At 10:01:10.145 a message arrives: *41127849 becomes 41128833, 100 shares at 286.98*.

```
before   asks_  286.98  (no level)
                287.00  qty 200: [41127849, 100] <-> [other, 100]

1. checks     100 is not 0;  41127849 is known;  41128833 is new
2. side       Sell, read from the old order, since the message doesn't say
3. erase      287.00  qty 100: [other, 100]             the other seller is first now
4. add        286.98  qty 100: [41128833, 100]          a new level, and the best ask

after    best ask 286.98
```

**Why all checks first?** Say the new id already exists. If we erased first and `add` then refused, the old order would be gone and the new one not there. The header promises: *a refused operation changes nothing* (`order_book.hpp:32`). A database would use a transaction. Here it's enough to do everything that can fail before anything that changes.

### Questions the book answers

| Function | How | Cost |
|---|---|---|
| `best_bid` (`order_book.cpp:81`) | Last level of an ascending map | O(1) |
| `best_ask` (`order_book.cpp:85`) | First level | O(1) |
| `depth` (`order_book.cpp:103`) | Bids backwards, asks forwards. One lambda with `auto` parameters handles both kinds of iterator | O(levels asked for) |
| `shares_ahead` (`order_book.cpp:138`) | Walks the queue from the front until it meets the order | O(orders ahead) |
| `is_next_to_trade` (`order_book.cpp:153`) | Is it the front of the best level? | O(1) after the lookup |

`rbegin()` on the bids is a *reverse* iterator: it starts at the end and walks backwards. So the best bid comes first, as people expect.

### `BookBuilder`: one path for every message

Every callback has the same shape: find the book, do the operation, `finish`.

```cpp
// book_builder.cpp, lines 53 to 61
template <typename Books>
void BasicBookBuilder<Books>::on_execute(const itch::ExecuteOrder& m) {
    Entry& e = entry(m.header.locate);
    ++stats_.executions;
    if (!e.book->is_next_to_trade(m.id)) {
        ++stats_.out_of_turn;
    }
    finish(e, m.header, "execute", m.id, e.book->execute(m.id, m.qty), stats_.failed_executions);
}
```

**Why is `is_next_to_trade` asked before `execute`?** The arguments of a function are worked out before it's called, so `execute` runs before `finish`. After a full fill the order is gone and the question makes no sense. So it's asked first.

`finish` (`book_builder.cpp:104`) is where all checks live:

```mermaid
flowchart TD
    R["Result of the operation"] --> Q{"Ok?"}
    Q -- no --> N["Count it, keep a description of the first 10"]
    Q -- yes --> C
    N --> C{"Is the book crossed now?"}
    C -- no --> K
    C -- "yes, in a halt or its auction" --> H["crossed_in_halt"]
    C -- "yes, in trading" --> V["crossed: a violation"]
    H --> K{"Every Nth change of this book"}
    V --> K
    K -- yes --> F["find_corruption: every order, every level"]
    K -- no --> Z[done]
    F --> Z
```

Note that it doesn't stop at a failure. It counts and goes on, since one failure tells you less than the pattern of all of them. That's how the detective story in section 8 was possible at all.

### `check_crossed`: the most careful `if` in M2 (`book_builder.cpp:118`)

```cpp
// book_builder.cpp, lines 121 to 131
constexpr std::uint64_t kAuctionNs = 100'000'000;
const bool was_crossed = e.crossed;
e.crossed = e.book->is_crossed();
if (!e.crossed) {
    return;
}
if (!e.trading || (was_crossed && header.time.ns - e.trading_since.ns <= kAuctionNs)) {
    ++stats_.crossed_in_halt;
    return;
}
++stats_.crossed;
```

A crossed book is excused in exactly two cases:

1. **`!e.trading`**: the stock is halted.
2. **`was_crossed` and less than 100 ms since trading resumed**: a pile-up left over from the halt, which the auction is still clearing.

Why `was_crossed`? Because a book that was fine and *becomes* crossed 50 ms after a restart is a real violation. Without that word, any bug in the first 100 ms after a halt would be excused. A planted bug removed it, and 2 tests failed.

New stocks start with `trading = true` (`book_builder.hpp:79`). If we don't know, we assume the case with the stricter check.

### `find_corruption`: how the book checks itself (`order_book.cpp:178`)

Three containers describe the same orders. This function compares them all with each other:

| It checks | Which forgotten step it would reveal |
|---|---|
| No level is empty | `erase` didn't remove the level |
| No order has 0 shares | `reduce` should have called `erase` |
| Every order has the side and price of its level | `add` used the wrong level |
| The lookup leads to *this very node* (`order_book.cpp:191`) | A stale iterator |
| The level's total equals the sum of its orders | A missing `+=` or `-=` |
| As many orders seen as in the lookup (`order_book.cpp:175`) | An order that's gone from its queue but still in the lookup |

The last one is neat. Going from queues to lookup proves that every queued order is in the lookup. To prove the opposite you'd expect a second loop. But if both have the same *count*, there can't be an extra one.

### The property test, in code (`order_book_property_test.cpp:114`)

```cpp
// order_book_property_test.cpp, lines 115 to 128
for (unsigned i = 0; i < kSequencesPerPart; ++i) {
    const unsigned seed = part * kSequencesPerPart + i;
    Books books;
    auto& book = books.at(1);
    ReferenceBook reference;
    RandomOperations operations{seed};
    for (int step = 0; step < kStepsPerSequence; ++step) {
        operations.step(book, reference);
        expect_same(book, reference);
        if (testing::Test::HasFatalFailure()) {
            FAIL() << "seed " << seed << ", step " << step;
        }
    }
}
```

The same random operation goes to both books. Then `expect_same` compares *everything*: all levels, best prices, every single order.

The neat part is the last comparison (`order_book_property_test.cpp:97`): **shares ahead, for every order**. If each order has the right number of shares in front of it, the whole queue must be in the right order. No need to compare the lists themselves.

Compare how the referee answers the same question (`reference_book.hpp:97`): walk over *all* orders of the book in the order in which they came, and add up those with the same side and price. Slow, but there's nothing in it that could be out of step.

**The seed** makes chance repeatable. A failure prints "seed 4711, step 23", and running that seed again gives exactly the same operations. You can put a breakpoint there. Random tests without a printed seed fail once and never again.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `qty > order.qty` becomes `>=` | Every complete fill is refused, and the full order stays in the book |
| `reduce` forgets the level's total | Best prices stay right, depth is wrong. Only `find_corruption` notices |
| `lookup_.erase(entry)` is left out | The next message for this id follows a dead iterator: use after free |
| `replace` keeps the place at an unchanged price | Every queue position behind it is wrong. The property test wouldn't notice if its reference made the same mistake. The real day should: more trades would then hit an order that isn't first in line, and those are counted |
| Level totals as 32-bit | Fine for years, until one level passes 4.29 billion shares |

<a id="m2-12"></a>
## 12. Study questions (with answers)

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

**Q6. In `erase`, why is the side read before the node is removed from the queue?**
<details><summary>Answer</summary>

`location.order` points into that node. After the erase, the node's memory is freed, and reading it is undefined behaviour. It might even seem to work, until ASan or a busy day shows otherwise.
</details>

**Q7. `replace` does all its checks before changing anything. What would go wrong otherwise?**
<details><summary>Answer</summary>

If the new id already existed, the old order would be erased and `add` would refuse. The order would be lost, though the operation was refused.
</details>

---

# M3: Making the book fast

**Status:** done (2026-12-27). About 6 times faster, no heap allocation, and the same answers. 95 tests.

## Contents
0. [Words you need first](#m3-0)
1. [The result](#m3-1)
2. [Measure before touching anything](#m3-2)
3. [The changes, one at a time](#m3-3)
4. [The id lookup: my theory was wrong twice](#m3-4)
5. [The price ladder](#m3-5)
6. [The shape of the new book](#m3-6)
7. [Zero allocations, proven](#m3-7)
8. [Is it still right?](#m3-8)
9. [A strange hang](#m3-9)
10. [What it doesn't tell us](#m3-10)
11. [Code walkthrough](#m3-11)
12. [Study questions (with answers)](#m3-12)

<a id="m3-0"></a>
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

<a id="m3-1"></a>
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

<a id="m3-2"></a>
## 2. Measure before touching anything

M2's number, 1.3 M messages/s, mixed three things: parsing, the book, and all the checks. `tools/book_bench.cpp` separates them. It copies the
data into memory with the clock stopped, then times only the book.

The first surprise: without the checks the old book reached only 1.54 M. **The checks weren't the problem.** The book was.

Then a profile, with the `sample` tool that comes with macOS. About a quarter of the time was in `malloc` and `free`. Most of the rest was in `add`, `erase` and the hash
table, simple functions that shouldn't be slow unless they're waiting for memory.

<a id="m3-3"></a>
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

<a id="m3-4"></a>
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

<a id="m3-5"></a>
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

<a id="m3-6"></a>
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

<a id="m3-7"></a>
## 7. Zero allocations, proven

`tests/book/allocation_test.cpp` replaces `operator new` with a version that counts. The first run failed with **1** allocation: the pool for far-away levels asks for more memory whenever there's a new record number of them. The fix was to
give it its memory at the start. The test wasn't loosened. `book_bench` counts too: 0 over the full day after warm-up.

<a id="m3-8"></a>
## 8. Is it still right?

- Every order book test runs on both books.
- The property test got **wider prices**: across $1, between ticks, and beyond the window. The old six prices would never have moved the window.
- The full day with every check on: 0 failures in 5,822,741 executions, and the output matches the old book's exactly, apart from the time.

**Planted bugs: 7.** Five were caught at once. The other two were the useful ones:

| Not caught | What it meant |
|---|---|
| Accept an order belonging to another stock | A missing test. Added |
| Stop too early when moving the window | The condition could never matter. It was removed, which made the code simpler |

<a id="m3-9"></a>
## 9. A strange hang

One experiment asked for levels aligned to 32 bytes. The program finished its work and then hung for minutes. A sample of the running program showed it freeing memory: the C++ library's pool treats unusually aligned objects as special and
searches a long list for each one freed. So the experiment was measuring the library, not the layout. It was redone with plain padding, which made no difference.

<a id="m3-10"></a>
## 10. What it doesn't tell us

- **Cache misses weren't counted.** That needs `perf` on Linux. The explanations fit the timings but aren't proven.
- The clock moves in 42 ns steps, so a p50 of 42 means "one step or less".
- Runs vary by 10 to 20%, on a laptop on battery.
- Mispredicted branches weren't looked at, so nothing was changed for them.

<a id="m3-11"></a>
## 11. Code walkthrough

The operations are those of M2. What's new is where everything lives. So first the memory, then the code.

### An order in memory: 32 bytes (`fast_order_book.hpp:22`)

```
byte   0        8        16     20     24     28    30   31
       +--------+--------+------+------+------+-----+----+--+
       |   id   | price  | qty  | next | prev |owner|side|  |
       +--------+--------+------+------+------+-----+----+--+
          8        8        4      4      4      2    1   1 unused
```

Two orders fill a 64-byte cache line exactly. In the old book, the order sat in a list node with two 8-byte pointers around it, and each node was a separate `malloc` somewhere on the heap.

**`next` and `prev` are slot numbers, not pointers.** Half the size. And they stay valid when the pool grows: a growing `std::vector` moves everything to a new address, which would break pointers, but slot 5 is still slot 5.

`kNoSlot` (`order_pool.hpp:12`) is the largest 32-bit number and plays the role of `null`. Not 0, because slot 0 is a real slot.

**Real:** AAPL's bids at 10:00:00, printed from inside the program:

```
price     place  front     back      shares  the orders, in their slots
286.83      88   748418    748418      100   [748418: id 39842197, 100]
286.82      89   144369    144369      100   [144369: id 39842189, 100]
286.81      90   1424670   1343515     200   [1424670: id 39841813, 100] <-> [1343515: id 39842165, 100]
286.80      91   1679060   1679060     100   [1679060: id 39839813, 100]
286.79      92   929158    506015      400   [929158: 200] <-> [956556: 100] <-> [506015: 100]
```

Two things to see here. Neighbours in the queue are **not** neighbours in memory: slot 1,424,670 is followed by 1,343,515. Six hours into the data, the free slots are scattered. And the ids of recent orders are close together. That's what makes the id array so quick.

### The pool: taking and returning a slot (`order_pool.hpp:24`)

```cpp
// order_pool.hpp, lines 24 to 36
[[nodiscard]] Slot take() {
    if (free_ == kNoSlot) {
        items_.emplace_back();
        return static_cast<Slot>(items_.size() - 1);
    }
    const Slot slot = free_;
    free_ = items_[slot].next;
    return slot;
}
void give_back(Slot slot) {
    items_[slot].next = free_;
    free_ = slot;
}
```

The free slots form a linked list *inside themselves*. A free slot doesn't need its `next` for a queue, so it's reused to point at the next free one:

```
free_ = 7       slot 7: next = 3       slot 3: next = 12       slot 12: next = kNoSlot

take()      returns 7,  free_ = 3
give_back(5)            slot 5: next = 3,  free_ = 5
take()      returns 5   the one freed last, likely still in the cache
```

That's `malloc` and `free` in a few instructions, because every block has the same size and only one thread is asking.

**The hidden danger:** `items_.emplace_back()` may move the whole vector. A reference such as `Order& o = pool[3]` taken *before* a `take()` may then point to the old place. The comment at `order_pool.hpp:38` says so, and `add` follows it: `take()` first, references later.

### The id lookup: an array (`order_index.hpp:19`)

```cpp
// order_index.hpp, lines 25 to 41
[[nodiscard]] Slot find(OrderId id) const { return id < slots_.size() ? slots_[id] : kNoSlot; }

// False, changing nothing, if the id is already there. Throws
// std::length_error for an id no real day reaches, rather than trying to
// allocate an absurd array.
bool insert(OrderId id, Slot slot) {
    if (id >= slots_.size()) {
        grow(id);
    }
    if (slots_[id] != kNoSlot) {
        return false;
    }
    slots_[id] = slot;
    return true;
}

void erase(OrderId id) { slots_[id] = kNoSlot; }
```

`find` is one bounds check and one read. Compare `HashMap.get`: compute the hash, find the bucket, follow the chain, compare keys, unbox.

`grow` (`order_index.hpp:46`) at least doubles the array, so growing stays rare. And it refuses absurd ids: without that check, a single damaged message with the id 10¹⁸ would try to allocate more memory than exists. *Data from outside must never decide how much memory you take.*

### `add`, again, in the new shape (`fast_order_book.cpp:11`)

```cpp
// fast_order_book.cpp, lines 11 to 38
BookResult FastOrderBook::add(OrderId id, Side side, Price price, Qty qty) {
    if (qty == 0) {
        return BookResult::ZeroQty;
    }
    const Slot slot = storage_.orders.take();
    if (!storage_.index.insert(id, slot)) {
        storage_.orders.give_back(slot);
        return BookResult::DuplicateOrder;
    }
    FastLevel& level = levels(side).open(price);
    storage_.orders[slot] = {.id = id,
                             .price = price,
                             .qty = qty,
                             .next = kNoSlot,
                             .prev = level.back,
                             .owner = owner_,
                             .side = side};
    if (level.back == kNoSlot) {
        level.front = slot;
    } else {
        storage_.orders[level.back].next = slot;
    }
    level.back = slot;
    level.qty += qty;
    ++level.orders;
    ++order_count_;
    return BookResult::Ok;
}
```

Follow an order for 100 shares that joins 286.81 at the back:

```
before   level 286.81: front 1424670, back 1343515, qty 200, orders 2

1  take()                 gives slot 42
2  index.insert(id, 42)   the id must be new, else give the slot back
3  open(286.81)           finds the level by arithmetic
4  orders[42] = {..., prev = 1343515, next = none}
5  orders[1343515].next = 42      the old last one now points to us
6  back = 42, qty = 300, orders = 3
```

**Why take a slot before knowing if the id is a duplicate?** `insert` does the check and the write in one go, and needs the slot number for that. Duplicates never happen on a real day, so the usual path is short, and the rare one pays with `give_back`.

The `if` at `fast_order_book.cpp:28` handles the empty level: then we're the front too.

### `erase`: unlinking in two lines (`fast_order_book.cpp:86`)

```cpp
// fast_order_book.cpp, lines 86 to 99
void FastOrderBook::erase(Slot slot) {
    const QueuedOrder& order = storage_.orders[slot];
    PriceLadder& ladder = levels(order.side);
    FastLevel& level = ladder.at(order.price);
    (order.prev == kNoSlot ? level.front : storage_.orders[order.prev].next) = order.next;
    (order.next == kNoSlot ? level.back : storage_.orders[order.next].prev) = order.prev;
    level.qty -= order.qty;
    if (--level.orders == 0) {
        ladder.close(order.price);
    }
    storage_.index.erase(order.id);
    storage_.orders.give_back(slot);
    --order_count_;
}
```

The two dense lines are at `fast_order_book.cpp:90`. In C++, `(condition ? a : b) = x` may stand on the *left* of an assignment. Written out, the first one is:

```
if (order.prev == kNoSlot)  level.front = order.next;                // we were first
else                        orders[order.prev].next = order.next;    // skip over us
```

| We were | First line changes | Second line changes |
|---|---|---|
| Alone | `front` = none | `back` = none |
| First of several | `front` = our next | our next's `prev` = none |
| In the middle | our previous one's `next` | our next one's `prev` |
| Last | our previous one's `next` = none | `back` = our previous |

**`give_back` comes near the end for a reason.** It overwrites the slot's `next` with the free list. `order` is a reference into that very slot. So `order.next` must be read before.

### `slot_of`: the two-letter bug (`fast_order_book.cpp:5`)

```cpp
// fast_order_book.cpp, lines 5 to 9
Slot FastOrderBook::slot_of(OrderId id) const {
    const Slot slot = storage_.index.find(id);
    // The lookup is shared, so the order might belong to another stock.
    return slot != kNoSlot && storage_.orders[slot].owner == owner_ ? slot : kNoSlot;
}
```

One index serves all 8,906 stocks. Ask AAPL's book to delete an id that belongs to MSFT, and without the `owner` check it would find it. It would then unlink MSFT's order from *AAPL's* ladder: two books broken by one message. The first version of the tests didn't catch this. A planted bug showed the gap.

### The price ladder: from a price to a place (`price_ladder.hpp:147`)

Work it out for the real best bid at 10:00:00, $286.83:

```
tick(2868300) = 10000 + (2868300 - 10000) / 100 = 38583      the 38,583rd possible price
first_tick_   = 38671                                         what place 0 stands for
place         = (38583 - 38671) × -1 = 88
```

And the best ask, $286.86, in its own ladder: tick 38586, `first_tick_` 38474, place (38586 − 38474) × 1 = **112**.

```cpp
// price_ladder.hpp, lines 144 to 159
static constexpr bool on_tick(std::int64_t raw) {
    return raw >= 0 && (raw < kDollar || raw % kCent == 0);
}
static constexpr std::int64_t tick(std::int64_t raw) {
    return raw < kDollar ? raw : kDollar + (raw - kDollar) / kCent;
}
[[nodiscard]] std::int64_t price_at(std::size_t at) const {
    const std::int64_t t = first_tick_ + static_cast<std::int64_t>(at) * sign_;
    return t < kDollar ? t : kDollar + (t - kDollar) * kCent;
}
// kWindow or more means "not in the window". Going below zero wraps to a huge
// number, so one comparison covers both ends.
[[nodiscard]] std::size_t index(std::int64_t raw) const {
    const auto at = static_cast<std::size_t>((tick(raw) - first_tick_) * sign_);
    return on_tick(raw) ? at : kWindow;
}
```

**`sign_` does all the mirroring.** For bids it's −1, so places count *down* in price: place 88 is 286.83, 89 is 286.82. On both sides, a smaller place is a better price.

**One comparison for two ends.** For a price better than place 0, `(tick − first_tick_) × sign_` is negative. Converting that to an unsigned number wraps it to something enormous, so `at < kWindow` is false. Too good and too bad are both caught by a single comparison. This is the *useful* side of the wraparound that was a trap in the parser.

### The bitmap: finding the next best price (`price_ladder.hpp:162`)

One bit for each of the 512 places, in 8 words of 64. **Real,** the first two words of AAPL's bids, lowest bit on the right:

```
word 0:  0000000000000000000000000000000000000000000000000000000000000000
word 1:  1110011010111111111111111110110101111111000000000000000000000000
                                                ^ bit 24 = place 64 + 24 = 88 = $286.83
```

```cpp
// price_ladder.hpp, lines 162 to 175
[[nodiscard]] std::size_t next_used(std::size_t at) const {
    if (at >= kWindow) {
        return kWindow;
    }
    std::size_t word = at / 64;
    std::uint64_t bits = used_[word] & (~std::uint64_t{0} << (at % 64));
    while (bits == 0) {
        if (++word == used_.size()) {
            return kWindow;
        }
        bits = used_[word];
    }
    return word * 64 + static_cast<std::size_t>(std::countr_zero(bits));
}
```

- `~0 << (at % 64)` makes a mask with zeros below `at`. Everything before it is hidden.
- `countr_zero` counts the zeros at the right end: one instruction. For word 1 it says 24.
- An empty word is skipped whole, 64 places at a time.

After `286.83` is emptied, `close` (`price_ladder.hpp:73`) clears bit 24 and asks for the first used place again. Bit 25 is set: 286.82 is the new best. The tree of M2 needed a walk through several nodes for that, each a possible cache miss.

`best_` is **cached** (`price_ladder.hpp:209`), since it's asked for after almost every message, but changes rarely. The rule for caches applies: every path that changes the truth must update it. Here there are two, `open` and `close`, and `find_corruption` compares the cached value with a fresh search (`price_ladder.hpp:113`).

### When the market moves: `recentre` (`price_ladder.hpp:185`)

```cpp
// price_ladder.hpp, lines 185 to 191
void recentre(std::int64_t raw) {
    for (std::size_t at = next_used(0); at < kWindow; at = next_used(at + 1)) {
        far_.emplace(price_at(at) * sign_, window_[at]);
        window_[at] = {};
    }
    used_ = {};
    first_tick_ = tick(raw) - kAhead * sign_;
```

The new best goes to place 128, a quarter of the way in. That leaves room for 128 cents of improvement, and 383 cents behind.

**Real:** what the numbers above tell us about the past. AAPL's bid window has `first_tick_` 38671. It was centred when the best bid had tick 38671 − 128 = 38543, so at **$286.43**. By 10:00 the bid had risen 40 cents to 286.83, from place 128 to place 88. No move was needed.

```mermaid
flowchart TD
    A["open(price)"] --> B{"Better than the best?"}
    B -- no --> E{"In the window?"}
    B -- yes --> C{"In the window?"}
    C -- yes --> D["best_ = this price"]
    C -- no --> R["recentre: all levels into the map, new first_tick_, take back what fits"]
    R --> D
    D --> E
    E -- yes --> W["Set the bit, return the array's level"]
    E -- no --> M["Return the level from the map"]
```

`recentre` is slow: it moves every level twice. That's fine, because it only runs when a new best price falls outside a window of $5.12.

The loop that takes levels back may stop early (`price_ladder.hpp:202`): the map is sorted from best to worst. After the first level past the far edge, all others are even further.

**Who's in the map?** At 10:00 AAPL had 3,377 bid levels and 899 ask levels outside the windows. Those are orders more than a few dollars from the best price. There are many of them, but most messages are about prices near the best one, and those never touch the map.

### Why `BookStorage` comes first (`books.hpp:67`)

C++ destroys members in *reverse* order of declaration. The books hold references into the storage. So the storage is declared first and destroyed last. Swap the two lines, and at the end of the program each book's destructor gives its map nodes back to a memory pool that no longer exists. There's no such rule to remember in Java, since nothing is destroyed while something still refers to it.

### Proving zero allocations (`allocation_counter.cpp:20`)

```cpp
// allocation_counter.cpp, lines 18 to 29
// The nothrow version must be replaced too. AddressSanitizer brings its own, and
// memory from that can't be released by the operator delete below.
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    allocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(size);
}
void* operator new(std::size_t size) {
    if (void* const memory = operator new(size, std::nothrow); memory != nullptr) {
        return memory;
    }
    throw std::bad_alloc{};
}
```

C++ lets a program replace the function behind every `new`. This version counts and then calls `malloc`. All containers use it without knowing. In Java you'd need a profiler for that.

```cpp
// allocation_test.cpp, lines 41 to 48
TEST(Allocations, FastBookMakesNoneAfterWarmUp) {
    FastBooks books{{.orders = 100'000, .order_ids = 1'000'000, .far_levels = 1'000}};
    auto& book = books.at(1);
    std::mt19937 rng{1};
    OrderId next_id = 1;
    trade(book, rng, next_id, 200'000);
    EXPECT_EQ(trade(book, rng, next_id, 200'000), 0U);
}
```

The first round warms up: pools fill, arrays reach their size. The second one must need **exactly 0**. The next test in that file runs the *old* book and expects more than 1,000. Why test that? A counter that's broken and always says 0 would make the first test pass too.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `slot_of` doesn't check the owner | One wrong message damages two stocks' books |
| A reference is taken before `take()` | Works for hours, until the pool grows once. Then it points at freed memory |
| `close` doesn't update `best_` | The best bid is a price with no orders |
| The window opens with the best at place 0 | Every improvement by one cent would recentre: slow at the busiest moments |
| Capacity set too small | Still right. One slow message whenever something grows (`fast_order_book.hpp:32`) |

<a id="m3-12"></a>
## 12. Study questions (with answers)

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

**Q6. How do you find the next best bid after the best level empties?**
<details><summary>Answer</summary>

Each side has a bitmap with one bit per price place. Look for the lowest set bit from the start: `countr_zero` examines 64 places with one instruction, and empty words are skipped. Smaller places are better prices on both sides.
</details>

**Q7. Why slot numbers instead of pointers?**
<details><summary>Answer</summary>

They're half the size, so an order with both links fits in 32 bytes. And they stay valid when the pool's vector grows and moves to a new address.
</details>

---

# M4: The backtester

**Status:** done (2026-12-27). A strategy can now trade against a real day, and its orders wait in the real queue. 139 tests.

## Contents
0. [Words you need first](#m4-0)
1. [The result](#m4-1)
2. [The parts](#m4-2)
3. [The clock](#m4-3)
4. [Our place in the queue](#m4-4)
5. [Two more ways to be filled](#m4-5)
6. [Guessing about cancels](#m4-6)
7. [Making look-ahead impossible](#m4-7)
8. [How it's tested](#m4-8)
9. [Two results that looked wrong](#m4-9)
10. [Linux found what the Mac didn't](#m4-10)
11. [How each model is wrong](#m4-11)
12. [Code walkthrough](#m4-12)
13. [Study questions (with answers)](#m4-13)

<a id="m4-0"></a>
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

<a id="m4-1"></a>
## 1. The result

The same simple strategy, run twice on the same day. It bids for 100 shares at the best price every 10 seconds, and cancels after 5.

| Stock | Shares ahead (median) | Naive: filled | Queue-aware: filled |
|---|---|---|---|
| AAPL | 200 | 52.0% | **45.4%** |
| INTC | 1,800 | 21.4% | **17.3%** |
| BAC | 12,337 | 14.1% | **10.0%** |
| SIRI | 74,295 | 3.9% | **0.3%** |

**The longer the queue, the bigger the lie.** SIRI costs $7 and moves a cent at a time, so everyone waits at the same price. The naive model fills 13 times too many bids there.

<a id="m4-2"></a>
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

<a id="m4-3"></a>
## 3. The clock

`Simulation::run` has three sources of events and always takes the earliest:

1. The next market event, as it happens at the exchange.
2. The next market event, as it reaches the strategy. The same list, read later by a second position in it.
3. Our own waiting events, in a priority queue: an order arriving, an ack coming back, a timer.

**At equal times they go in that order.** So we never win a tie, and two runs always give the same result.

<a id="m4-4"></a>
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

<a id="m4-5"></a>
## 5. Two more ways to be filled

The plan had only "shares trade at our price". That misses a case. Say the best bid is 10.00 and we bid 10.01, alone:

- **Through.** Someone sells to the bid at 10.00. They'd have sold to us first, at a better price. So we're filled.
- **Incoming.** Someone offers to sell at 10.01. In the history that offer joined the book, since nobody was bidding 10.01. With us there, it would have traded.

Without these rules, a bid alone at its price could never fill. In AAPL's run, they explain more than half of the bid fills. The `reason` column in `fills.csv` names the rule each time.

<a id="m4-6"></a>
## 6. Guessing about cancels

Without order ids you see only that 100 shares left the level. Were they ahead of us? We can measure how good each guess is:

| Stock | None ahead | **Exact** | Proportional | All ahead |
|---|---|---|---|---|
| AAPL | 45.1% | **45.4%** | 45.5% | 46.3% |
| BAC | 9.9% | **10.0%** | 10.2% | 11.2% |

*Proportional* is very close. *All ahead* is too kind. The truth lies between *none ahead* and *proportional*, which suggests that more cancels come from behind us than an even spread would give.

<a id="m4-7"></a>
## 7. Making look-ahead impossible

The strategy never touches the real book. It has its **own copy**, which receives each message only after the data delay. There's no future in it to find.

The strongest test, `ChangingTheFutureDoesNotChangeThePast`: take two days that are identical until noon, say, and different after. Everything the strategy sees and does must be identical until then. If any
information leaked backwards, the two runs would differ.

<a id="m4-8"></a>
## 8. How it's tested

- **Small made-up markets** with known answers, including the examples from the lesson.
- **A real queue as referee.** `exchange_property_test.cpp` runs 100,000 random sequences through two tiny matching engines. One never heard of us, like history. The other really has our order in its queue. The simulator sees only the
  first, and must work out exactly what happened in the second. It does, after every step.
- **16 planted bugs, all caught.** One needed a new test: rounding down meant that small cancels in big queues never counted.

**A bug the tests found.** The P&L for second 1 was written down only when the next market event came along, by which time a later fill had already changed it. Now `advance` records what's due *before* the clock moves.

<a id="m4-9"></a>
## 9. Two results that looked wrong

**50 µs of delay changed nothing, to the cent.** That smelled like a delay that wasn't applied. But the log showed every order arriving exactly 50 µs late. So I counted: only 8 AAPL messages all day fell within 50 µs of the strategy's fixed decision
times, and none moved the best bid. The strategy races nobody, so being late costs nothing. A strategy that *reacts* should be different. M6 will test that.

**The naive total loss was sometimes smaller, sometimes bigger.** This strategy loses on every round, so more fills can mean more losses. Per share the picture is clear:

| Stock | Naive | Queue-aware |
|---|---|---|
| AAPL | −2.97 cents | **−3.68** |
| BAC | −0.74 | **−1.01** |

Honest fills are fewer *and* worse. When the price is about to rise, the people ahead take the few shares on offer. When it's about to fall, everyone gets filled, including us. That's adverse selection, measured.

<a id="m4-10"></a>
## 10. Linux found what the Mac didn't

The first push of M1 to M3 failed on Linux. The engine was fine. The test that counts allocations replaces `operator new`, but not its rarely used *nothrow* version. Linux's `stable_sort` uses that one, so memory came from one allocator and
went back to another. The Mac's library and sanitizer never showed it.

Then the sanitizer became 1,000 times slower on Linux. A small program that only compared two numbers with `<=>` did the same, so it was the compiler's sanitizer, not our code. That one check now runs on the Mac instead.

<a id="m4-11"></a>
## 11. How each model is wrong

| Model or choice | Error | Pushes P&L |
|---|---|---|
| Naive | Ignores the queue; market orders never walk the book | **Up**, per share |
| Queue-aware: hidden trades never fill us | Some would have | Fewer fills. Direction depends on the strategy |
| Queue-aware: out-of-turn trades never fill us | The same | The same, tiny |
| Both: nobody reacts to us | Large orders would move the price | **Up**, more with size |
| Both: shares we take are still there afterwards | We could take them twice | **Up**, for rapid market orders |

<a id="m4-12"></a>
## 12. Code walkthrough

Three classes, each with one worry:

| Class | Its worry | What it doesn't know |
|---|---|---|
| `QueuePosition` | How many shares are ahead of *one* order? | Prices, time, fills |
| `Exchange` | Which of our orders trade now? | Delays, the strategy |
| `Simulation` | What happens next, and who has heard of it? | The fill rules |

### The clock: `Simulation::run` (`simulator.cpp:104`)

```cpp
// simulator.cpp, lines 106 to 127
while (at_strategy_ < events_.size()) {
    const Timestamp market =
        at_exchange_ < events_.size() ? time_of(events_[at_exchange_]) : kNever;
    const Timestamp delivery = after(time_of(events_[at_strategy_]), config_.data_latency);
    const Timestamp own = scheduled_.empty() ? kNever : scheduled_.top().time;
    if (market <= delivery && market <= own) {
        if (market < now_) {
            throw std::invalid_argument("market events are out of order at " +
                                        to_string(market));
        }
        advance(market);
        market_event(events_[at_exchange_++]);
    } else if (delivery <= own) {
        advance(delivery);
        deliver(events_[at_strategy_++]);
    } else {
        advance(own);
        const Action action = scheduled_.top().action;
        scheduled_.pop();
        perform(action);
    }
}
```

Each turn of the loop asks: *which of three things comes first?* Then it moves the clock there and does just that one thing.

```
events_:    e0   e1   e2   e3   e4   e5   e6 ...        one list, two readers
                       ^              ^
                       at_strategy_   at_exchange_
                       (hears of e2   (e5 happens
                        next)          next)
```

**One list, two positions** is the heart of it. The exchange reads ahead; the strategy follows, always at least one data delay behind. No event is copied.

**The `<=` signs decide ties.** `market <= delivery && market <= own` puts the market first at equal times. `delivery <= own` puts market data before our own messages. So if our order and someone else's arrive in the same nanosecond, the other one was first. That's the pessimistic choice, and always the same one, so a run can be repeated exactly.

**Why does the loop end when `at_strategy_` runs out, not `at_exchange_`?** The strategy hears of the last event later than it happens. Until then there's still something to deliver.

### `schedule`: our own messages (`simulator.cpp:71`)

Orders on their way, acks coming back, timers: all wait in one `std::priority_queue`, sorted by time. Two events at the same time are sorted by `sequence`, a counter. Without that counter, a priority queue may return equal elements in any order (Java's `PriorityQueue` too), and two runs could differ.

`Later` (`simulator.cpp:64`) says "greater", though we want the earliest first. A C++ priority queue puts the *largest* on top, so "larger" has to mean "later" to turn it around.

**A whole order, with 50 µs in each direction:**

```mermaid
sequenceDiagram
    participant X as Exchange
    participant S as Simulation
    participant St as Strategy
    Note over X: 10:00:00.000000 a trade changes the book
    S->>St: .000050 deliver: on_trade, on_book_update
    St->>S: send_limit(buy 100 at 10.00)
    Note over S: order record made, status InFlight, scheduled for .000100
    S->>X: .000100 submit
    Note over X: writes down who is ahead: 200 shares
    X-->>S: Ack Accepted
    S->>St: .000150 on_order_ack
    Note over X: .300000 the queue is used up, 100 more trade
    X-->>S: Fill
    S->>St: .300050 on_fill
```

Between `.300000` and `.300050` the strategy *has* 100 shares and doesn't know it. `RunResult` has the truth, `open_orders` has what the strategy was told. Mixing up the two is the most common way in which a backtest cheats.

### `advance`: writing down the past before leaving it (`simulator.cpp:132`)

```cpp
// simulator.cpp, lines 131 to 138
// Records the P&L due before `time` first, while it still shows the past.
void Simulation::advance(Timestamp time) {
    while (next_pnl_ < time) {
        record_pnl(next_pnl_);
        next_pnl_ = after(next_pnl_, config_.pnl_interval);
    }
    now_ = time;
}
```

Say P&L is recorded every second. The clock is at 09:30:00.9 and the next event comes at 09:30:03.2. Before moving, `advance` writes the values for seconds 1, 2 and 3, all with the holdings of *now*, since nothing has happened in between. The first version recorded after the event, so the row for second 1 already contained a later fill. A test found it.

### `Exchange::on_market`: look first, then change (`exchange.cpp:22`)

```cpp
// exchange.cpp, lines 50 to 54
[&](const itch::ExecuteOrder& m) {
    const book::Order order = existing(m.id);
    update_book(book_, event);
    on_execution(order, m.qty, order.price, false, now);
},
```

The message says only "order 19885117: 100 shares executed". To know what that means for us, we need its side and price. But `update_book` may remove the order. So: look it up, *copy* it, change the book, then think about our orders. A reference in place of the copy would dangle after line 52.

A replace (`exchange.cpp:70`) is treated as what it is: a departure, then an arrival. The departure can move us up in the queue. The arrival can trade with us.

### `QueuePosition`: the real example, step by step

On arrival, the constructor (`queue_position.cpp:7`) copies the id and size of everyone already there. **Real,** AAPL, our bid for 100 shares at $286.84, sent at 09:40:20 without delay:

```
time             what happened at 286.84             ahead   level   best bid
09:40:20.000000  we join behind 19885117 (100)
                 and 19903937 (100)                   200     200     286.84
09:40:20.062116  19885117 trades 100                  100     100     286.84
09:40:20.062116  19903937 trades 100                    0       0     286.83
09:40:20.062428  a new order for 50 joins               0      50     286.84
09:40:20.062473  a new order for 100 joins              0     150     286.84
09:40:20.063436  the 50 are deleted                     0     100     286.85
09:40:20.063438  the 100 are deleted                    0       0     286.85
09:40:20.063477  a new order for 100 joins              0     100     286.85
09:40:20.320503  it is deleted                          0       0     286.86
```

One seller took both orders ahead of us in the same nanosecond, 200 shares in all. Then nothing was left for us. From then on **we were first in line**, and still nobody sold to us: the price went up without us. When our time was over at 09:40:25, the best bid was $286.90, 6 cents higher.

A naive model says at 09:40:20.062116: "a trade at our price, filled!" It books 100 shares just before the price rises by 6 cents. That's $6 of profit that never existed, from one order.

Now the rule itself:

```cpp
// queue_position.cpp, lines 29 to 39
std::uint64_t QueuePosition::on_trade(OrderId id, Qty qty, std::uint64_t level_qty) {
    if (rule_ == CancelRule::Exact) {
        // An order behind us can trade while others are still ahead: the exchange
        // does this for 0.18% of executions. We don't claim those shares.
        return leave(id, qty) || ahead_ > 0 ? 0 : qty;
    }
    const std::uint64_t reached_us = qty - std::min<std::uint64_t>(ahead_, qty);
    ahead_ -= qty - reached_us;
    ahead_ = std::min(ahead_, level_qty);
    return reached_us;
}
```

`leave(id, qty)` tries to remove shares from someone ahead of us, and says whether it found them. So the one return line means:

| `leave` | `ahead_` | Result | In words |
|---|---|---|---|
| found | any | 0 | Someone before us traded. We only move up |
| not found | more than 0 | 0 | Someone *behind* us traded out of turn. We don't claim it |
| not found | 0 | `qty` | Someone behind us traded, and nobody is before us: those shares were ours |

The lines below it are for the guessing rules, which know only totals: the first `ahead_` shares go to the others, what's left reaches us.

**In `Proportional`** (`queue_position.cpp:49`): 1,000 shares wait, 600 ahead of us, and 100 are cancelled. Our guess is that 60 of them were ahead: `(100 × 600 + 500) / 1000 = 60`. The `+ before / 2` rounds to the nearest whole share instead of down. With plain integer division, a cancel of 1 share in that queue would give 600 / 1000 = 0, every time, and thousands of small cancels would never move us.

### `offer`: who gets the shares? (`exchange.cpp:134`)

```cpp
// exchange.cpp, lines 134 to 153
void Exchange::offer(Side side, Price price, OrderId id, Qty qty, FillReason beyond,
                     Timestamp now) {
    std::uint64_t left = qty;
    for (Resting& r : resting_) {
        OrderRecord& order = *r.order;
        if (order.side != side || !accepts(side, r.price, price)) {
            continue;
        }
        const std::uint64_t reached = r.queue.on_trade(id, qty, book_.qty_at(side, r.price));
        // Shares that one of our orders took can't also fill the next.
        const auto taken =
            static_cast<Qty>(std::min({reached, left, std::uint64_t{order.remaining()}}));
        if (taken > 0) {
            const bool same = r.price == price && beyond == FillReason::Through;
            fill(order, r.price, taken, Liquidity::Maker, same ? FillReason::Queue : beyond, now);
            left -= taken;
        }
    }
    remove_filled();
}
```

Three limits meet at `exchange.cpp:145`: what reached us through the queue, what's `left` after our other orders took some, and what our order still wants. The smallest one wins.

The *reason* is decided at `exchange.cpp:147`. Take our bid at 10.01:

| What the market did | `price` | `beyond` | Reason |
|---|---|---|---|
| An order at 10.01 traded, and nobody is ahead of us | 10.01 | Through | **Queue** |
| An order at 10.00 traded | 10.00 | Through | **Through**: the seller would have met us first |
| Someone new offers to sell at 10.01 | 10.01 | Incoming | **Incoming**: it would never have joined the book |

`resting_` is kept sorted, best price first and then oldest first (`exchange.cpp:205`). So a simple loop serves our orders in the right order.

### `submit`: an order arrives (`exchange.cpp:164`)

```mermaid
flowchart TD
    A["Order arrives"] --> B{"Market open, quantity and price sensible?"}
    B -- no --> R["Ack: Rejected"]
    B -- yes --> C["Ack: Accepted"]
    C --> T["take(): trade at once with whoever accepts our price"]
    T --> D{"Anything left?"}
    D -- no --> Z["Filled"]
    D -- "yes, limit order" --> E["rest(): join the queue, note who is ahead"]
    D -- "yes, market order" --> K["Ack: Cancelled for the rest"]
```

In `take` (`exchange.cpp:185`) the queue-aware model walks the levels: 1 share at 286.86, the next 49 at 286.87. The naive one takes everything at the best price, however few shares are there.

Our fills don't change `book_`. The real market never knew us, so the shares we "took" are still there for the next order. That's the last row in the table of section 11, and the price of using a real recording.

### `cancel` can lose the race (`exchange.cpp:211`)

The strategy sends a cancel. By the time it arrives, the order may have traded. Then it isn't in `resting_`, and the answer is `CancelRejected`. No exception and no error: it's a normal event in trading. Your strategy hears about the fill at nearly the same time. Chapter M6 shows a real one.

### Queue news: delayed twice over (`simulator.cpp:140`)

`open_orders().shares_ahead` must show the queue as *known to the strategy*. So each change becomes a `QueueNews` with two conditions for its delivery (`simulator.cpp:157`):

1. **The time has come**: `time <= now_`.
2. **All the events that led to it were delivered**: `events <= at_strategy_`.

Why both? The table above has two trades with the same time, 09:40:20.062116. After the first one is delivered, the strategy may know "100 ahead". The time alone would also release "0 ahead", which follows from a message it hasn't seen yet.

### Money in whole numbers (`simulator.cpp:309`)

Buy 100 at $286.84 as maker, sell them at $286.86 as taker, in units of 1/10,000 dollar:

```
              position      cash                      fees
buy  100      +100          -100 × 2,868,400          -100 × 20 = -2,000    (rebate)
sell 100         0          +100 × 2,868,600          +100 × 30 = +3,000
                            = +20,000 ($2.00)          = +1,000 ($0.10)
profit = 2.00 - 0.10 = $1.90
```

`profit` (`simulator.cpp:318`) works with *twice* the mid and halves only once, at the end. The mid of 286.83 and 286.84 is 286.835, and a mid of two sub-penny prices might not fit in 1/10,000 steps. Halving early would lose up to half a unit for every share.

### The referee: two matching engines (`exchange_property_test.cpp:64`)

How do you test "would our order have filled?" No recording can tell you. So the test builds a tiny world in which the answer is known:

```mermaid
flowchart TB
    R["Random orders, sales and cancels"] --> H["history: never heard of us"]
    R --> T["truth: our order really waits in its queue"]
    H -- "what it did, as market events" --> X["Exchange: the code under test"]
    X --> A["Our shares filled, worked out"]
    T --> B["Our shares filled, for real"]
    A --> C{"Equal after every step?"}
    B --> C
```

`Matcher` (`exchange_property_test.cpp:17`) is a matching engine of about 40 lines: a list of bids, best price first, then oldest first. It's too simple to be wrong in the same way as the simulator.

The two worlds drift apart. In `truth`, we're first and a sale of 80 shares gives us 60 and those behind us 20. In `history`, those behind us get all 80. The simulator sees only `history` and has to conclude the 60. It does, in 100,000 sequences of 60 steps.

**One subtle line** is `exchange_property_test.cpp:111`. If a seller finds too few buyers, the rest joins the book for a moment as an offer. That's what the real feed would show, and it's what makes the *Incoming* rule necessary.

**What this can't test:** the rule for hidden trades, trades out of turn, and how people would have reacted to us. In this little world none of them exists.

### The look-ahead test (`simulator_test.cpp:220`)

```cpp
// simulator_test.cpp, lines 220 to 232
TEST(LookAhead, ChangingTheFutureDoesNotChangeThePast) {
    const std::vector<MarketEvent> day = random_market(1, 3'000);
    std::vector<MarketEvent> other(day.begin(), day.begin() + 1'500);
    const std::vector<std::string> full = random_trading(day);
    other.push_back(itch::SystemEvent{.header = {.time = Timestamp{10'000'000}}, .code = 'M'});
    const std::vector<std::string> cut = random_trading(other);
    const std::uint64_t last_shared = time_of(day[1'499]).ns;
    std::size_t compared = 0;
    for (; compared < cut.size() && std::stoull(cut[compared]) <= last_shared; ++compared) {
        ASSERT_EQ(cut[compared], full.at(compared));
    }
    EXPECT_GT(compared, 1'500U);
}
```

`cut` is a day that ends after 1,500 events. `full` goes on for 1,500 more. `random_trading` records everything that a strategy sees and does. Up to the point where the days separate, both records must be the same, line by line. A strategy that's told anything about the future would act differently in the longer day.

The last line is a guard for the test itself: at least 1,500 lines must really have been compared. Otherwise a mistake that makes the record empty would count as a success.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `market < own` instead of `<=` | We win ties we may not win. Results get better, and wrong |
| Delivering the book to the strategy straight from `Exchange` | It sees the future by one data delay. The profits would look wonderful |
| `ahead_ > 0` left out of `on_trade` | Out-of-turn trades (0.18%) fill us too early |
| `offer` without `left` | Two of our orders both take the same 100 shares |
| Queue news with the time condition only | The strategy learns the second of two simultaneous events from its queue position |
| No `sequence` in `Scheduled` | Two runs of the same strategy may differ |

<a id="m4-13"></a>
## 13. Study questions (with answers)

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

**Q7. Why does `QueueNews` store a number of events and not just a time?**
<details><summary>Answer</summary>

Several events can have the same nanosecond. After hearing the first one, the strategy mustn't learn from its queue position that the second one has happened too.
</details>

**Q8. Your cancel is answered with `CancelRejected`. What happened?**
<details><summary>Answer</summary>

The order was already finished when the cancel arrived, usually because it traded. The news of the fill and your cancel crossed on the way.
</details>

---

# M5: Python on top

**Status:** done (2026-12-28). Strategies can be written in Python, and every run gives a standard report. 147 C++ and 45 Python tests.

## Contents
0. [Words you need first](#m5-0)
1. [The result](#m5-1)
2. [The parts](#m5-2)
3. [One call, step by step](#m5-3)
4. [Two objects that could have been dangerous](#m5-4)
5. [Your orders, without looking ahead](#m5-5)
6. [What Python costs](#m5-6)
7. [Reading a report](#m5-7)
8. [Latency finally matters](#m5-8)
9. [How it's tested](#m5-9)
10. [What it doesn't do](#m5-10)
11. [Code walkthrough](#m5-11)
12. [Study questions (with answers)](#m5-12)

<a id="m5-0"></a>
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

<a id="m5-1"></a>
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

<a id="m5-2"></a>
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

<a id="m5-3"></a>
## 3. One call, step by step

The engine wants to tell the strategy that the book changed:

1. C++ calls the virtual function `on_book_update`. For a Python strategy that lands in `PyStrategy`, the trampoline.
2. Does this strategy define the method at all? Checked once at the start. If not, return at once: no lock, no Python.
3. Take the GIL. The engine runs without it, so other Python threads can work meanwhile.
4. Find the Python method and call it.
5. If it raises, the exception travels through the C++ engine, ends the run, and arrives in your Python code as usual.

<a id="m5-4"></a>
## 4. Two objects that could have been dangerous

The strategy keeps `gateway` and `book`. In C++ both are references to things that vanish when the run ends. Python doesn't know that, and would happily use them later: a dangling pointer, from Python.

So Python gets a small object holding a pointer, and the end of every run clears it, even after an exception. Using it later raises "the backtest is over". The planted bug that skips this **crashed Python outright**, which shows
what the check is worth.

**The depth arrays.** `book.bid_prices` is a NumPy view of C++ memory: read-only, and it keeps its owner alive. The plan said zero-copy. That's only half possible: the book is a tree, and NumPy needs numbers side by side. So C++ first
copies 10 levels into a flat array, and NumPy looks at that. What's avoided is a Python object per number.

<a id="m5-5"></a>
## 5. Your orders, without looking ahead

`gateway.open_orders` shows your orders and `shares_ahead`. This is easy to get wrong: the engine knows the *true* queue position now, but with a delay you couldn't.

- A fill counts only once you've been **told** of it.
- A change of `shares_ahead` travels with the market data, equally late.
- Two messages can carry the same time. After hearing the first, you must not know the second. So each change also remembers how many messages come before it. A test has exactly this case.

<a id="m5-6"></a>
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

<a id="m5-7"></a>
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

<a id="m5-8"></a>
## 8. Latency finally matters

In M4, 50 µs changed nothing, since `join` acts on a clock. `FollowBid` reacts: it keeps a bid at the best price, and moves it whenever that price moves.

| AAPL, queue-aware | No delay | 50 µs each way | 1 ms each way |
|---|---|---|---|
| Result | −$3,380 | **−$5,184** | **−$10,051** |
| Shares filled of those bid | 4.0% | 5.1% | 9.2% |

**Slower means more fills, and that's the problem.** When the price is about to drop, you want to cancel. If your cancel is late, someone sells to you first. The extra fills are the ones you were trying to avoid.

<a id="m5-9"></a>
## 9. How it's tested

- **Both languages must agree.** Two strategies, each in Python and C++, with both fill models, with and without delays and sampling: every table identical. On AAPL's real day too.
- **Metrics by hand.** Tiny examples whose answers you can work out on paper, such as those in the lesson.
- **No market data needed.** `itch_file.py` writes small ITCH files, so this runs in Linux CI.
- **Under the memory checker.** The Python tests also pass with ASan built into the module. That's a manual step on the Mac, not part of CI.
- **27 planted bugs.** One got through: a strategy used twice remembered its last run. Another was stopped by the compiler before any test could see it. Both now have a test, and all 27 are caught.

**Things that went wrong.** The install failed because pybind11's symbol-stripping step can't handle a path with parentheses, like "iCloud Drive (Archive)"; it's switched off. And the first inventory chart sampled once a second, so `follow`, which holds shares for microseconds,
seemed to hold none. It's now calculated exactly from the fills.

<a id="m5-10"></a>
## 10. What it doesn't do

- **No strategy here makes money**, and none is meant to. M6 brings a real one.
- **Mark-outs use NASDAQ's own mid price**, and ignore fees.
- **Threads don't speed up Python strategies**, because of the GIL. Use processes. C++ strategies do run in parallel threads.
- **One day of data**, as before.

<a id="m5-11"></a>
## 11. Code walkthrough

### The way of one call, in code

```mermaid
sequenceDiagram
    participant Py as Your Python code
    participant I as lobsim.run
    participant R as run in bindings.cpp
    participant E as C++ engine
    participant T as PyStrategy
    Py->>I: run(day, strategy, config)
    I->>R: _core.run(...)
    R->>R: ActiveRun: mark the strategy as busy
    R->>E: release the GIL, run_backtest
    loop 1.5 million times for AAPL
        E->>T: on_book_update (virtual call)
        alt the strategy defines it
            T->>T: take the GIL
            T->>Py: on_book_update(book, now)
            Py-->>T: return, or an exception
            T-->>E: give the GIL back
        else it doesn't
            T-->>E: return at once
        end
    end
    E-->>R: RunResult
    R->>R: take the GIL, copy columns into NumPy
    R->>R: end of ActiveRun: close gateway and book
    R-->>I: dict of arrays
    I-->>Py: Result with DataFrames
```

### `run`: four lines about who holds the lock (`bindings.cpp:276`)

```cpp
// bindings.cpp, lines 276 to 284
py::dict run(const Day& day, Strategy& strategy, const Config& config) {
    const ActiveRun active{strategy};
    RunResult result;
    {
        const py::gil_scoped_release no_gil;
        result = run_backtest(config, day.events, strategy);
    }
    return tables(result);
}
```

- **`ActiveRun`** is a guard object. Its constructor marks the strategy as running, its destructor tidies up. The destructor runs on *every* way out: a normal return, a C++ error, a Python exception. It's `try/finally` as an object.
- **The inner braces are not decoration.** `gil_scoped_release` gives the lock away when it's made and takes it back when it's destroyed, at the closing brace. `tables(result)` makes Python objects, so it must stand after that brace.
- **Order of destruction:** `active` was made first, so it goes last, when the GIL is held again. `finish` needs that.

### The trampoline (`bindings.cpp:100`)

```cpp
// bindings.cpp, lines 117 to 122
void on_book_update(const BookView& /*book*/, Timestamp now) override {
    if (has_book_update_) {
        const py::gil_scoped_acquire gil;
        method("on_book_update")(book_, now.ns);
    }
}
```

The engine holds a `Strategy&`. It calls a virtual function and doesn't know that Python is behind it. `PyStrategy` overrides the function, takes the lock, finds the Python method and calls it.

**Why `has_book_update_`?** `on_start` asks once for each method whether the strategy defines it (`bindings.cpp:108`). A strategy that works only with timers would otherwise take the GIL 1.5 million times just to find out that there's nothing to call.

**Why look the method up again on each call**, instead of storing it? A stored method holds a reference to the strategy, which would hold the method: a circle that reference counting alone can't free. The search costs a little on each call, and that's part of the 0.9 µs in section 6.

`tell` (`bindings.cpp:145`) does the same for the other four callbacks. It's a template, because each passes another type.

### `Borrowed`: a pointer that can be switched off (`bindings.cpp:46`)

```cpp
// bindings.cpp, lines 45 to 59
template <typename T>
class Borrowed {
public:
    explicit Borrowed(T& target) : target_(&target) {}
    void close() noexcept { target_ = nullptr; }
    [[nodiscard]] T& get() const {
        if (target_ == nullptr) {
            throw std::runtime_error("the backtest is over: this object works only during a run");
        }
        return *target_;
    }

private:
    T* target_;
};
```

`gateway` and `book` belong to the engine and vanish with the run. Python may keep them in `self.book` forever. So Python never gets the real thing but a `Borrowed`, with one level in between:

```
during the run:    self.book  ->  PyBook { target_ } -------> BookView in the engine
after finish():    self.book  ->  PyBook { target_ = nullptr }     (engine gone)
                                  get() raises "the backtest is over"
```

Every single access goes through `get()`. That's a comparison with null, far cheaper than the Python call around it.

### Numbers without copying: `PyBook::view` (`bindings.cpp:76`)

```cpp
// bindings.cpp, lines 78 to 89
auto& book = self.cast<PyBook&>();
Levels& levels = side == Side::Buy ? book.bids_ : book.asks_;
std::size_t count = 0;
for (const book::LevelSummary& level : book.get().depth(side, kDepth)) {
    levels.prices.at(count) = level.price.raw;
    levels.qtys.at(count) = static_cast<std::int64_t>(level.qty);
    ++count;
}
py::array_t<std::int64_t> array{static_cast<py::ssize_t>(count), (levels.*column).data(),
                                self};
array.attr("flags").attr("writeable") = false;
return array;
```

What `book.bid_prices` does:

1. Ask the C++ book for its 10 best levels.
2. Write prices and sizes into two flat arrays that live inside the `PyBook`.
3. Wrap one of them in a NumPy array *without copying*. The third argument, `self`, tells NumPy who owns the memory. As long as the array lives, Python keeps the owner alive.
4. Make it read-only, so nobody changes our copy by accident and wonders why the market ignores it.

`std::array<std::int64_t, kDepth> Levels::* column` is a **pointer to a member**: not an address, but "which field of `Levels`". So one function serves prices and sizes. A Java developer would pass a `Function<Levels, long[]>`.

**The catch for users:** the next access overwrites the same memory. `before = book.bid_prices` and then a later comparison with `book.bid_prices` compares an array with itself. The docstring says: `copy()` what you keep.

### From C++ records to a table (`bindings.cpp:197`)

```cpp
// bindings.cpp, lines 195 to 202
// One NumPy array from one field of every record.
template <typename T, typename Records, typename Get>
py::array_t<T> column(const Records& records, Get get) {
    py::array_t<T> array{static_cast<py::ssize_t>(records.size())};
    std::ranges::transform(records, array.mutable_data(),
                           [&](const auto& record) { return static_cast<T>(get(record)); });
    return array;
}
```

One NumPy array per *field*, not one Python object per *fill*. For 100,000 orders with 13 fields that's 13 arrays instead of 1.3 million Python objects. This way of storing is called *columnar*, and DataFrames work like that inside.

Enums travel as small numbers. `_table` (`__init__.py:121`) turns them into pandas categories: the number stays, and a list with 5 names is stored once.

### Prices refuse to be floats (`__init__.py:65`)

```python
# __init__.py, lines 65 to 70
def price(dollars: str) -> int:
    """The price in engine units: price("190.25") is 1902500. Text, so it is exact."""
    units = Decimal(dollars) * PRICE_SCALE
    if units != int(units):
        raise ValueError(f"finer than 1/{PRICE_SCALE} dollar: {dollars!r}")
    return int(units)
```

`Decimal("190.25") * 10_000` is exactly 1902500. With a float, `0.07 * 10_000` gives 700.0000000000001. Taking *text* is the point of this function: once a price has been a float, the damage is done.

### Mark-outs, worked through (`metrics.py:96`)

We bought 100 shares at $286.84 at 09:40:20.0. The list of mid prices (times two, as raw numbers):

```
time            twice_mid      mid
09:40:19.5      5,736,900      286.845
09:40:20.4      5,737,100      286.855
09:40:23.0      5,737,900      286.895
```

These three rows are made up to keep the arithmetic short. For the horizon of 1 s we need the mid at 09:40:21.0:

```python
# metrics.py, lines 115 to 119
latest = np.searchsorted(mid_time, time + horizon, side="right") - 1
usable = (latest >= 0) & (time + horizon <= end_ns)
move = np.zeros(len(fills))
mid = mids["twice_mid"].to_numpy()[latest[usable]] / 2
move[usable] = sign[usable] * (mid - fills["price"].to_numpy()[usable])
```

1. `searchsorted(mid_time, 21.0, side="right")` answers: *at which position would 21.0 have to go?* After the first two rows: 2. Minus 1 is row 1, the last known mid **at or before** that moment.
2. `usable` drops fills whose later moment lies after the close, or before the first mid.
3. mid − price = 286.855 − 286.84 = +1.5 cents. `sign` is +1 for a purchase. For a sale it's −1, because there a *falling* price is good.

Both questions are asked for all fills in one call. `searchsorted` is a binary search in C for each of them. The Java version would be a loop with `Arrays.binarySearch`.

### Profit per minute, and the Sharpe ratio (`metrics.py:19`)

```python
# metrics.py, lines 24 to 26
grid = np.arange(time[0], time[-1] + 1, MINUTE)
latest = np.searchsorted(time, grid, side="right") - 1
return np.diff(pnl["profit"].to_numpy()[latest]) / PRICE_SCALE
```

The same trick: for each full minute since the open, find the last recorded profit. `np.diff` then gives the change in each minute. With the changes +2, −1, +2, +1 dollars:

```
mean = 1.0      standard deviation (÷ 3) = 1.414
per minute:     1.0 / 1.414 = 0.707
per year:       0.707 × √(390 × 252) = 0.707 × 313.5 = 221.7
```

221 looks like a sensation and comes from four numbers. `sharpe_error` (`metrics.py:39`) says how much to believe it: √(98,280 / 4) = ±157. For a full day it's ±16.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `tables(result)` moves inside the braces | Python objects made without the lock: a crash, or worse, damage that shows up later |
| `finish()` isn't called | `self.book` after the run reads freed memory. The planted bug crashed Python |
| The array gets no owner (`self`) | pybind11 copies the numbers instead. Safe, but no longer a view |
| `side="left"` in `mark_outs` | A mid that changes exactly at the later moment is missed |
| The same strategy object runs twice at once | Two runs would share one position. `ActiveRun` raises an error instead (`bindings.cpp:169`) |
| No test that compares both languages | The Python and C++ twins drift apart, and nobody knows which one is right |

<a id="m5-12"></a>
## 12. Study questions (with answers)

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

**Q8. What does `ActiveRun` do that a line at the end of `run` couldn't?**
<details><summary>Answer</summary>

Its destructor also runs when an exception leaves the function. So the gateway and the book are always switched off, even after an error in the strategy.
</details>

**Q9. Why does `mark_outs` subtract 1 after `searchsorted`?**
<details><summary>Answer</summary>

`searchsorted` with `side="right"` gives the position after the last mid that is not later than the wanted moment. One step back is that mid: the last one known then.
</details>

---

# M6: The market maker experiment

**Status:** done (2026-12-28). The project's main question has an answer. 157 C++ and 65 Python tests.

## Contents
0. [Words you need first](#m6-0)
1. [The result](#m6-1)
2. [The parts](#m6-2)
3. [Moving a quote, carefully](#m6-3)
4. [The formula, on real numbers](#m6-4)
5. [A rounding trap](#m6-5)
6. [Why the naive model is too kind](#m6-6)
7. [The result that didn't fit](#m6-7)
8. [Is it luck?](#m6-8)
9. [Queue or delay?](#m6-9)
10. [How it's tested](#m6-10)
11. [What it doesn't show](#m6-11)
12. [Code walkthrough](#m6-12)
13. [Study questions (with answers)](#m6-13)

<a id="m6-0"></a>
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

<a id="m6-1"></a>
## 1. The result

Avellaneda-Stoikov on 30 December 2019, without delay:

| | Naive fills | Queue-aware fills | Overstated by |
|---|---|---|---|
| MSFT | **+$485** | **−$232** | $717 ± 138 |
| INTC | **+$606** | **−$38** | $644 ± 102 |

**The same strategy, the same day, the same market. Only the rule for fills differs, and a profit becomes a loss.** The full write-up is [FINDINGS.md](../python/research/FINDINGS.md).

![Profit by fill model](images/maker_profit.png)

<a id="m6-2"></a>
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

<a id="m6-3"></a>
## 3. Moving a quote, carefully

Each side is one of three things: nothing, working, or being cancelled. The rules:

1. Nothing there, and a price is wanted: send it.
2. Working, and the wanted price is a cent or more away: cancel. **Don't send the new one yet.**
3. Told that it's gone: now rule 1 applies again.

Why wait? The old order can still fill while the cancel is on its way. With both out, we could buy twice and break the limit. With this rule, 500 shares is a hard limit at any delay. A test checks that on 20 random markets.

At 15:55 it cancels both quotes, waits until both are gone, and only then sells what it holds.

<a id="m6-4"></a>
## 4. The formula, on real numbers

```
r = mid − q × γ × σ² × (T − t)
half-spread = γ × σ² × (T − t) / 2 + ln(1 + γ × h) / γ
```

`q` is in lots of 100 shares, `σ²` in cents² per second, `T − t` in seconds. All are measured or known at that moment.

**What's `h`?** The paper has `1 / k`, where k says how quickly fills dry up further out. We'd have to guess k for each stock. Instead `h` is the stock's usual half-spread over the last five minutes. With no risk, the quotes then sit at the usual spread, on any stock.

**Choosing γ without peeking.** The rule was: at midday, one lot should move AAPL's quotes by about a cent. AAPL's σ² is then about 2, with some 14,000 seconds left. So γ = 1 / (2 × 14,000) ≈ 0.00004. This was fixed **before** any profit was calculated.

**It behaves very differently per stock.** σ² at midday is about 2 for AAPL, 0.05 for INTC and almost 0 for SIRI. Early in the day, AAPL's quotes are several cents wide and rarely fill. On SIRI, the model hardly leans at all.

<a id="m6-5"></a>
## 5. A rounding trap

The first plan was to round bids down and offers up. For a stock with a 1-cent spread that's a disaster:

```
best bid 35.53, best offer 35.54      mid 35.535
model bid = 35.535 − 0.005 − a tiny bit for risk = 35.5299
rounded down: 35.52      one cent behind everyone, all day
nearest:      35.53      at the best bid
```

So it rounds to the nearest cent, and a tie goes away from the mid.

<a id="m6-6"></a>
## 6. Why the naive model is too kind

![Mark-outs](images/maker_mark_outs.png)

The blue line starts lower and stays lower, in all ten panels. The queue explains it:

- **Price about to rise:** few people sell at our bid. Those shares go to the front of the queue. Naive gives them to us.
- **Price about to fall:** the whole level trades. We fill, in both models.

**The queue takes away good fills and leaves the bad ones.**

<a id="m6-7"></a>
## 7. The result that didn't fit

On AAPL, the naive model loses *more*: −$12,778 against −$2,745. Doesn't that contradict everything?

No. It trades five times as many shares, and loses on each. Per share it's still the kinder one: −0.55 cents against −0.60. So the careful statement is: **naive fills overstate the profit per share, in 40 of 40 pairs. Whether the total is too high depends on
whether the extra trades win or lose.**

If you say only "naive backtests overstate profit", a good interviewer will ask about a strategy that loses. Now you have the answer, with numbers.

<a id="m6-8"></a>
## 8. Is it luck?

The M5 chapter said that one day can't prove a profit. How can one day show this gap?

Because the two runs share the market. If INTC jumps at 11:20, both feel it. Subtract one from the other, minute by minute, and most of that noise is gone. What remains is the effect of the fill rule, and how much it varies gives the error: 644 ± 102.

It's like testing two tyres on the same car, on the same road, in the same rain. But it's still **one road**. The gap is certain for this day, not for every day.

BAC and SIRI: at most 1.4 errors. The direction fits, the evidence is weak, and the write-up says so.

<a id="m6-9"></a>
## 9. Queue or delay?

On MSFT and INTC, switching the fill model costs $482 to $952. Going from 0 to 200 µs costs $269 to $779. Roughly equal.

Late quotes also change character: at 200 µs, up to 15% of INTC's volume comes from quotes that arrive after the price has moved, trade at once, and pay the spread instead of earning it.

<a id="m6-10"></a>
## 10. How it's tested

- **The formula** against the lesson's example, worked by hand.
- **Promises on random markets, at three delays:** never past the limit, no quote before the start, flat at the end.
- **Python and C++ give identical results**, though the formula uses floating point. That needs one compiler setting: normally the compiler may join a multiplication and an addition into one step that rounds once instead of twice. Tiny, but enough to move a quote by a cent.
- **The experiment's own code:** each gap must subtract the right two runs.
- **22 planted bugs.** Four got through at first. For example, nothing noticed when the crossing guard was removed or when the model remembered yesterday's volatility. All have tests now.

**My made-up markets were wrong three times.** They left the book empty at whole seconds, or crossed for an instant. The strategies behaved oddly but correctly. Each time the trace of orders showed why, and the market was fixed, not the check.

<a id="m6-11"></a>
## 11. What it doesn't show

- **One quiet day.** Certain for that day only.
- **No reaction to our orders,** and we don't use up shares.
- **Not that market making loses money.** Real makers have signals, several exchanges and better fees. It shows how wrong a *backtest* can be.

<a id="m6-12"></a>
## 12. Code walkthrough

`MarketMaker` handles orders. `AvellanedaStoikov` only answers one question: *where should the quotes be?* Between them is one virtual function, `targets()` (`market_maker.hpp:41`). In Java you'd call it the template method pattern.

```mermaid
flowchart TD
    U["The book changed, or a second has passed"] --> T{"What time is it?"}
    T -- "before 9:36" --> N["Only measure"]
    T -- "after 15:55" --> C["close_position"]
    T -- "in between" --> W["targets(): wanted bid and ask"]
    W --> QB["quote(bid)"]
    W --> QA["quote(ask)"]
```

### `quote`: one side, all cases (`market_maker.cpp:53`)

```cpp
// market_maker.cpp, lines 53 to 70
void MarketMaker::quote(Working& order, Side side, std::optional<Price> target) {
    // If all of it trades, would we hold too much?
    const std::int64_t size = order.id != 0 ? order.left : settings_.qty;
    const std::int64_t held = side == Side::Buy ? position_ : -position_;
    if (held + size > settings_.max_position) {
        target.reset();
    }
    if (order.id == 0) {
        if (target) {
            order = {.id = gateway_->send_limit(side, *target, settings_.qty),
                     .price = *target,
                     .left = settings_.qty};
        }
    } else if (!target ||
               std::abs(target->raw - order.price.raw) >= settings_.requote_ticks * kTick) {
        cancel(order);
    }
}
```

First the position limit. *If this order trades completely, would we hold too much?* For a bid, `held` is the position. For an offer it's the negative, since selling more makes us shorter. So one comparison serves both sides.

**Example.** Limit 500, we hold 450. A new bid of 100 could bring us to 550, so `target.reset()`: no bid wanted. If a bid is already working, the third branch cancels it. The offer isn't touched: −450 + 100 is far below 500. The market maker now only sells, until there's room again.

Then the state of this side:

```mermaid
stateDiagram-v2
    [*] --> Nothing
    Nothing --> Working: a price is wanted, send_limit
    Working --> Cancelling: target gone, or a cent or more away
    Working --> Nothing: completely filled, or refused
    Cancelling --> Nothing: Cancelled
    Cancelling --> Nothing: filled before the cancel arrived
```

There's no arrow from *Cancelling* to *Working*. That's the rule from section 3, and `order.id == 0` is how the code knows that a side is free. `cancel` (`market_maker.cpp:83`) sends only one cancel, however often the book changes while we wait.

### `targets`: from the market to two prices (`market_maker.cpp:206`)

```cpp
// market_maker.cpp, lines 213 to 228
// Twice a cent, in price units: the sums hold doubled mids and whole spreads.
constexpr double kTwoCents = 2 * kTick;
const auto count = static_cast<double>(seconds_.size());
const ModelQuotes model =
    model_quotes(static_cast<double>((*best_bid + *best_ask).raw) / kTwoCents + expected_move_,
                 static_cast<double>(position) / settings().qty, gamma_,
                 static_cast<double>(sum_.squared_change) / (count * kTwoCents * kTwoCents),
                 static_cast<double>(settings().end.ns - now.ns) / static_cast<double>(kSecond),
                 static_cast<double>(sum_.spread) / (count * kTwoCents));
// To the nearest cent; a half goes away from the mid. Never at or through the other
// side, where we would trade at once and pay the spread.
const std::int64_t bid = std::min(static_cast<std::int64_t>(std::ceil(model.bid - 0.5)) * kTick,
                                  best_ask->raw - kTick);
const std::int64_t ask = std::max(
    static_cast<std::int64_t>(std::floor(model.ask + 0.5)) * kTick, best_bid->raw + kTick);
return {.bid = Price{bid}, .ask = Price{ask}};
```

Units are what makes this hard to read. Prices are in 1/10,000 dollar, the formula works in cents, and the sums hold *doubled* mids:

| Expression | Why divide by that |
|---|---|
| (bid + ask) / 200 | ÷ 2 for the mid, ÷ 100 to get cents |
| squares / (count × 200 × 200) | An average, and the factor 200 is squared too |
| spreads / (count × 200) | An average, ÷ 100 for cents, ÷ 2 for *half* the spread |

### A real second, worked by hand

**Real:** AAPL at 12:00:14, 50 µs of delay each way, queue-aware fills. We hold 10 shares. The market is 290.28 / 290.31. Measured over the last five minutes: σ² = 3.92 cents² per second, h = 1.53 cents. 14,085.4 seconds are left.

```
risk         = γ × σ² × time left = 0.00004 × 3.92 × 14,085.4      = 2.209
mid          = (29028 + 29031) / 2                                  = 29029.5  cents
lots         = 10 / 100                                             = 0.1
centre       = 29029.5 - 0.1 × 2.209                                = 29029.279
half-spread  = 2.209 / 2 + ln(1 + 0.00004 × 1.53) / 0.00004
             = 1.104 + 1.530                                        = 2.634

model bid    = 29026.645      nearest cent 29027      $290.27
model ask    = 29031.913      nearest cent 29032      $290.32
```

So it wants to be one cent *behind* the best price on both sides. The risk term makes it careful: AAPL moves a lot, and there are almost four hours left.

`log1p(x)` in `market_maker.cpp:124` calculates ln(1 + x). For a tiny x such as 0.00006, writing `log(1 + x)` would lose digits: adding the 1 pushes the last ones out of the `double`. `log1p` never forms the sum.

A moment later, 100 of our shares are sold. Now we hold **−90**, and the market is 290.29 / 290.32:

```
centre       = 29030.5 + 0.9 × 2.209 = 29032.488      two cents higher
bid          = 29029.854  ->  $290.30                  a cent ABOVE the best bid
ask          = 29035.122  ->  $290.35                  three cents behind the best ask
```

**That's the lean.** We're short and want to buy back. So we bid more than anyone else, and ask so much that hardly anyone will buy from us.

### The same second as a race

What really happened around that sale, with our order #72632, an offer at $290.31:

```mermaid
sequenceDiagram
    participant X as Exchange
    participant M as Market maker
    M->>X: 14.567330 send offer 72632 at 290.31
    X-->>M: 14.567430 accepted
    Note over X: 14.567847 someone buys: 72632 trades
    Note over M: 14.567897 the book moved, 290.32 is wanted now
    M->>X: 14.567897 cancel 72632
    X-->>M: 14.567897 72632 has traded, you hold -90
    M->>X: 14.567925 send offer 72633 at 290.35
    Note over X: 14.567947 the cancel arrives: no such order
    X-->>M: 14.567997 cancel rejected
```

Read the third step again. The market maker decided to move its offer up, *because the price was rising*. But the order had already traded 50 µs earlier, at the old, lower price. **That's adverse selection in one picture:** the fill came exactly because our price was out of date.

And look at how the code copes. `on_fill` (`market_maker.cpp:90`) clears the side as soon as the order is complete. Then `quote` may send again. The late `CancelRejected` names order 72632, which no `Working` has any more, so `on_order_ack` (`market_maker.cpp:103`) finds nothing to do.

### Rounding and the guard (`market_maker.cpp:224`)

`ceil(bid - 0.5)` rounds to the nearest whole number, and a half goes *down*. `floor(ask + 0.5)` does the same with a half going *up*. A plain `round()` would move both halves away from zero, so upwards: with a bid of 3552.5 it would give 3553 and make our two quotes lopsided.

Then `min(..., best_ask - 1 cent)`: a bid may never reach the best offer. With a strong lean the formula can ask for that. The order would trade at once and *pay* the spread, which is the opposite of the plan.

### Measuring volatility: `observe` (`market_maker.cpp:185`)

```cpp
// market_maker.cpp, lines 191 to 203
const Price twice_mid = *bid + *ask;
if (last_twice_mid_) {
    const std::int64_t change = twice_mid.raw - last_twice_mid_->raw;
    seconds_.push_back({.squared_change = change * change, .spread = ask->raw - bid->raw});
    sum_.squared_change += seconds_.back().squared_change;
    sum_.spread += seconds_.back().spread;
    if (seconds_.size() > static_cast<std::size_t>(window_.count())) {
        sum_.squared_change -= seconds_.front().squared_change;
        sum_.spread -= seconds_.front().spread;
        seconds_.pop_front();
    }
}
last_twice_mid_ = twice_mid;
```

Once a second: by how much did the mid change? Square it, add it to the sum, drop the oldest second once there are more than 300. The average of the squares is the variance.

It's a moving window with whole numbers, so nothing drifts (M7 uses the same idea). Quoting begins at 9:36, but the timer starts `warm_up()` seconds earlier (`market_maker.cpp:25`). So at 9:36 the five minutes of history are already there.

**The spread is measured in the same place.** That gives `h`. If a stock's spread is usually 1 cent, `h` is 0.5, and with no risk the model quotes 0.5 cents on each side of the mid: right at the best prices.

### Closing: three steps that can't be hurried (`market_maker.cpp:72`)

```cpp
// market_maker.cpp, lines 72 to 81
void MarketMaker::close_position() {
    cancel(bid_);
    cancel(ask_);
    // Not before both are gone, or they could still change what we hold.
    if (bid_.id == 0 && ask_.id == 0 && closing_.id == 0 && position_ != 0) {
        const auto qty = static_cast<Qty>(std::abs(position_));
        const Side side = position_ > 0 ? Side::Sell : Side::Buy;
        closing_ = {.id = gateway_->send_market(side, qty), .left = qty};
    }
}
```

At 15:55 it's called on every book change and does whatever is possible *now*:

1. First call: cancel both quotes. They're still there, so no more happens.
2. Later calls: still waiting for an answer.
3. Both gone: now `position_` can't change any more. Send one market order for exactly that amount.

`closing_.id == 0` prevents a second market order while the first is on its way. Without it, each book change in those 50 µs would sell our position again.

### Counting the overstatement (`experiment.py:122`)

```python
# experiment.py, lines 125 to 135
(row, naive_minutes), (other, queue_minutes) = naive, queue
difference = naive_minutes - queue_minutes
return {
    "symbol": row["symbol"],
    "strategy": row["strategy"],
    "latency_us": row["latency_us"],
    "naive": row["net_profit"],
    "queue": other["net_profit"],
    "overstated_by": row["net_profit"] - other["net_profit"],
    "standard_error": float(difference.std(ddof=1) * np.sqrt(len(difference))),
}
```

`naive_minutes` and `queue_minutes` are profits per minute, about 390 of them, from two runs that saw the same market. The error comes from how much the *difference* jumps from minute to minute:

- One minute's difference varies by `std`.
- A **sum** of n independent values varies by `std × √n`. That's the square-root law: errors partly cancel, so it isn't `std × n`.

INTC: overstated by $644 with an error of $102. 644 / 102 = 6.3 errors away from zero, so luck is out of the question.

### What would go wrong if...

| Change | Consequence |
|---|---|
| Send the new quote together with the cancel | The old one may still fill. Both together break the 500 limit |
| `held + size >= max_position` | It could never hold the full 500: a stricter limit than the one we claim |
| Leave out `cancelling` | A new cancel on every book change, and a stream of `CancelRejected` |
| Leave out the `min` and `max` guard | With a lot of inventory, quotes cross the spread and pay instead of earning |
| Measure σ² since the start of the day | The wild opening would make it careful until the evening |
| Tune γ until the profit looks good | You'd have measured luck. See study question 3 |

<a id="m6-13"></a>
## 13. Study questions (with answers)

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

**Q8. We're short 90 shares, and our bid is above everyone else's. Is that a bug?**
<details><summary>Answer</summary>

No, it's the lean. Holding −0.9 lots moves the centre price up by 0.9 × 2.2, about two cents. We bid more to buy back, and ask more so that we don't sell even more.
</details>

**Q9. Why does `quote` never replace an order directly?**
<details><summary>Answer</summary>

It cancels, and sends a new order only after hearing that the old one is gone. Until then the old one can still fill, and both together could break the limit.
</details>

---

# M7: Predicting the next half second

**Status:** done (2026-12-29). 169 C++ and 82 Python tests.

## Contents
0. [Words you need first](#m7-0)
1. [The result](#m7-1)
2. [The parts](#m7-2)
3. [Features: strictly before](#m7-3)
4. [The label is made somewhere else](#m7-4)
5. [Giving the prediction to the strategy](#m7-5)
6. [Why accuracy is useless here](#m7-6)
7. [The bug that looked like a finding](#m7-7)
8. [Why a right prediction earns so little](#m7-8)
9. [How it's tested](#m7-9)
10. [What it doesn't show](#m7-10)
11. [Code walkthrough](#m7-11)
12. [Study questions (with answers)](#m7-12)

<a id="m7-0"></a>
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

<a id="m7-1"></a>
## 1. The result

- **Predictable? Yes.** On MSFT, 74% of the moves in an unseen afternoon were called correctly.
- **LightGBM better than logistic regression? No clear winner.**
- **More profit? Not proven.** The gains are smaller than two standard errors, and every run still loses.

The full write-up is Part 2 of [FINDINGS.md](../python/research/FINDINGS.md).

<a id="m7-2"></a>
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

<a id="m7-3"></a>
## 3. Features: strictly before

A row for 13:00:00.0 knows every event **before** that nanosecond, and none at it. The line that decides:

```cpp
for (; event != events.end() && time_of(*event) < now; ++event) {
```

`<=` there would be a leak of one nanosecond. It sounds harmless, but the strategy might not have received that event yet.

**Sums that never drift.** "Order flow of the last second" is a queue of changes and a running sum: add the new ones, subtract the old. With `double`, each step rounds, and after millions of steps the sum is slightly wrong. These are whole shares in `int64_t`, so it's always exact. In Java you'd use an `ArrayDeque<Entry>` and a `long`.

<a id="m7-4"></a>
## 4. The label is made somewhere else

C++ produces the features. Python adds the label by looking five rows ahead. So the feature code **has no future to look at**, just as M4's strategies had none.

<a id="m7-5"></a>
## 5. Giving the prediction to the strategy

The plan was to run the models inside C++. There's a simpler way that's just as honest:

1. The prediction for 13:00:00.000000 uses data from before that moment.
2. With a delay of 50 µs, the strategy has that data at 13:00:00.000050.
3. So it's told the prediction then, not earlier.

A test proves that it's the same: a strategy looks at **its own delayed book** at each of those moments and compares it with the features. They match, thousands of times. Now any model works, without a line of C++.

<a id="m7-6"></a>
## 6. Why accuracy is useless here

MSFT's price stays put in 85.3% of the half seconds.

| | Accuracy | Log loss | Direction, when it moved |
|---|---|---|---|
| Always "no change" | 85.3% | 0.588 | no idea |
| Logistic | 85.3% | **0.477** | **74%** |

Same accuracy, very different models. Even with a strong signal, "no change" is usually still the likeliest answer. The knowledge is in the probabilities.

<a id="m7-7"></a>
## 7. The bug that looked like a finding

In the first run, LightGBM was *worse than the lazy baseline* on nearly every stock. It would have made a neat story: "simple beats complex".

But logistic regression found a strong signal in the same data. A model that can express more shouldn't find nothing. So I checked how it had trained: **one tree**, where it should have used about a hundred.

LightGBM adds trees until a check on separate data stops improving. I had passed labels −1, 0, 1. It translates them to 0, 1, 2 for training, but in version 4.7 not for that check. So it was marked against the wrong answers: it reported a loss of 1.64, and the real one was 0.66.

**The lesson:** be as suspicious of a bad result as of a good one. A test now compares the reported loss with one worked out by hand.

<a id="m7-8"></a>
## 8. Why a right prediction earns so little

![Profit with and without a signal](images/signal_profit.png)

**The prediction is smaller than a tick.** On MSFT it's worth 0.06 cents on average, and a quote moves by a whole cent. It's like knowing that a 100-rupee note will be worth 100.06: true, and hard to use.

**It's also late.** The harm after a fill mostly happens within 10 ms. Our samples are 50 ms old on average.

The grey bar is the **oracle**, which knows the real future. It turns AAPL's loss of $693 into a profit of $1,209. Without that bar you couldn't tell "the signal is weak" from "the wiring is broken".

<a id="m7-9"></a>
## 9. How it's tested

- **By hand:** the lesson's order flow example, and a small market with every feature worked out.
- **The future is replaced:** two markets are equal up to a moment and different from that very nanosecond. All earlier rows must match exactly.
- **The same numbers two ways:** ten windows of 100 ms must add up to the one-second window.
- **26 planted bugs.** One got through: comparing a run with another *stock's* run. My test had only one stock. It's caught now.

<a id="m7-10"></a>
## 10. What it doesn't show

- **One afternoon.** INTC's +$55 ± 31 could be real or luck.
- **The model takes no time to compute.**
- **One way to use the signal.** Cancelling when it turns against us wasn't tried.

<a id="m7-11"></a>
## 11. Code walkthrough

### One row is a snapshot between two events (`features.cpp:204`)

```cpp
// features.cpp, lines 215 to 223
Extractor extractor;
auto event = events.begin();
for (Timestamp now = start; now <= end; now.ns += step) {
    for (; event != events.end() && backtest::time_of(*event) < now; ++event) {
        extractor.on_event(*event);
    }
    rows.push_back(extractor.row(now));
}
return rows;
```

Two clocks run through the day: `now` in steps of 100 ms, and the events. Before each row, all events *earlier* than `now` are processed.

```
events:   . .   ...    .  .   | ..      .   |
time:   32.100              32.200        32.300
                              ^
                              row for 32.200 knows everything left of the line.
                              An event at exactly 32.200000000 belongs to the next row.
```

`event` isn't reset between rows. The whole day is read once, whatever the interval is.

### Order flow, on five real changes (`features.cpp:187`)

```cpp
// features.cpp, lines 187 to 202
std::int64_t order_flow(const TopOfBook& before, const TopOfBook& after) {
    std::int64_t flow = 0;
    if (after.bid >= before.bid) {
        flow += after.bid_qty;
    }
    if (after.bid <= before.bid) {
        flow -= before.bid_qty;
    }
    if (after.ask <= before.ask) {
        flow -= after.ask_qty;
    }
    if (after.ask >= before.ask) {
        flow += before.ask_qty;
    }
    return flow;
}
```

The idea: compare the best prices before and after each change, and ask *did demand grow or did supply shrink?*

**Real:** MSFT, the 100 ms before 13:00:32.2. Five changes of the best prices:

| Time | Bid | Ask | What happened | Flow |
|---|---|---|---|---|
| 32.155998 | 158.00 × 2,308 | 158.02 × 700 | 100 more shares at the bid | +100 |
| 32.156103 | 158.00 × 2,408 | 158.02 × 700 | 100 more | +100 |
| 32.156108 | **158.01** × 200 | 158.02 × 700 | A better bid, with 200 shares | +200 |
| 32.156149 | 158.01 × 300 | 158.02 × 700 | 100 more | +100 |
| 32.173061 | 158.01 × 100 | 158.02 × 700 | 200 shares leave | −200 |
| | | | **ofi_100ms** | **+300** |

Take the third row through the code. The bid rose, so only the first `if` holds: `flow += 200`, all shares at the new price count as new demand. The ask didn't change, so *both* ask branches run: −700 + 700 = 0. When a price stays, the two branches together give exactly the change in shares. That's why there are four `if`s and no `else`.

**The complete row** for 13:00:32.2, from the program:

| Feature | Value | How |
|---|---|---|
| `imbalance_1` | −0.75 | (100 − 700) / (100 + 700) |
| `imbalance_5` | +0.10 | The same over five levels |
| `ofi_100ms`, `ofi_1s` | +300, +600 | |
| `spread_ticks` | 1 | 158.02 − 158.01 |
| `return_1s` | +1.0 | The mid rose by a cent in a second |
| **label** | **−0.5** | Half a second later the mid was half a cent *lower* |

Order flow said up. The imbalance said down: 100 shares wanted against 700 offered. This time the imbalance was right. One row proves nothing, but it shows why a model gets *several* features: they can disagree, and it learns how much each one is worth.

### `Window`: a sum that forgets (`features.cpp:23`)

```cpp
// features.cpp, lines 27 to 38
void add(Timestamp time, std::int64_t amount) {
    entries_.push_back({.time = time, .amount = amount});
    sum_ += amount;
}
// Forgets what is older than [now - length, now), then returns the sum.
std::int64_t sum(Timestamp now) {
    while (!entries_.empty() && entries_.front().time.ns + length_ < now.ns) {
        sum_ -= entries_.front().amount;
        entries_.pop_front();
    }
    return sum_;
}
```

New entries go in at the back, old ones leave at the front. Each entry is added once and removed once, so the cost doesn't depend on the length of the window. `length_` and `now` are combined as `time + length < now`, not as `time < now - length`: these are unsigned numbers, and `now - length` would wrap around in the first seconds of a day.

### `on_event`: before, then after (`features.cpp:79`)

```cpp
// features.cpp, lines 79 to 91
void Extractor::on_event(const MarketEvent& event) {
    const Timestamp now = backtest::time_of(event);
    // Before the book changes: afterwards the order that traded may be gone.
    const std::int64_t bought = bought_minus_sold(event);
    exchange_.on_market(event);
    const std::optional<TopOfBook> after = exchange_.is_open() ? top() : std::nullopt;
    if (!after) {
        forget();
        return;
    }
    if (!top_) {
        since_ = now;
    } else {
```

`bought_minus_sold` comes *before* the book changes. The message says "order 123 traded". Whether that was a buyer or a seller is only known from the order, and it may be gone afterwards. It's the same trap as in `Exchange::on_market`.

If a side is empty or the stock is halted, `forget()` clears everything. A window that spans a halt would mix two different markets. `since_` starts again, and for the next 10 seconds all rows are marked invalid (`features.cpp:113`). Better no row than one with half a history.

### The label is made in Python (`dataset.py:39`)

```python
# dataset.py, lines 39 to 46
def add_label(table: pd.DataFrame) -> pd.DataFrame:
    """`move`: cents the mid changes over the next HORIZON. `direction`: its sign."""
    ahead = HORIZON // INTERVAL
    later = table["twice_mid"].shift(-ahead)
    known = table["valid"] & table["valid"].shift(-ahead, fill_value=False)
    move = (later - table["twice_mid"]) / 2 * 100 / PRICE_SCALE
    table = table.assign(move=move, direction=np.sign(move))
    return table[known].astype({"direction": int}).reset_index(drop=True)
```

`shift(-5)` moves the column up by five rows: each row gets the value from 500 ms later.

```
row        twice_mid     later (shift -5)    move in cents
32.200     3,160,300     3,160,200           (−100) / 2 × 100 / 10,000 = −0.5
32.300     ...
```

At the end of the day there's no "later", and in a halt it isn't valid. Such rows are dropped by `known`. Filling them with 0 would teach the model that nothing happens before a halt.

`split` (`dataset.py:54`) cuts by time and leaves a gap:

```
9:36                                   12:59    13:00                    15:55
|------------- training ----------------|  gap   |-------- test ----------|
                                         1 minute
```

### From three chances to cents (`models.py:32`)

A model returns for each moment three probabilities: down, same, up. The market maker needs one number: *by how much should I move?*

```python
# models.py, lines 32 to 35
def expected_move(self, rows: pd.DataFrame) -> np.ndarray:
    """Cents."""
    chance = self.probabilities(rows)
    return chance[:, 0] * self.down + chance[:, 2] * self.up
```

Take an average rise of +0.6 cents and an average fall of −0.6 (made up). For chances of 5%, 80% and 15%:

```
expected move = 0.05 × (−0.6) + 0.15 × (+0.6) = +0.06 cents
```

"Same" counts as zero, so it doesn't appear. That's how a clear opinion, up is three times as likely as down, becomes a tiny number. It's the reason for section 8.

### Is one model really better? (`python/research/ml/evaluate.py:38`)

```python
# evaluate.py, lines 44 to 46
gain = log_losses(other, rows["direction"]) - log_losses(model, rows["direction"])
minutes = pd.Series(gain).groupby(rows["time_ns"].to_numpy() // MINUTE).mean()
return float(gain.mean()), float(minutes.std(ddof=1) / np.sqrt(len(minutes)))
```

For each row, how much smaller is the model's loss? Then the average for each *minute*, and the error from the spread of those minutes. An afternoon has 105,000 rows but only 175 minutes, and √105,000 / √175 ≈ 24: counted by rows, the error would look up to 24 times smaller than it should.

### The prediction reaches the strategy (`market_maker.cpp:161`)

```cpp
// market_maker.cpp, lines 161 to 175
void AvellanedaStoikov::on_timer(Timestamp now) {
    // Each prediction has its own timer. If the timer of the base class is due at the same
    // moment, there are two calls, and it doesn't matter which one gets which.
    const bool predicted = signal_ != nullptr && next_prediction_ < signal_->times.size() &&
                           now >= arrival(next_prediction_);
    if (!predicted) {
        MarketMaker::on_timer(now);
        return;
    }
    expected_move_ = signal_->moves[next_prediction_++];
    if (next_prediction_ < signal_->times.size()) {
        gateway().set_timer(arrival(next_prediction_));
    }
    requote(now);
}
```

```mermaid
sequenceDiagram
    participant D as Market data
    participant F as Feature row
    participant S as AvellanedaStoikov
    Note over D: events before 13:00:32.200000
    D->>F: row and prediction for 32.200000
    Note over D,S: 50 µs delay, the same as for the data itself
    F->>S: timer at 13:00:32.200050
    S->>S: expected_move_ = +0.06
    S->>S: requote: mid + 0.06 is the new centre
```

`arrival()` (`market_maker.cpp:149`) adds the delay. Each prediction sets the timer for the next one, so only one is waiting at any time.

Both kinds of timer end in the same `on_timer`. If one of the base class and one of ours are due at the same nanosecond, two calls come, and the code can't tell which is which. It doesn't need to: the first call takes the prediction, the second does the rest.

The run without a signal gets predictions too, all of them zero (`study.py:91`). So both runs have the same timers and ask for quotes at the same moments. The only difference left is the prediction. In an experiment, *change one thing*.

### Cheating on purpose (`study.py:65`)

| Mistake | In code | Why it cheats |
|---|---|---|
| Random split | `random(len(table)) < 0.8` | The row at 13:00:00.1 is in training, 13:00:00.2 is in the test. They share 80% of their label's half second |
| Peeking feature | `return_1s.shift(-5)` | "The last second" ends half a second after now: it contains the answer |

A single number, −5, makes the difference between an honest study and a sensational one. If your own result looks like the row "feature that peeks", look for a shift.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `time_of(*event) <= now` | The row knows an event the strategy might not have |
| `signal_delay_ns = 0` with 50 µs of data delay | The strategy hears a summary of data before the data |
| Scale the features with the mean of the *whole* day | The training knows something about the afternoon. The pipeline at `models.py:51` learns it from the training rows only |
| No `valid` check on the later row | Labels from inside a halt |
| Give LightGBM the labels −1, 0, 1 | It stops after one tree. See section 7 |

<a id="m7-12"></a>
## 12. Study questions (with answers)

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

**Q8. The best bid rises by a cent to a level with 200 shares, and the ask doesn't change. What is the order flow?**
<details><summary>Answer</summary>

+200. A better bid counts all its shares as new demand. For the unchanged ask, both branches run and cancel each other out.
</details>

**Q9. Why does the run without a signal get predictions of zero, instead of none?**
<details><summary>Answer</summary>

So that both runs have the same timers and requote at the same moments. Then only the content of the predictions differs.
</details>

---

# M8: An assistant that can't make up numbers unnoticed

**Status:** done (2026-12-29). 51 Java and 107 Python tests.

## Contents
0. [Words you need first](#m8-0)
1. [The result](#m8-1)
2. [The parts](#m8-2)
3. [One question, step by step](#m8-3)
4. [Why a prompt isn't enough](#m8-4)
5. [Mistakes go to the model, failures to you](#m8-5)
6. [What Spring AI hides](#m8-6)
7. [The bug that looked like a wrong key](#m8-7)
8. [Two models, never mixed](#m8-8)
9. [How it's tested](#m8-9)
10. [What it doesn't do](#m8-10)
11. [Code walkthrough](#m8-11)
12. [Study questions (with answers)](#m8-12)

<a id="m8-0"></a>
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

<a id="m8-1"></a>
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

<a id="m8-2"></a>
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

<a id="m8-3"></a>
## 3. One question, step by step

"Why did the market maker lose money at 200 µs?"

1. Spring sends the rules, the question and a description of six tools.
2. The model answers: *call `get_experiment` with `latency_us = 200`*. It runs nothing itself.
3. Our method asks the Python API, **writes the table down as evidence**, and returns it.
4. The model wants the table for 0 µs too, to compare.
5. Now it answers, as JSON: a text, and a list of figures with their sources.
6. `NumberCheck` looks up every figure in the evidence.

In the first real run it found the reason you know from M6: prices moved against the market maker after its fills, more than without delay, and fees weren't the cause, because they were rebates.

<a id="m8-4"></a>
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

<a id="m8-5"></a>
## 5. Mistakes go to the model, failures to you

| What happened | Who is told | Why |
|---|---|---|
| Unknown stock, wrong filter | The model | It can correct itself |
| Python API is down | You | The model can't fix it, and would invent an excuse |
| 8 tool calls used | The model: "answer with what you have" | It may still have enough |
| It keeps calling anyway | You | Stop paying for a loop |

In Spring terms: the first is a 400, the second a 503.

<a id="m8-6"></a>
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

<a id="m8-7"></a>
## 7. The bug that looked like a wrong key

Google said: *API key not valid*. The easy conclusion is that the key was pasted badly. But the same key worked when sent directly to Google. So the app was sending something else. A small listener on the Mac compared the two without printing them: **different, 33 characters long**.

33 is the length of `${spring.ai.google.genai.api-key}`. The setting's *name* was sent instead of its value, because Spring made that object too early, before it could fill in placeholders.

All tests were green. The fake Gemini in my tests **never looked at the key**.

**The lesson:** a fake only tests what it checks. It checks the key now. And before blaming the input, look at what's really sent.

<a id="m8-8"></a>
## 8. Two models, never mixed

If Gemini fails, Groq starts the question **again from the beginning**, with new tools and empty evidence. Continuing halfway would give an answer that rests on two models, and nobody could say which one was right or wrong.

`gpt-oss-120b` was the first backup. It failed three of three questions: it "called" its final answer as if it were a tool. Qwen answered the same three.

<a id="m8-9"></a>
## 9. How it's tested

- **A scripted model** says exactly what the test wants, such as calling tools forever. Real models are too moody for a test.
- **Real HTTP** to fake servers, so timeouts and errors are real ones.
- **Tests never see your keys.** The build removes them, so a test can't cost money.
- **42 planted bugs.** 41 were caught. The last one showed that a precaution of mine did nothing, so it's gone.

<a id="m8-10"></a>
## 10. What it doesn't do

- **It can't judge explanations.** Real numbers can support a wrong story, as with Tesla.
- **It remembers nothing** between questions.
- **Free quotas are small.** In December 2026: 20 requests a day for `gemini-helium`, about seven questions.
- **The score is of one day.** Models change, and so do their answers.

<a id="m8-11"></a>
## 11. Code walkthrough

```mermaid
sequenceDiagram
    participant U as Browser
    participant A as Assistant
    participant G as Gemini
    participant T as BacktestTools
    participant P as Python API
    participant N as NumberCheck
    U->>A: POST /ask
    A->>G: rules, question, 6 tool descriptions
    G-->>A: please call get_experiment(maker_runs, MSFT, latency 200)
    A->>T: getExperiment(...)
    T->>P: GET /experiments/maker_runs?symbol=MSFT&latency_us=200
    P-->>T: rows
    T->>T: write them down as evidence
    T-->>G: rows
    G-->>A: JSON: answer and figures
    A->>N: check(question, answer, evidence)
    N-->>A: figures found, numbers without a source
    A-->>U: answer, table, warning if needed
```

### `ask`: one time limit around everything (`Assistant.java:69`)

```java
// Assistant.java, lines 69 to 81
public Reply ask(String question) throws TimeoutException, InterruptedException {
    Future<Reply> reply = threads.submit(() -> answer(question));
    try {
        return reply.get(properties.questionTimeout().toMillis(), TimeUnit.MILLISECONDS);
    } catch (ExecutionException error) {
        if (error.getCause() instanceof RuntimeException cause) {
            throw cause;
        }
        throw new IllegalStateException(error.getCause());
    } finally {
        reply.cancel(true);
    }
}
```

A question can be slow in many ways: a slow model, a slow tool, ten quick tools. Limiting each one doesn't limit the sum. So the whole work runs in a virtual thread, and `reply.get(3 minutes)` waits for it.

- **`cancel(true)` in `finally`** interrupts the thread. Without it, the work would go on after the user got an error, and go on costing money.
- **`ExecutionException`** wraps whatever happened in the other thread. It's unwrapped, so the controller sees the real exception and can choose the status.

### `answer`: main model, then backup (`Assistant.java:83`)

```java
// Assistant.java, lines 83 to 97
private Reply answer(String question) {
    for (ChatClient client : clients.subList(0, clients.size() - 1)) {
        try {
            return answer(question, client);
        } catch (BacktesterException error) {  // Another model wouldn't help.
            throw error;
        } catch (RuntimeException error) {
            if (Thread.currentThread().isInterrupted()) {  // Out of time.
                throw error;
            }
            log.warn("The main model failed, so the backup starts this question again", error);
        }
    }
    return answer(question, clients.getLast());
}
```

The list has one or two clients. The loop tries all but the last, and the last one may fail for real. Two exceptions don't lead to the backup:

| What failed | Backup? | Why |
|---|---|---|
| Quota, timeout or error at Gemini | yes | Another provider may work |
| `BacktesterException` | no | Our Python API is down. A second model can't fix that |
| The thread was interrupted | no | The three minutes are over |

**`new BacktestTools(...)` for each attempt** (`Assistant.java:101`). The object holds the counters and the evidence of *one* attempt. As a singleton bean, the usual Spring way, one user's numbers would become another user's evidence. In Spring terms, this is request scope, made by hand.

### `use`: every tool goes through here (`BacktestTools.java:187`)

```java
// BacktestTools.java, lines 187 to 199
private JsonNode use(String tool, Map<String, Object> arguments,
                     Function<JsonNode, Map<String, JsonNode>> bySource, Supplier<JsonNode> call) {
    if (!countCall()) {
        return problem("No more tool calls for this question. Answer with what you have.");
    }
    try {
        JsonNode content = call.get();
        evidence.add(new Evidence.Result(tool, arguments, bySource.apply(content)));
        return content;
    } catch (BacktestApi.Refused refused) {
        return problem(refused.getMessage());
    }
}
```

Three jobs in one place, so that a new tool can't forget one of them:

1. **Count.** Calls 1 to 8 work. Calls 9 to 11 get "no more tool calls, answer with what you have". Call 12 throws, and the question ends (`BacktestTools.java:205`).
2. **Write down** what came back, before the model sees it.
3. **Translate mistakes.** `Refused` becomes a JSON object with an `error` that the model reads. *"signal_scores has no column 'latency_us'"* is a sentence it can act on.

**`@Tool(description = ...)` is part of the program.** The model chooses by these texts alone. "Prefer this to new backtests" in `BacktestTools.java:41` saves time and quota, and it's just a sentence.

### Splitting the evidence of a comparison (`BacktestTools.java:154`)

`compare_runs` returns several runs in one JSON document. Stored as a whole, *any* number in it would count for *every* run. If the model mixed up two runs, the check would say "found". So `byRun` takes the document apart, and each run gets only its own numbers. The first version had this bug.

### `isRounded`: when are two numbers the same? (`NumberCheck.java:100`)

```java
// NumberCheck.java, lines 100 to 108
static boolean isRounded(BigDecimal written, BigDecimal actual) {
    int decimals = Math.max(0, written.stripTrailingZeros().scale());
    if (actual.setScale(decimals, RoundingMode.HALF_UP).compareTo(written) != 0
            && actual.setScale(decimals, RoundingMode.HALF_EVEN).compareTo(written) != 0) {
        return false;
    }
    BigDecimal error = written.subtract(actual).abs();
    return error.compareTo(actual.abs().multiply(LARGEST_ERROR)) <= 0;
}
```

The tool said −1010.438. The model may round. Which values are fine?

| Model writes | Decimals | −1010.438 rounded to that | Accepted? |
|---|---|---|---|
| −1010.44 | 2 | −1010.44 | yes |
| −1010.4 | 1 | −1010.4 | yes |
| −1010 | 0 | −1010 | yes |
| −1000 | 0 | −1010 | **no**, too rough |
| −1010.45 | 2 | −1010.44 | **no** |

**The last two lines** are for small numbers. A mark-out of 0.04 cents, rounded to whole numbers, is 0. Then "0" would be right for every small value in the table. So rounding may change a number by at most a tenth of itself: 0.04 may be moved by 0.004, and 0 is off by 0.04. Refused.

**Why two rounding modes?** 0.125 becomes 0.13 by the school rule and 0.12 by the banker's rule. Python rounds the second way, many models the first. Both are honest.

`BigDecimal`, not `double`: this compares *decimal digits*, and 0.1 has no exact `double`. Also note `compareTo`, not `equals`: for `BigDecimal`, `1.0` and `1.00` aren't `equals`.

### Reading the text (`NumberCheck.java:59`)

```java
// NumberCheck.java, lines 68 to 78
String text = withoutNames(answer.answer(), evidence);
Set<String> unverified = new LinkedHashSet<>();
for (Matcher number = NUMBER.matcher(text); number.find(); ) {
    BigDecimal value = parse(number.group(1));
    boolean percent = number.group(2) != null;
    boolean known = settings.contains(value.stripTrailingZeros())
            || figures.stream().anyMatch(f -> f.verified() && shows(value, percent, f.found().abs()));
    if (!known) {
        unverified.add(number.group().strip());
    }
}
```

Take this made-up sentence: *"At 200 µs on 30 December 2019, MSFT lost $1,010.44, about 74% as maker."*

1. `withoutNames` removes what only looks like a number: run ids, dates, times, list markers. "30 December 2019" is gone.
2. The pattern `NUMBER` finds `200`, `$1,010.44` and `74%`.
3. `200` is a **setting**: it was in the arguments of the tool call.
4. `1,010.44` matches the figure −1010.438, without its sign.
5. `74%` is compared with each figure and with each figure × 100, so a field that holds 0.7416 matches.

Any number that none of this explains lands in `unverified`, and the page shows a warning.

**What do we do with an unverified number?** Nothing is deleted or corrected. The user sees the answer *and* the warning. Ten of the fifteen warnings in the evaluation were correct numbers that the model hadn't listed. Hiding those answers would have helped nobody.

### Two kinds of failure, two exceptions (`BacktestApi.java:50`)

```java
// BacktestApi.java, lines 50 to 61
private JsonNode call(RestClient.RequestHeadersSpec<?> request) {
    try {
        return request.retrieve().body(JsonNode.class);
    } catch (RestClientResponseException error) {
        if (error.getStatusCode().is4xxClientError()) {
            throw new Refused(error.getResponseBodyAsString());
        }
        throw new BacktesterException.Unavailable(error);
    } catch (ResourceAccessException error) {  // No connection, or a timeout.
        throw new BacktesterException.Unavailable(error);
    }
}
```

This method decides who gets to hear about a problem: a 4xx is the model's mistake, everything else is ours. By default, Spring AI tells *every* exception to the model, which then writes a friendly paragraph around it. One bean changes that (`AssistantConfiguration.java:36`): our own `BacktesterException` ends the question, and `AskController` makes a 503 or 502 from it.

### The Python side: a run is a folder (`runs.py:80`)

```python
# runs.py, lines 80 to 92
def start(self, config: RunConfig) -> str:
    """Returns at once. Does nothing if this run is done or on its way."""
    run_id = config.run_id()
    with self._lock:
        if self._status_of(run_id) in ("queued", "running", "done"):
            return run_id
        path = self.folder / run_id
        path.mkdir(parents=True, exist_ok=True)
        (path / "error.txt").unlink(missing_ok=True)
        _write_json(path / "config.json", config.settings())
        self._status[run_id] = "queued"
    self._pool.submit(self._work, run_id, config)
    return run_id
```

A backtest takes seconds, too long for a normal request. So `POST /backtests` answers at once with 202 and an id, and the work goes to a pool. The caller asks again until it's done (`BacktestTools.java:166`, every 200 ms).

**The id comes from the settings** (`runs.py:46`): sorted JSON, SHA-256, six characters. The same question gives the same id, and the `if` returns the finished run at once. Leaving out γ and writing the default give the same id too, because `settings()` fills it in first.

**How is a finished run recognised after a restart?** By its files (`runs.py:103`):

| In the folder | Status |
|---|---|
| `summary.json` | done |
| `error.txt` | failed |
| Only `config.json`, and no thread is working on it | interrupted |

That's why `summary.json` is written **last** (`runs.py:144`), and under another name first (`runs.py:200`): `replace` is atomic. A reader sees no file or a whole one, never a half. You know this trick from the snapshots in your Raft project: write to a temporary file, then rename.

### What would go wrong if...

| Change | Consequence |
|---|---|
| `BacktestTools` as a singleton bean | Users share counters and evidence. An invented number may match someone else's result |
| The limit only in the prompt | A model that ignores it calls tools forever |
| Evidence stored after the answer | It would be the model's version of the numbers, not the tool's |
| Tell the model that the API is down | It apologises in fluent English, and the page shows an "answer" |
| Match numbers against all fields | In hundreds of values, an invented one is found by luck |
| Continue with the backup halfway | An answer that rests on two models, and evidence that nobody can assign |

<a id="m8-12"></a>
## 12. Study questions (with answers)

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

**Q9. The tool said 0.04 and the model writes 0. Rounded to whole numbers that's right. Does the check accept it?**
<details><summary>Answer</summary>

No. Rounding may change a number by at most a tenth of itself. Otherwise 0 would be a correct figure for every small number.
</details>

**Q10. Why is `summary.json` written last, and under another name first?**
<details><summary>Answer</summary>

Its existence means that the run is complete. If the program stops earlier, the file is missing and the run counts as interrupted. The rename is atomic, so nobody can read half a file.
</details>

---

# M9: Numbers that anyone can check

New code: `python/research/reproduce.py`, `make reproduce`. No new features.

## Contents

- [0. Words you need first](#m9-0)
- [1. The result](#m9-1)
- [2. Asking the documents, not a list](#m9-2)
- [3. What it found](#m9-3)
- [4. Three kinds of numbers](#m9-4)
- [5. The README, for a reader in a hurry](#m9-5)
- [6. Cleaning up](#m9-6)
- [7. What it doesn't do](#m9-7)
- [8. Code walkthrough](#m9-8)
- [9. Study questions](#m9-9)

<a id="m9-0"></a>
## 0. Words you need first

| Word | Meaning |
|---|---|
| **reproducible** | Somebody else, with the same code and data, gets the same number |
| **deterministic** | The same input always gives the same output |
| **tie** | A number exactly halfway between two roundings, such as 12,336.5 |
| **lock file** | The exact version of every library that was used |
| **dead code** | Code that nothing uses |

<a id="m9-1"></a>
## 1. The result

`make reproduce` starts from NASDAQ's raw file and makes the numbers of the documents again:

| | |
|---|---|
| Lines of the documents made again and looked up | 96 of 96 |
| Files with recorded results compared, value by value | 8, no difference |
| Mistakes it found in the documents | 4, all small |
| Time | about 3 minutes for the exact part, 20 minutes with the speeds |

<a id="m9-2"></a>
## 2. Asking the documents, not a list

The obvious way is a list of expected values in the script:

```python
expected = {"MSFT naive": 485.40, "MSFT queue": -231.81}
```

Then there are two copies: the list and the document. Someone corrects one and forgets the other, and the check stays green while the README is wrong.

So the script works the other way round. It calculates the result, **writes the line as it should appear in the document**, and looks for that line:

```mermaid
flowchart LR
    F[("ITCH file")] --> R["Run the backtests again"]
    R --> L["Write the table line:<br/>| MSFT | +$485 | -$232 |"]
    L --> S{"Is it in<br/>the document?"}
    D["README, RESULTS,<br/>FINDINGS"] --> S
    S -- yes --> OK["Found again"]
    S -- no --> BAD["Print the new line,<br/>exit code 1"]
```

If you know Java: it's a test whose expected value is read from the documentation itself.

<a id="m9-3"></a>
## 3. What it found

**All recorded result files were identical, to the last digit.** But on the first run, 8 of 96 lines weren't in the documents. Each was looked into before anything was changed.

| Line | Recorded | New | Cause |
|---|---|---|---|
| AAPL, direction with the late feature | 95% | 94% | It's 94.499%. **The document was wrong** |
| BAC, log loss of logistic regression | 0.061 | 0.060 | It's 0.06046. **The document was wrong** |
| MSFT, error of the gain | 0.0038 | 0.0039 | It's 0.003854. **The document was wrong** |
| Full checks of a book | 32,297 | 32,306 | Right in M2, **outdated** since M3 |
| BAC, median queue (2 lines) | 12,337 | 12,336 | A tie: 12,336.5 |
| AAPL, gain with LightGBM | 224.79 | 224.78 | A tie: 224.785 |
| BAC, gain of logistic regression | 0.0182 | 0.0181 | Looked like a tie, because the file keeps 5 digits |

**The full checks** are the interesting one. Nine more checks, and still no violation. Where do nine come from? 9 of the 8,906 stocks are announced in the morning and then never used: no order, no trading status. M2 made a book at the first use, so they had none.
M3 makes every book at the announcement, so that no memory is allocated later. Those nine empty books are now checked at the end of the day too. The guess was tested by counting such stocks in the raw file: exactly 9.

**The ties** come from Python, which rounds halves to the *even* neighbour: `f"{12336.5:.0f}"` is `12336`, and `f"{12337.5:.0f}"` is `12338`. That's fair on average, but people expect 12,337. The script now rounds halves up, as Java's `RoundingMode.HALF_UP` does.

None of this changes a conclusion. But all four were in documents that had been read many times, and nobody had seen them.

<a id="m9-4"></a>
## 4. Three kinds of numbers

| Kind | Example | Check |
|---|---|---|
| Result | −$231.81 | Must be identical |
| Speed | 9.8 M messages/s | Printed beside the recorded one. A person judges |
| Answer of a language model | 17 of 20 | Not repeated: recorded with its date |

**Why no limit for speeds?** "At least 9 M" fails on a slower laptop, though nothing is wrong. "At least 2 M" passes even if the book got four times slower. Neither tells you anything.

The speeds measured in this run are in [RESULTS.md](../RESULTS.md).

<a id="m9-5"></a>
## 5. The README, for a reader in a hurry

| Before | After |
|---|---|
| First screen: what it is, then the status of the milestones | The problem, one table, one picture |
| A picture with 10 panels | Two panels, one message |
| Limits in another document | Five of them, on the page |
| Commands in one long table | Six commands in the order you'd type them |

**The picture shows the same strategy through one day**, once with each rule for fills. The lines drift apart slowly, all day. So it isn't one lucky trade: it's many small fills that the simple rule gives away.

<a id="m9-6"></a>
## 6. Cleaning up

- **Dead code:** a script counted how often each name in the C++ and Python code is used. No unused function was found. One empty file that kept a folder alive (`engine/backtest/.gitkeep`) was deleted.
- **clang-tidy:** no warnings, in all C++ files including the Python bindings. The first run seemed to find 5 problems, such as "`remaining` is not initialized" about a line that initialises it. The real cause was one missing header, for the
  benchmarks: after an error like that, the rest of what clang-tidy says can't be trusted. With the right build folder it was silent. **Read the first error first**, as with a compiler.
- **Lock file:** `requirements.lock` holds the exact Python libraries behind the results. `pyproject.toml` still says "at least", so newer ones can be tried.

<a id="m9-7"></a>
## 7. What it doesn't do

- **It checks the tables, not every sentence.** A number in the middle of a text is checked only in a few places.
- **The speeds of M3's intermediate versions can't be measured again:** they were never committed one by one. That's a mistake I'd avoid next time: one commit per change.
- **Another computer may give slightly different models.** LightGBM adds decimals in an order that can depend on the processor. Not tested. The backtests use integers for money, so they shouldn't differ.

<a id="m9-8"></a>
## 8. Code walkthrough

One file: `python/research/reproduce.py`.

### Step 1: a line of a table (`reproduce.py:67`)

```python
def row(*cells) -> str:
    return "| " + " | ".join(str(cell) for cell in cells)
```

By hand: `row("BAC", "12,337", "14.1%", "10.0%")` gives `| BAC | 12,337 | 14.1% | 10.0%`. **No bar at the end**, on purpose: one row in RESULTS.md goes on with a remark, "(about 100 orders)".

### Step 2: looking it up (`reproduce.py:50`)

```python
documents = {name: plain((root / name).read_text(encoding="utf-8")) for name, _ in lines}
return [(name, line) for name, line in lines if plain(line) not in documents[name]]
```

`plain` (`reproduce.py:45`) removes what only matters to the eye: bold type, extra spaces, and the two kinds of minus sign. `| MSFT  | **−$232**` and `| MSFT | -$232` become equal. A wrong digit doesn't.

### Step 3: rounding (`reproduce.py:72`)

```python
exact_value = Decimal(str(float(value)))
rounded = exact_value.quantize(Decimal(1).scaleb(-digits), rounding=ROUND_HALF_UP)
```

`Decimal` is Python's `BigDecimal`. Why through `str`? The double closest to 224.785 is really 224.7849999..., and rounding that gives 224.78. `str` gives the shortest text that means this double, "224.785", and that rounds to 224.79. In Java it's the difference between `new BigDecimal(224.785)` and `BigDecimal.valueOf(224.785)`.

### Step 4: several things at once (`reproduce.py:331`)

```mermaid
flowchart LR
    S["start"] --> A["market maker experiment,<br/>then signal study"]
    S --> B["message counts"]
    S --> C["replay of all books"]
    S --> D["simple strategies,<br/>4 stocks"]
    A --> E["compare"]
    B --> E
    C --> E
    D --> E
```

Correctness doesn't suffer from a busy computer, so these run together. The two big studies wait for each other, because each keeps five stocks' days in memory. The **speeds** (`reproduce.py:366`) run strictly one at a time: a neighbour would slow them down.

### Step 5: CI, without the data (`tests/python/test_reproduce.py:14`)

CI can't download 8 GB. But the recorded result files are in the repo, so a test makes the lines from *those* and looks them up. If someone edits a number in FINDINGS.md, CI fails.

### What would go wrong if...

| Change | What happens |
|---|---|
| `differences` used `a != b` only | Every missing value would count as different: in pandas, as in Java, NaN isn't equal to itself |
| `plain` also removed the minus signs | A loss written as a profit would pass |
| `output_of` ignored the exit code | A failed program's old files would be compared, and all would look well |
| The speeds ran beside the backtests | They'd be too slow, and differently each time |

<a id="m9-9"></a>
## 9. Study questions (with answers)

**Q1. Why look for lines in the document, instead of keeping expected values in the script?**
<details><summary>Answer</summary>

A second copy can differ from the first. This way the document itself is tested.
</details>

**Q2. Why may a result not differ by even one cent, when a speed may differ by 20%?**
<details><summary>Answer</summary>

A backtest is deterministic: the same events, integer money, a clock that comes from the data. Any difference means that something changed. A speed depends on heat, battery and other programs.
</details>

**Q3. Nine more full checks and no violation. Why look into it at all?**
<details><summary>Answer</summary>

Because it wasn't expected. A number that changes without a known reason may be the visible end of a bug. Here the reason was harmless, and could be shown by counting.
</details>

**Q4. What does this check NOT prove?**
<details><summary>Answer</summary>

That the numbers are right. It proves that they come from this code and this file. Correctness rests on other things: 5.8 million executions that match, the reference book, and tests with planted bugs.
</details>

**Q5. `f"{0.5:.0f}"` in Python gives 0. Why?**
<details><summary>Answer</summary>

Halves go to the even neighbour, so that rounding many numbers doesn't push the sum up. Java's `HALF_EVEN` does the same.
</details>

---

# Extra: A demo that runs in the browser

New code: `playground/`, `docs/playground/`, `python/research/site_data.py`. The engine itself didn't change.

## Contents

- [0. Words you need first](#demo-0)
- [1. The idea](#demo-1)
- [2. C++ in a browser](#demo-2)
- [3. Making up a market](#demo-3)
- [4. The mistake that only showed on screen](#demo-4)
- [5. Breaking the feed](#demo-5)
- [6. What it doesn't do](#demo-6)
- [7. Code walkthrough](#demo-7)
- [8. Study questions](#demo-8)

<a id="demo-0"></a>
## 0. Words you need first

| Word | Meaning |
|---|---|
| **WebAssembly** | A kind of machine code that every browser can run. Java's bytecode is the closest thing you know: one format, compiled on the spot for the real processor |
| **Emscripten** | The compiler that turns C++ into WebAssembly |
| **GitHub Pages** | GitHub serves the files in `docs/` as a website. Only files: no program runs on a server |
| **seed** | The number a random generator starts from. Same seed, same "random" numbers |

<a id="demo-1"></a>
## 1. The idea

The project's finding is about standing in a queue. That's easier to believe if you stand in one. On the page you place an order, and see two verdicts side by side: what a simple backtest claims, and what the queue allows.

A real moment from the page: the simple rule said "Filled after 63.1 s" while 2,400 of the 3,500 shares were still ahead.

<a id="demo-2"></a>
## 2. C++ in a browser

```mermaid
flowchart LR
    M["market.cpp<br/>makes ITCH bytes"] --> P["the engine:<br/>parser, book,<br/>checks, backtester"]
    P --> D["demo.cpp<br/>answers as JSON"]
    D --> W["web.cpp<br/>WebAssembly"]
    D --> N["native.cpp<br/>normal program"]
    W --> J["app.js draws it"]
    W --> T["test: the same text?"]
    N --> T
```

JavaScript can't see C++ classes, only plain C functions that take numbers and text. So `web.cpp` has a few of those, and each returns JSON, like a small REST API without a network.

**How do we know that the browser gives the right answers?** `demo.cpp` is compiled twice, and a test compares both programs' text for 124 questions. That works because the engine is deterministic: integer money, no clock of its own, no threads. CI does it on Linux, against the file compiled on the Mac.

One trap: `std::uniform_int_distribution` isn't the same in every standard library. The generator `std::mt19937_64` is, because the C++ standard fixes its numbers. So the market uses the generator directly.

<a id="demo-3"></a>
## 3. Making up a market

We may not publish NASDAQ's data. A made-up market needs only four rules:

1. Orders arrive at random, mostly near the best price.
2. The more orders wait, the more leave. That keeps their number near 60.
3. Most orders that leave have only just come.
4. Behind it all is a **value** that wanders by a cent now and then. Some traders know it. When the price is wrong, they take the orders on the wrong side, and others cancel theirs.

Rule 4 creates **adverse selection**: if you're filled because someone knew more, the price then moves against you. Without it, every fill is a gift. My first version had only luck, and every strategy got rich.

<a id="demo-4"></a>
## 4. The mistake that only showed on screen

The second version matched Intel's day in fill rate, shares ahead and mark-outs. The numbers looked finished. Then I placed an order on the page: 1,800 shares ahead, and 4 seconds later none.

I measured how fast a queue shrinks, in both markets:

| Shares still ahead after | 5 s | 10 s | 30 s |
|---|---|---|---|
| Intel, real | 77% | 62% | 39% |
| Made up, second version | 8% | 0% | 0% |
| Made up, now | 68% | 58% | 38% |

The orders in front cancelled far too soon. Rule 3 fixed it. **The lesson:** a model can match every number you compare and still be wrong in one you didn't.

It's still not a real market. The market maker of M6 earns *more* with honest fills here, the opposite of the real day. I could have turned the knobs until that looked right, too. Then the page would show what I want, and not what the rules lead to. The page says it instead.

<a id="demo-5"></a>
## 5. Breaking the feed

Damage one message among 24,000, and let M2's checks look at the feed:

- **Sent twice:** noticed 199 of 200 times, because an order id can't be added twice.
- **Lost:** 147 of 200. A lost "add" shows when that order trades or leaves. A lost "delete" leaves a ghost order, which shows only if the price moves through it.
- **100 shares too many:** 12 of 200. The book is possible, only wrong.

**No check can find an error that leaves a possible book.** Real systems number the messages, and NASDAQ sends every feed twice.

<a id="demo-6"></a>
## 6. What it doesn't do

- **Its profits mean nothing.** Look at the real day for those.
- **Your order doesn't influence anyone**, as in the whole project.
- **Its speed isn't the engine's speed.** 34 million messages a second is one tiny book, which fits in the processor's cache.

<a id="demo-7"></a>
## 7. Code walkthrough

### Step 1: one step of the market (`market.cpp:62`)

```cpp
const std::int64_t gap = 2 * value_ - twice_mid;
```

By hand: best bid $50.01, best ask $50.02, value $50.03. `twice_mid` is 1,000,300 and `2 * value_` is 1,000,600. The gap is 300, more than one cent (100), so sellers at $50.02 are too cheap. Their side is the **wrong side**, and 60% of the next steps go against it. Twice the mid, because half a cent isn't a whole number of units.

### Step 2: who cancels (`market.cpp:91`)

```cpp
const std::uint64_t among = chance(kFickle) ? std::min(live, kNewest) : live;
cancel(live_[live - 1 - below(among)]);
```

`live_` is sorted by age. In 95% of cases one of the 6 newest orders leaves, otherwise any. That's rule 3.

### Step 3: your order (`demo.cpp:384`)

Your clicks become lines of text: `34265000000000 B 500100 100 0` is "at 9:31:05, buy 100 at $50.01, never cancel". `Visitor` (`demo.cpp:106`) is a normal `Strategy`, like the market maker. It sets a timer for each line and sends the order then. `Demo::orders` runs it twice, once for each fill model, over the whole hour.

### Step 4: hiding the future (`app.js:160`)

The engine's answer covers the whole hour, so the page knows the end when you click. `known` is the only function that reads it, and drops everything after the clock on the screen:

```js
const fills = fate.fills.filter(fill => fill[0] <= this.now);
```

Click "Cancel", and the hour is computed again with the cancel in it. Everything before stays the same, because in the engine the future can't change the past (M4).

### Step 5: spotting the damage (`demo.cpp:242`)

`Watch` is M2's `BookBuilder` with one addition: after each message it asks whether there is a problem yet, and remembers the first message where there was.

### What would go wrong if...

| Change | What happens |
|---|---|
| The page read `fate.status` directly | Your order would show "filled" at the moment you click |
| `demo.cpp` printed `double`s without rounding | Two compilers could differ in the last digit, and the comparison would fail |
| `Watch` used the fast books | A flipped bit can make an order id huge, and M3's array is as long as the highest id: no memory left |
| `engine.js` weren't rebuilt after a change | CI fails, if one of the 124 answers changes |

<a id="demo-8"></a>
## 8. Study questions (with answers)

**Q1. Why compile the C++ instead of writing the demo in JavaScript?**
<details><summary>Answer</summary>

Then the demo would show a second engine, not this one, and each could have its own mistakes. Now a test shows that both builds answer alike.
</details>

**Q2. Both builds agree. Does that prove the answers are right?**
<details><summary>Answer</summary>

No. A mistake in the shared source would be in both. When I planted 12 bugs, my own tests at first missed six that only the comparison with the older build caught. So I added tests of what is *right*: the simple rule never fills later than the queue, a cancelled order ends after its cancel, a lost message makes the feed one shorter.
</details>

**Q3. Why does a wandering value create adverse selection?**
<details><summary>Answer</summary>

Those who know it trade only when the price is wrong. If they sell to you, the value is below your price, and the price will follow.
</details>

**Q4. Why not tune the made-up market until the market maker loses money, as on the real day?**
<details><summary>Answer</summary>

Because then the result would be put in by hand and prove nothing. The settings were chosen by queues and fills, and the profit is reported as it came out.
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
| **bitmap** | Many yes/no answers stored as single bits, so that one instruction can check 64 of them |
| **cache line** | The 64- or 128-byte block a CPU moves between memory and cache |
| **FIFO** | First in, first out |
| **fill** | An order trading, fully or partly |
| **handler** | An object whose functions the parser calls, one per message type |
| **GIL** | The lock that lets only one thread run Python at a time |
| **guard object** | An object whose destructor tidies up, however the function ends. C++'s `try/finally` |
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
| **seed** | The start value of a random generator. The same seed gives the same sequence |
| **Sharpe ratio** | Average profit divided by its wobble, per year |
| **slot** | An order's place in the pool, a 4-byte number used instead of a pointer |
| **span** | A pointer and a length: a view of memory that someone else owns |
| **standard error** | How far a measured number could be off by luck |
| **stock locate** | A stock's number for the day |
| **template** | Code the compiler generates per type; Java generics share one copy instead |
| **trampoline** | A C++ class that passes virtual calls on to Python |
| **variance** | The average squared change. Its root is the standard deviation |
| **tick** | The smallest price step: 1 cent for stocks at $1 or more |
