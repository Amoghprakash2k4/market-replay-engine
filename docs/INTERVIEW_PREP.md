# Interview prep

Likely questions about this project, with answers written the way you'd say them. Say the **bold sentence** first; add the
rest if they dig.

**Status: Milestones 0 to 7.** Only claim what's built. The parser, order book, validation, the fast book, the backtester, the Python layer, the market maker experiment and the ML signal exist. The
assistant doesn't yet. Sections for them are added as they're finished.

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
> The point is realistic backtests. Many assume an order fills when the price touches it. With the full book I know who
> was ahead in the queue. I ran one market maker both ways on the same day: on Intel, the simple assumption shows a $606 profit, and the
> real queue a $38 loss. The queue takes away the good fills and leaves the bad ones.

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
| Naive / queue-aware fill rate, AAPL | 52.0% / 45.4% |
| The same for SIRI | 3.9% / 0.3% |
| Loss per share, AAPL, naive / queue-aware | 2.97 / 3.68 cents |
| AAPL bid mark-out at once, naive / queue-aware | +0.47 / −0.39 cents |
| `follow` on AAPL, 0 / 50 µs / 1 ms delay | −$3,380 / −$5,184 / −$10,051 |
| One call from C++ into Python | About 0.9 µs |
| Market maker, INTC, naive / queue-aware | +$606 / −$38, gap 644 ± 102 |
| The same for MSFT | +$485 / −$232, gap 717 ± 138 |
| Pairs where naive looks better per share | 40 of 40 |
| MSFT moves called correctly, unseen afternoon | 74% |
| Best proven gain in profit from the signal | none: all under 2 standard errors |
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

## "Did anything break on another platform?"
**Yes, my allocation counter.** It replaced `operator new` but not the nothrow version, which GCC's `stable_sort` uses. The Mac never showed it; the sanitizer on Linux did at the first push. I reproduced it in a container instead of guessing.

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

# Backtesting

## "How does your fill model work?"
**An order fills only after everyone ahead of it has traded or left.** When it arrives I record the ids of the orders already waiting. Only those can move it forward. It also fills if a worse price trades, or if an
order arrives that would have matched it.

## "How do you know it's right?"
**I tested it against an exchange that really has my order in its queue.** 100,000 random sequences run through two small matching engines, one without my order and one with it. The simulator sees only the first and must predict the second. It agrees after every step.

## "What did you find?"
**The error grows with the length of the queue.** 1.15 times too many fills on Apple with 200 shares ahead, 13 times on Sirius with 74,000. The Sirius number rests on only 7 fills, so I'd quote the direction, not the decimals.

## "Why are the honest fills worse, not just fewer?"
**Adverse selection.** When the price is about to rise, those ahead take the few shares on offer. When it's about to fall, everyone is filled. The naive model adds good fills that I'd never have got.

## "How do you prevent look-ahead?"
**The strategy has its own copy of the book, and messages reach it only after the delay.** Then I test it: change the second half of a day, and everything before must stay identical.

## "How do you model latency?"
**Three fixed delays: data to me, orders to the exchange, answers back.** Sending an order just schedules its arrival. At equal times the market goes first, so I never win a tie. Real delays vary, which mine don't.

## "What if you only had price levels, without order ids?"
**I'd assume cancels are spread in proportion through the queue.** I measured it against the exact answer: within 0.2 points on three stocks. Assuming that all cancels were ahead was up to 1.2 points too kind.

## "Tell me about a result you didn't trust."
**50 µs of latency changed nothing, to the cent.** I suspected a bug, checked that orders did arrive late, then counted: only 8 messages all day fell in those windows, and none moved the best bid. The strategy acts on a clock, so it races nobody.

## "What can your simulator never know?"
**How others would have reacted to me.** My orders aren't in the history. For 100 shares that's reasonable. For 50,000 it isn't.

---

# Python and judging a strategy

## "Why Python on top of C++?"
**Ideas change ten times an afternoon; the engine doesn't.** The engine handles every message in C++. The strategy is a Python class whose methods C++ calls, through pybind11.

## "What does it cost?"
**About 0.9 µs per call for a small strategy.** A whole Apple day takes 2.7 seconds in Python and 1.4 in C++. Reading depth arrays costs about 3 µs. I can limit calls to one per interval, but 1 ms only cut the calls by 60%, so I call on every change by default.

## "How do you know the Python side doesn't change results?"
**The same strategies exist in both languages, and must give identical orders, fills and P&L**, on made-up markets and on Apple's real day.

## "What about object lifetimes?"
**Python can keep an object after the C++ behind it is gone.** The book and gateway hold a pointer that is cleared when the run ends, so late use raises an error. NumPy views keep their owner alive. I planted the bug that skips clearing: it crashed the interpreter.

## "What's the GIL, and what did you do about it?"
**One lock for running Python code.** The engine releases it and takes it only for each callback. So C++ strategies run in parallel threads; Python ones need processes.

## "What's a mark-out?"
**How far the mid moved in my favour some time after a fill.** On Apple, naive bids start 0.47 cents ahead. Queue-aware ones start 0.39 behind, and are 1.1 behind after 10 ms. It shows that the loss is adverse selection, and when it happens.

## "What does latency cost you?"
**For a bid that follows the best price on Apple: 53% more loss at 50 µs, and three times the loss at 1 ms.** The fill rate more than doubles at 1 ms. I read that as late cancels: I'm filled on the orders I wanted to pull.

## "What's your Sharpe?"
**From one day, no positive number would mean much.** The standard error is about 16 whatever the strategy: √252. My reports print it next to the ratio.

---

# The market maker experiment

## "What did you find?"
**With naive fills, a market maker on Intel and Microsoft makes money. With the real queue, it loses.** Per share, naive looked better in all 40 comparisons.

## "Explain Avellaneda-Stoikov."
**It quotes around a price that leans away from its inventory.** The more it holds, the wilder the price and the more time left, the further it leans. The spread widens with risk, too. It assumes fills depend only on distance from the mid, and ignores the queue.

## "Does naive always overstate?"
**Per share, yes, in my data. In total, no.** On Apple the naive run lost $12,778 against $2,745, because it traded five times as many shares, each at a loss.

## "Isn't one day too little?"
**For claiming a profit, yes. For this comparison it's better than it sounds.** Both runs see the same market, so I subtract them minute by minute, and the market's noise mostly cancels. The Intel gap is six standard errors. It still holds only for that day, and on Bank of America and Sirius the gap was too small to call.

## "How did you choose the parameters?"
**Before I saw any profit, with a reason for each.** Afterwards I tried others only to check that the conclusion holds. It did, 24 of 24 outside Apple.

## "Queue position or latency: which matters more?"
**About the same size.** On Intel and Microsoft the fill model is worth $480 to $950, and going from 0 to 200 µs $270 to $780.

## "Why does your strategy lose money?"
**It's a textbook model with no signal, one exchange and ordinary fees.** I didn't tune it, because the question was how wrong the backtest is, not how to look profitable.

## "How do you keep the position limit with delays?"
**Never two orders on one side.** A new quote waits until the exchange confirms that the old one is gone.

---

# The ML signal

## "Can you predict prices?"
**Half a second ahead, a little.** On an afternoon the models never saw, they called 74% of Microsoft's moves correctly. Most of it comes from the imbalance: when far more shares wait to buy than to sell, the price usually goes up next.

## "So it makes money?"
**Not that I can prove.** The gains were under two standard errors. The prediction is worth 0.06 cents on average, and quotes move in whole cents. It's also 50 ms old on average, while most of the harm after a fill happens within 10.

## "Which model was best?"
**No clear winner.** LightGBM was slightly better on two stocks and worse on two. I'd take logistic regression, because I can explain every weight.

## "How do you know there's no leakage?"
**The feature code never has the future.** Labels are made in a different place. A test replaces everything after a moment and checks that no earlier feature changes. I split by time with a gap, and predictions reach the strategy only after the data delay. I also made leaks on purpose, to see what they look like.

## "Why not report accuracy?"
**Because it's 85% for a model that knows nothing.** The price usually doesn't move in half a second. I use log loss, and direction when it did move.

## "Tell me about a result you didn't believe."
**LightGBM first came out worse than guessing.** Logistic regression found a strong signal in the same data, so that made no sense. It had kept one tree: the library checked its progress against wrongly numbered labels. The loss it reported and the one I calculated didn't match. I fixed the labels and added a test for exactly that.

---

# The assistant

## "What does it do?"
**It answers questions about my backtests, and checks its own numbers.** The model can only use six tools. Each number must name its field and source, and Java code looks it up in what the tools returned. Whatever isn't found is flagged.

## "How do you stop hallucinations?"
**I don't stop them, I catch them.** A prompt only makes them rarer. The check can't judge a wrong explanation of a right number, and I say so.

## "How good is it?"
**17 of 20 in the first run, and three without an answer because free quotas ran out.** All 70 listed figures were real. The check caught a value 100 times too large. It missed an answer that used naive fills without saying so, because the number itself was real. I found that by reading. It's 20 questions on one day, so a rough measure.

## "How is this different from calling the API yourself?"
**Spring AI runs the loop that I once wrote by hand:** describe tools, run what the model asks for, send the results back. It saves code and hides things. For example, it retries failed calls up to ten times by default, longer than a question may take.

## "What if the provider is down?"
**A second model starts the question from the beginning.** Not from the middle, so an answer never rests on two models.

## "Tell me about a bug that your tests missed."
**The app sent the name of a setting instead of the API key.** Google said the key was invalid. It worked when sent directly, so I compared what the app really sent. My fake server had never checked the key. It does now.

---

# Behavioural

## "Did you use AI tools?"
**Yes. I worked from a written plan with an AI coding assistant, and I make sure I can explain every line.** Then prove it: offer to open any file. Never hide it if asked.

## "What would you do differently?"
**Look at the real data before writing the checks.** I'd have found out about halts and displayed prices before they looked like bugs.

## "What's missing?"
**More days.** It's one quiet day from one exchange. I'd want several, busy ones too: to test the signal's gain, and to choose its strength on other days than I test on.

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
