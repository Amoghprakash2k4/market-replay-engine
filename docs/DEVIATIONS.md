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

## Known limits

| # | Limit | Effect |
|---|---|---|
| L1 | One trading day, 30 December 2019, in a quiet holiday week | Results may not carry over to busy days |
| L2 | One exchange. The same stocks traded elsewhere at the same time | Our best price isn't always the market's best price |
| L3 | Hidden orders appear only when they trade | Real depth is larger than the book shows |
| L4 | 0.18% of executions hit an order that wasn't first in line; cause unknown | Queue position is a very good model, not a perfect one |
| L5 | All speeds were measured on a laptop on battery, and vary by 10 to 20% | Large differences are real; small ones are called noise |
| L6 | M1 to M3 haven't run on Linux yet | CI will show it at the next push |
| L7 | A disk error while reading the mapped file ends the program | Acceptable for an offline tool |
| L8 | The fast book uses about 1.6 GB, and needs order ids that start near zero | Fine for ITCH on a normal machine. Another feed might need the hash table |
| L9 | Times per message have a resolution of about 42 ns | The p50 can't be told apart from faster values |

## Shortcuts in the code

None.
