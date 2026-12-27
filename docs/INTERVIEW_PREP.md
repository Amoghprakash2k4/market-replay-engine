# Interview prep

Likely questions about this project, with answers written the way you'd say them. Say the **bold sentence** first; add the
rest if they dig.

**Status: Milestones 0 to 3.** Only claim what's built. The parser, order book, validation and the fast book exist. The backtester, Python layer, ML and
assistant don't yet. Sections for them are added as they're finished.

---

# The pitch

## "Tell me about this project." (60 seconds)

> I'm building a market replay and backtesting engine in C++20. It reads a full day of NASDAQ's order feed, 268 million
> messages, and rebuilds the order book of all 8,906 stocks.
>
> The part I'm proudest of is knowing it's right. The exchange can only execute an order that exists, so I checked every
> execution of the day against my books: 5.8 million, zero mismatches. I also run it against a deliberately simple
> reference book on 100,000 random sequences.
>
> Then I made it fast: about 6 times, to 9.8 million messages a second, with no heap allocation per message. I measured every change, including the ones that
> didn't help.
>
> The goal is realistic backtests. Most assume an order fills when the price touches it. With the full book I know who
> was ahead in the queue, so I can measure how much that assumption overstates profit. That part is next.

## "Why did you build it?"
**To learn where backtests lie.** I come from backend work in Java, and I wanted something where both correctness and speed are
measurable, on real data.

## Numbers to know by heart

| | |
|---|---|
| Messages, stocks | 268.7 million, 8,906 |
| Executions checked, failed | 5,822,741, **0** |
| Property test | 100,000 sequences × 40 steps |
| Parser alone | 88.6 M messages/s, about 11 ns each |
| Book, full day, no checks | 1.54 M → **9.8 M messages/s** |
| p50 / p99 / p99.9 | 500 → 42 ns / 2,416 → 834 ns / 4,041 → 2,291 ns |
| Allocations after warm-up | 315 million → 0 |
| Full replay with checks | 209 s → 53 s |
| Machine | Apple M3 Pro, 18 GB |

---

# Correctness

## "How do you know your book is correct?"
**Four independent ways, because each has a blind spot.**

1. *Real executions.* Every one must hit an existing order with enough shares at the right price. 0 of 5.8 million failed.
2. *Invariants.* No crossed book in normal trading, totals equal the sum of orders, no orders left at the end of the day.
3. *Property test.* Random operations against a slow, simple book, compared after every step.
4. *Planted bugs.* I broke the code in six ways in M2 and four in M1; the tests caught all ten. In M3, two of seven got through: one showed me a missing test, the other a condition that did nothing.

## "What could still be wrong?"
**Something both my book and my checks misunderstand.** The property test can't find that, because I wrote both books. The exchange's data
can, which is why I use both. There's also one thing I can't explain: 0.18% of executions hit an order that wasn't first in its queue. ITCH doesn't
say why, so I report it.

## "Tell me about a bug you tracked down."
**My first full run reported 8,649 crossed books and 95,739 bad prices, and the book was right.**

I didn't touch the checks until I could explain each number. Every crossing had begun while a stock was halted, when the exchange accepts orders but doesn't match
them, and cleared within about a millisecond of the restart auction. The prices were all within one cent past the displayed price, which fits
orders NASDAQ displays a tick away from what they accept. So my assumptions were wrong. I made the checks more precise, and added tests that a real
crossing right after a halt still fails.

*Follow-up: "Isn't that changing the test until it passes?"* It would be if I'd just raised a limit. Each change came from evidence
in the data, is as narrow as the evidence allows, and has a test on the failing side.

---

# Order books and markets

## "Explain price-time priority."
**Better price first; at the same price, first come first served.** So each price level is a queue, and your place decides whether you fill.

## "Why does a replace lose its place, but a partial cancel doesn't?"
**Reducing your size harms nobody behind you; anything else could.** If a replace kept its place, people would queue early with one share and enlarge it at the front.

## "Why is being first in the queue worth money?"
**The front fills on ordinary trades; the back fills mostly when the whole level is wiped out**, which is when the price is moving against you.

## "Why are there so many more cancels than trades?"
**Market makers re-quote constantly.** In my data: 118.6 million orders added, 114.4 million deleted, 5.8 million executions. So add and delete were what I optimised.

## "Can a book be crossed?"
**Not in continuous trading, because the orders would match. Yes in a halt**, until the restart auction.

## "What doesn't ITCH show you?"
**Hidden orders, until they trade, and everything on other exchanges.** So my book is NASDAQ's visible book, not the whole market.

---

# C++ and data structures

## "How do you cancel in O(1)?"
**A hash map from order id to the order's node in a linked list.** Unlink the node, subtract from the level's total. If the level is empty, remove it.

## "Why `std::map` and `std::list`? Aren't they slow?"
**Yes, on purpose. The first version's job is to be right.** It stays as the referee for the fast one. They're slow because each node is
a separate allocation somewhere in memory, so every step risks a cache miss. The fast version is about 6 times faster and must give the same answers.

## "Why integers for prices?"
**The book looks up levels by equality, and 0.10 isn't exact in binary.** Two almost-equal doubles would split one level in two. It's a struct rather than an alias, so mixing up price and quantity doesn't compile.

## "Why templates instead of virtual functions?"
**At 11 ns a message, an indirect call that can't be inlined matters.** A template tells the compiler the exact handler. The price is that the handler is fixed at compile time.
I haven't benchmarked a virtual version, so I can explain the reason but not quote a difference.

## "Why not cast the bytes to a struct?"
**It's undefined behaviour, the fields aren't aligned, and the byte order would still be wrong.** Compilers turn the byte-by-byte version into a load and a swap anyway.

## "`mmap` or `read()`?"
**`mmap`, because it's one large file read front to back: no copy, no split messages.** The cost is that disk time hides in the parser. The same parser measured 16 M/s
from disk and 88 M/s in memory, so I report them separately.

## "How do you know the parser never reads past the end?"
**I cut the data at every possible byte and parse each piece under AddressSanitizer.** One byte too far crashes. I also planted two over-reads, and both were caught.

## "What's RAII?"
**A resource belongs to an object, and its destructor releases it.** My memory-mapped file unmaps itself, even if an exception is thrown. It can be moved but not copied, or two owners would unmap it twice.

## "You're a Java developer. What was different?"
**In C++ I decide where data lives.** A `vector<Order>` is the orders themselves, side by side; an `ArrayList<Order>` is references to them. And mistakes don't throw exceptions, so I lean on
sanitizers and tests.

---

# Measuring

## "Tell me about a wrong assumption."
**I thought a memory-mapping hint was slowing the parser, so I measured it, and I was wrong.** It helped slightly. The real cause was that the file didn't fit in free memory, so I was timing the SSD. I
added a benchmark that times only the parser.

## "How did you make it faster?"
**I profiled, changed one thing at a time, and measured each.** A quarter of the time was in `malloc` and `free`, so first a memory pool: 1.7 to 2.7 million a second on my test slice. Then price levels in an array instead of a tree, and order ids indexing a
flat array instead of a hash map. That reached about 9.

## "Which change helped most?"
**Replacing the hash map with a flat array.** NASDAQ's ids are dense, about 45% used, so an array works. It costs 1.2 GB. If ids were scattered I'd use my open-addressing table, which was about half as fast.

## "What surprised you?"
**A hash table that kept neighbouring ids together had a great median and a terrible tail.** p50 fell to 84 ns, but p99.9 went from 3 to 47 microseconds, because long runs of full slots formed. The median alone would have looked like a win.

## "Tell me about an optimisation that didn't work."
**Putting the queue links inside the orders gave nothing by itself.** I kept it because later changes needed it, and recorded it as no gain. Two struct layouts made no difference either, so I dropped them.

## "How do you know it never allocates?"
**A test replaces `operator new` with a counter.** It failed at first: one allocation, from a pool that grew on a new record. I gave the pool its memory up front rather than relaxing the test. Over the real day the count is zero after warm-up.

## "How do you know the fast book is right?"
**It has to agree with two others.** Random operations against a simple reference, with prices chosen to hit the window's edges, and a full day whose output is identical to the old book's.

## "Why is p99.9 only 1.8 times better?"
**Probably because those messages touch memory that isn't in cache, and no data structure makes RAM closer.** I can't prove it: counting cache misses needs `perf` on Linux, which I haven't run.

## "How accurate are your timings?"
**The clock on my Mac moves in 42 ns steps, so I don't read anything into the p50 beyond "one step or less".** The p99 is many steps, so it's meaningful. Runs vary by 10 to 20%, so I call smaller differences noise.

---

# Behavioural

## "Did you use AI tools?"
**Yes. I worked from a written plan with an AI coding assistant, and I make sure I can explain every line.** Then prove it: offer to open any file. Never hide it if asked.

## "What would you do differently?"
**Look at the real data before writing the checks.** I'd have found out about halts and displayed prices before they looked like bugs.

## "What's missing?"
**The backtester, which is the point of the project.** And one day of data from one exchange. I'd want a busy day as well.

---

# Practice

1. Say the pitch out loud in 60 seconds.
2. On paper, draw the book's three containers and walk through add, partial fill and delete.
3. Decode `00 00 07 d0` and `00 18 80 a8` by hand. (2,000 shares; $160.58.)
4. Asha 100, Ben 300, you 100 at one price. 250 trade, then Ben cancels 50. How many are ahead of you?
   <details><summary>Answer</summary>

   After the trade: Asha is gone and Ben has 150 left, so 150 ahead. After the cancel: 100.
   </details>
5. On paper, delete an entry from an open-addressing table with ids at places 5, 6 and 7. Why can't you just empty place 6?
   <details><summary>Answer</summary>

   A search stops at an empty place, so the entry at 7 could become unfindable. Move it back, or leave a marker.
   </details>
6. Open `order_book.cpp` and explain `erase` line by line. What breaks if you remove each line?
   <details><summary>Answer</summary>

   Without the total's subtraction, depth is too high. Without the queue erase, a dead order keeps blocking those behind it. Without removing the empty level, the best price can
   be one with no shares. Without the lookup erase, a later message would follow a dangling handle: undefined behaviour.
   </details>

# One-liners

| | |
|---|---|
| ITCH | NASDAQ's feed of every order event |
| Spread | Best ask minus best bid |
| Adverse selection | You fill most easily when you're about to be wrong |
| Cache miss | A trip to main memory, around 100 ns |
| UB | The compiler may assume it never happens |
| Property test | Random inputs, checked against a rule or a simpler program |
| p99 | 99% of messages are faster than this |
| Naive fill | Assuming you trade as soon as the price touches your order |
