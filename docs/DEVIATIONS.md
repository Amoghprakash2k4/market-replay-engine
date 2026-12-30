# Deviations and limits

Where the project departs from its [plan](PROJECT_BRIEF.md), and what it doesn't do. Listed so nobody has to discover it.

## Departures from the plan

| # | Plan | What was done | Why |
|---|---|---|---|
| D1 | Develop on Linux | macOS, with Linux in CI | The machine available. `perf` is Linux only, so M3 used the macOS `sample` profiler and has no cache-miss or branch counts |
| D2 | Execution "at the expected price" | Up to one tick past the displayed price is accepted | NASDAQ's own data does this 95,739 times |
| D3 | Book never crossed | Crossing is allowed if it began in a halt | Orders aren't matched during a halt |
| D4 | Query for the mid price | `twice_mid()`, the bid plus the ask | The mid can fall between two integers |
| D5 | Message types listed for M1 | `H` (trading status) added in M2 | Needed to tell a halt from an error |
| D6 | M3's changes in the order a, b, c, d | Queue links came before the hash table, and the id lookup was revisited after the price levels | Slots made the lookup simpler, and the best lookup is only clear once the rest is fast |
| D7 | Revert a change that makes no difference | The queue links were kept despite no gain | Later changes depend on them |
| D8 | Remove mispredicted branches | Not attempted | No way to see mispredictions on this Mac |
| D9 | Three assumptions about cancels | Exact positions by default, the three as options | ITCH names every order |
| D10 | Fill only on executions at our price | Also when a worse price trades, or an order arrives that would match ours | Otherwise a bid alone at its price could never fill |
| D11 | A test that looking ahead "must fail" | The strategy has nothing to look at; tests show that changing the future doesn't change the past | Stronger than catching one cheat |
| D12 | Depth arrays as zero-copy views | Views of a 10-level copy | The book is a tree; NumPy needs numbers side by side |
| D13 | The date file and symbol are part of the config | They make a `Day`, loaded once for many runs | Loading takes several seconds |
| D14 | k and a session-long volatility as model inputs | Both measured over the last five minutes | One rule for every stock, nothing to tune |
| D15 | Parallel processes for the grid | Threads | C++ strategies don't need the GIL |
| D16 | `research/FINDINGS.md` | `python/research/FINDINGS.md` | It sits beside the code that produces it |
| D17 | Features exported as Parquet from C++ | C++ makes the arrays, Python writes the files | Parquet in C++ needs a very large library |
| D18 | Time of day as a model input | Exported, not used | Afternoon times never occur in the morning's training data |
| D19 | Spring Boot 3 | Spring Boot 4.2 | Spring AI 2.1 needs it |
| D20 | An optional MCP server | Not built | The HTTP API already does the job |
| D21 | One script reproduces every number | Every result and the main speeds, not M3's intermediate versions | They were never committed one by one |
| D22 | No website | A website with a playground | Visitors can try the engine without installing it or downloading 8 GB |

## Known limits

| # | Limit | Effect |
|---|---|---|
| L1 | One trading day, 30 December 2019, in a quiet holiday week | Results may not carry over to busy days |
| L2 | One exchange. The same stocks traded elsewhere at the same time | Our best price isn't always the market's best price |
| L3 | Hidden orders appear only when they trade | Real depth is larger than the book shows |
| L4 | 0.18% of executions hit an order that wasn't first in line; cause unknown | Queue position is a very good model, not a perfect one |
| L5 | All speeds were measured on a laptop on battery, and vary by 10 to 20% | Large differences are real; small ones are called noise |
| L6 | On Linux, one sanitizer check (use of a finished function's variables) is off | GCC 13 makes it about 1,000 times slower. `make asan` runs it on the Mac |
| L7 | A disk error while reading the mapped file ends the program | Acceptable for an offline tool |
| L8 | The fast book uses about 1.6 GB, and needs order ids that start near zero | Fine for ITCH on a normal machine. Another feed might need the hash table |
| L9 | Times per message have a resolution of about 42 ns | The p50 can't be told apart from faster values |
| L10 | Our orders don't change the market. Nobody reacts to them, and shares we take are still there for our next order | Fine for 100 shares, far too kind to large or rapid orders |
| L11 | Hidden trades and executions out of turn never fill us | Slightly too few fills |
| L12 | With several of our own orders at one price, the one behind can move up a little early | None of the current strategies does this |
| L13 | Latency is a fixed number | Real delays vary, and are worst when the market is busy |
| L14 | Mark-outs use NASDAQ's mid price, ignore fees, and skip fills too close to the end of the day | Good for comparing runs, not an exact account of profit |
| L15 | The Sharpe error assumes that minutes are independent | The true error may be larger |
| L16 | The Python module is tested under ASan by hand on the Mac, not in CI | A memory error on Linux only could be missed |
| L17 | The error of a difference assumes independent minutes, and covers this day only | It says nothing about other days |
| L18 | The market makers use one exchange and typical fees | The experiment measures the backtest's error, not whether market making pays |
| L19 | A prediction takes no time to compute | Slightly too kind to the signal, most of all to LightGBM |
| L20 | Predictions come every 100 ms, so they are 50 ms old on average | Most of the harm after a fill happens within 10 ms |
| L21 | After a cancel, the market maker sends its new quote at the next book update or whole second | A little slower than a real one, in all runs alike. Changing it would change the numbers of M6 |
| L22 | The number check can't judge meaning: a real number with a wrong explanation passes, and so does "earned" for "lost" | Read the answer beside its table of figures |
| L23 | The check needs a figure for every result number, so a correct number that the model forgot to list is flagged | Some false alarms |
| L24 | The assistant remembers nothing between questions | Each question must be complete |
| L25 | The Java tests use a fake Python API. The two were run together by hand, with a scripted model | A change on one side only could go unnoticed |
| L26 | Gemini's failures of any kind lead to the backup, not only a used-up quota | A wrong Gemini key goes unnoticed, except in the log and in the model's name on the page |
| L27 | The evaluation has 20 questions, ran once, and used two models because of free quotas | A rough measure, not a comparison of models |
| L28 | `make reproduce` checks the documents' tables, and only some numbers inside sentences | A wrong number in a sentence could remain |
| L29 | Reproduced on the machine that made the results only | On another processor, LightGBM's last digits may differ |
| L30 | The playground's market is made up. It resembles INTC in queues, fills and mark-outs after a second, not in profit or in reactions within milliseconds | Its profits mean nothing. The page says so and shows the real day's recorded results |
| L31 | `docs/playground/engine.js` is a compiled file in the repo, rebuilt by hand with `make site` | CI notices if its answers differ from the source's, for the 124 questions it asks |

## Shortcuts in the code

None.
