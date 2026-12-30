# Milestones

What each milestone had to prove, what happened, and what's next. Every number is in [RESULTS.md](RESULTS.md) with its commit.

| | Milestone | Status | Commit |
|---|---|---|---|
| M0 | Repo and build setup | ✅ 2026-12-24 | `d1ac781` |
| M1 | ITCH 5.0 parser | ✅ 2026-12-25 | `60b954d` |
| M2 | Order book and validation | ✅ 2026-12-26 | `861cd35` |
| M3 | Performance engineering | ✅ 2026-12-27 | `07bf6a2` |
| M4 | Backtester with queue-aware fills | ✅ 2026-12-27 | `b21f8ae` |
| M5 | Python bindings and metrics | ✅ 2026-12-28 | `d285154` |
| M6 | Market maker: naive vs realistic fills | ✅ 2026-12-28 | `acfd25e` |
| M7 | ML signal from order book features | ✅ 2026-12-29 | `96d5055` |
| M8 | Spring AI research assistant | ✅ 2026-12-29 | `2f6e580` |
| M9 | README, reproducibility, interview prep | ✅ 2026-12-30, except the mock interview | `7693ae4` |

The rule: a milestone starts only when every "done when" check of the previous one passes. The full tasks for each are in
[PROJECT_BRIEF](docs/PROJECT_BRIEF.md).

---

## M0: Repo and build setup ✅

**Done when:** `make test` passes, CI is green, the sample file is downloaded.

**Result:** 14 tests pass optimised and under ASan + UBSan. CI green on Ubuntu. Data file 8,251,407,909 bytes.

## M1: ITCH parser ✅

**Done when:** the full file gives sensible counts, tests pass under ASan, the parse rate is recorded.

**Result:** 268,744,780 messages, complete to the last byte, none out of time order, 8,906 symbols. 39 tests.
88.6 M messages/s parsing only; 16.1 M/s from disk.

**Planted bugs:** 4 of 4 caught (two over-reads by ASan; a wrong field offset; buy and sell swapped).

## M2: Order book and validation ✅

**Done when:** a full-day replay has 0 invariant violations and 0 failed execution checks, and 100,000 random sequences pass.

**Result:** 5,822,741 executions, 0 failed. 0 refused updates, 0 books crossed in trading, 0 corrupt in 32,297 full checks,
0 orders left. 100,000 sequences of 40 steps match the reference book. 70 tests. 1.3 M messages/s.

**Planted bugs:** 6 of 6 caught.

**Checks changed after the first run:** the first replay reported 95,739 bad prices and 8,649 crossed books. Both came from wrong
assumptions in the checks, shown from the data before anything was changed. Story: [EXPLANATION, M2 section 8](docs/EXPLANATION.md).

**Still open:** 10,565 executions (0.18%) hit an order that wasn't first in its queue. Cause unknown.
**Not yet verified:** M1 and M2 on Linux.

---

## M3: Performance engineering ✅

**Done when:** the full-day replay is several times faster than M2, the property test passes on the fast book, nothing is allocated
after warm-up, and RESULTS.md has a row for every change.

**Result:** 9.8 M messages/s against 1.54 M, both without checks: about 6 times faster. p99 834 ns against 2,416. 0 allocations over the
full day after warm-up, against 315 million. With all checks on: 52.6 s against 209 s, with identical output. 95 tests.

**Helped most:** a flat array for order ids. **Surprised most:** storing ids in order in a hash table, which gave a p99.9 of 47 µs.
**Didn't help:** moving the queue links into the orders, two struct layouts, two hash variants.

**Planted bugs:** 7 tried. 5 caught at once. One showed a missing test (orders of another stock), now added. One couldn't change
anything, which exposed a needless condition; it was removed and a sharper bug planted in its place, which was caught.

**Not done:** cache-miss and branch counts, which need Linux. No branch tuning, for lack of evidence.

## M4: Backtester with queue-aware fills ✅

**Done when:** all scenario tests pass, and one trivial strategy gives clearly different fill rates under NAIVE and QUEUE_AWARE,
with the reason visible in the fill logs.

**Result:** 139 tests. Joining the best bid, the naive model fills 1.15 times too many bids for AAPL and 13 times too many for SIRI. The gap grows
with the length of the queue. `orders.csv` shows why for each order: how many shares were ahead on arrival and at the end.

**Decided first:** exact queue positions from order ids, with the plan's three assumptions kept for comparison. Executions out of turn, hidden trades and
auctions never fill us. Reasons: [DESIGN](docs/DESIGN.md).

**Strongest check:** 100,000 random sequences against a matching engine that really has our order in its queue. Fills agree after every step.

**Planted bugs:** 16 of 16 caught. One needed a new test first: rounding small cancels to zero.

**Found on the way:** the first Linux run of M1 to M3 failed, in the allocation counter used by a test and a tool, not in the engine. Fixed in `355c200`.

## M5: Python bindings and metrics ✅

**Done when:** `pip install -e .` works, a 20-line Python strategy runs on a full symbol-day, and the report shows P&L, inventory and mark-outs.

**Result:** all three work. The strategy is about 30 lines, and gives -$3,892.16 on AAPL, the same to the cent as in C++. A call into Python costs about 0.9 µs. 147 C++ and 45 Python tests, on the Mac and
on Ubuntu, and the Python tests also under ASan on the Mac.

**Findings:** queue-aware bids are behind from the instant they fill (AAPL -0.39 cents, naive +0.47). For a strategy that follows the price, 50 µs of delay costs 53% more on AAPL.

**Decided:** strategies are called on every change by default, since 1 ms sampling removes only 60% of the calls. Queue positions reach the strategy as late as the market data.

**Planted bugs:** 27. One got through (state left over from an earlier run) and one didn't compile. Both now have tests, and all are caught.

## M6: Market maker, naive vs realistic ✅

**Done when:** `FINDINGS.md` states the P&L gap with numbers, a clear explanation and charts. No tuning to look profitable.

**Result:** on MSFT and INTC, short delays give a profit with naive fills and a loss with the real queue: +$485 against -$232, and +$606 against -$38. Per share, naive looks better in 40 of 40 pairs. [FINDINGS](python/research/FINDINGS.md).

**Didn't fit at first:** on AAPL, naive loses more in total. It trades 5 times as many shares, each at a slightly smaller loss.

**Decided first:** all settings were fixed, with reasons, before any profit was calculated. Other settings were tried only to see whether the conclusion holds. It does.

**Planted bugs:** 22. Four got through and needed new tests. All are caught now. 157 C++ and 65 Python tests.

## M7: ML signal ✅

**Done when:** out-of-sample results for 3 models, P&L with and without the signal, and an explanation of what leakage would look like.

**Result:** on an unseen afternoon, logistic regression and LightGBM both beat the baseline clearly on four of five stocks (MSFT: 74% of moves called correctly). Neither is clearly the better one. As a signal for the market maker, no gain reaches two standard errors. [FINDINGS, Part 2](python/research/FINDINGS.md).

**Decided first:** hours, features, model settings and the signal's strength were fixed before any result was seen.

**Found on the way:** the first run showed LightGBM losing to the baseline. Its stopping check was using wrong labels, because of a fault in version 4.7. Fixed, with a test.

**Leaks made on purpose:** a feature that is 500 ms late calls 98% of MSFT's moves; the true future turns AAPL's loss into a profit.

**Planted bugs:** 26. One got through and needed a new test. 169 C++ and 82 Python tests.

## M8: Spring AI assistant ✅

**Done when:** "why did the market maker lose money at 200 µs?" returns an answer citing real runs, and the 20-question evaluation is recorded.

**Result:** the question gets an answer with real figures. 17 of 20 questions right in the first run, 3 without an answer because free quotas ran out. All 70 listed figures were real.

**What the check can't do:** one answer reported a profit from naive fills without saying so. The number was real, so it passed.

**Found on the way:** the app sent a setting's name instead of the API key, and all tests were green, because the fake server never looked at the key. `gpt-oss-120b` can't be the backup: it calls its final answer like a tool.

**Planted bugs:** 42. The one that got through showed that a precaution did nothing. 51 Java and 107 Python tests.

**Not built:** the optional MCP server.

## M9: Polish ✅

**Done when:** a recruiter gets the point in 60 seconds, and one script reproduces every number.

**Result:** the README starts with the finding, one table and one picture. `make reproduce` makes every result again from the raw file: all 8 result files identical, 96 of 96 lines found in the documents. Also in a fresh copy with a new Python environment.

**Found on the way:** the first run found four wrong or outdated numbers in the documents, all in the last digit or so. 9 extra book checks turned out to be 9 stocks that are announced and never used.

**Not reproduced:** the speeds of M3's intermediate versions, which were never committed one by one, and the assistant's answers.

**Clean:** no unused functions found, and clang-tidy has no warnings.

**Planted bugs:** 19: 15 in the script, 3 in the new counter, 1 wrong number in the README. One got through and needed a new test case: the counter also counted trades at exactly the displayed price. 169 C++, 115 Python and 51 Java tests.

**Still open:** the mock interview, with the owner. 15 questions are in [INTERVIEW_PREP](docs/INTERVIEW_PREP.md).

## Extra: a website with a playground ✅

**Done when:** a visitor can try the engine without installing anything, and the page is honest about what is made up.

**Result:** four pages: stand in the queue, two kinds of backtest, break the feed, the real day. The first three run the C++ engine as WebAssembly. 124 of 124 answers equal the normal build's.

**Found on the way:** the first made-up market matched INTC's fill rates and mark-outs, and was still wrong. 8% of the shares ahead were left after 5 seconds; at INTC it's 77%. It only showed when I used the page.

**Planted bugs:** 12. At first, my own tests missed six that only the comparison with the older build caught. New tests catch all 12. 183 C++ tests.

**Commit:** `797bf56`. The site: https://amoghprakash2k4.github.io/market-replay-engine/
