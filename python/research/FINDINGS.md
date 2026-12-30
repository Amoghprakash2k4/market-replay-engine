# Findings

1. [How much does a naive fill model overstate a market maker?](#part-1-how-much-does-a-naive-fill-model-overstate-a-market-maker) A lot: it turns losses into profits.
2. [Does predicting the price help?](#part-2-does-predicting-the-price-help) The price is predictable, but the gain isn't proven.

---

# Part 1: how much does a naive fill model overstate a market maker?

**In short.** On Microsoft and Intel, a backtest that fills orders as soon as the price touches them shows a profit when delays are short. With the real queue, the same strategy on the same day loses money. Per share, the naive model looks better in **all 40** comparisons.

| No delay, Avellaneda-Stoikov | Naive fills | Queue-aware fills | Overstated by |
| --- | --- | --- | --- |
| MSFT | **+$485** | **−$232** | $717 ± 138 |
| INTC | **+$606** | **−$38** | $644 ± 102 |

![Profit by stock, strategy, fill model and delay](../../docs/images/maker_profit.png)

## The experiment

Two market makers, each quoting 100 shares per side, holding at most 500 shares, from 9:36 to 15:55 on 30 December 2019:

- **Always at the best price.** The baseline: a bid at the best bid, an offer at the best offer.
- **Avellaneda-Stoikov.** Quotes around a price that leans away from what it holds, wider when the market is wild.

Each ran on five stocks, with two fill models and four delays (0, 10, 50 and 200 µs on every leg): 80 runs. Naive fills an order completely as soon as the price touches it. Queue-aware fills it only when everyone ahead has traded or left. A maker
earns 0.20 cents a share, a taker pays 0.30.

**The settings were fixed before any profit was known.** γ = 0.00004 because then one lot moves AAPL's quotes by about a cent at midday. The usual spread comes from each stock's last five minutes. Nothing was tuned afterwards.

## 1. The naive model turns losses into profits

At 0 and 10 µs, all eight MSFT and INTC pairs change sign: naive profit, queue-aware loss. The ± is one standard error of the difference, from its 1-minute changes. Both runs see the same market, so its ups and downs mostly cancel. The two gaps
above are 5 and 6 errors wide: not luck within this day.

BAC and SIRI point the same way, but their differences are small and at most 1.4 errors wide. **On their own they prove nothing.**

## 2. On AAPL the total goes the other way

The naive model shows a *larger* loss on AAPL: −$12,778 against −$2,745 for the baseline. It isn't kinder there, only busier. It trades 2.3 million shares instead of 0.46 million, and loses on each. Per share it still looks better:
−0.55 cents against −0.60.

So "naive backtests overstate profit" is true per share. In dollars it depends on whether the extra trades win or lose.

## 3. Why: the missing fills were the good ones

![Mark-outs by fill model](../../docs/images/maker_mark_outs.png)

A mark-out is how far the mid moved in our favour after a fill. In all 40 pairs, queue-aware fills start lower, and are still lower after 10 ms and after a second.

- When the price is about to turn our way, few shares trade at our level. Those ahead in the queue get them. **The naive model gives them to us.**
- When the price is about to go through our level, everyone fills, including us. Both models include those.

That's **adverse selection**. The queue removes good fills and keeps the bad ones.

## 4. Queue or delay: which matters more?

| | Fill model, at 10 µs | Delay from 0 to 200 µs, queue-aware |
| --- | --- | --- |
| MSFT, baseline | $952 | $722 |
| MSFT, model | $675 | $779 |
| INTC, baseline | $482 | $269 |
| INTC, model | $533 | $573 |

**About equal.** For a firm with 10 µs delays, the fill model is the bigger error. Delay hurts naive results too, so the gap between the models shrinks as delays grow.

## 5. Does the clever strategy help?

Compared with the baseline, the model lost less on AAPL and MSFT, at every delay, with honest fills. On INTC, BAC and SIRI it was mixed: a little better without delay, a little worse at 200 µs. It never became a business: of 40 queue-aware runs, **one** made a
profit, of $7.

That's no surprise. The model assumes that fills depend only on distance from the mid. It knows nothing about queues or about prices moving after a fill, which is where the money goes.

## 6. Does it depend on the settings?

At 10 µs, with γ four times smaller and larger, and moving quotes at 1 or 2 cents: 30 pairs. Queue-aware lost in all 30. The naive model overstated in all 24 pairs outside AAPL. This was a check, not a search for better settings.

## What this doesn't show

- **One quiet day**, between Christmas and New Year. The difference between models is measured well *for this day*. Other days may differ.
- **Nobody reacts to our orders**, and they never use up anyone's shares.
- **The truth lies between the models, close to the queue-aware one.** It never fills on hidden trades or out-of-turn executions, so it's slightly too strict.
- **A real maker is cleverer.** It would use signals, trade on several exchanges and get better fees. This measures the backtest's error, not whether market making pays.
- **Fixed delays.** Real ones are worst exactly when the market is busy.

## Reproduce

```
.venv/bin/python -m research.experiment data/12302019.NASDAQ_ITCH50 out/experiment
```

About a minute. Every run is in [results/runs.csv](results/runs.csv), the differences in [overstatement.csv](results/overstatement.csv), the other settings in [robustness.csv](results/robustness.csv).

---

# Part 2: does predicting the price help?

**In short.** The next half second can be predicted, well beyond luck. But giving the prediction to the market maker didn't earn a gain that one afternoon can prove, and it never made a loss into a profit. LightGBM was no clear improvement on logistic regression.

## Setup

- **Features** every 100 ms from events strictly before that moment: book imbalance, order flow imbalance, returns, spread, signed volume, volatility.
- **Label:** the mid's direction over the next 500 ms.
- **Learn** from 9:36 to 12:59, **test** from 13:00 to 15:55: 105,000 moments per stock that no model had seen.
- **Trade** the Avellaneda-Stoikov maker on that afternoon, queue-aware, 50 µs each way. The quotes move by the predicted cents (strength k = 1). Each prediction reaches the strategy 50 µs after its data.

Hours, k and model settings were fixed before any result was seen. The first run had a bug: LightGBM 4.7 doesn't translate −1/0/1 labels in its stopping check, so it kept one tree. It was found because the loss it reported didn't match the real one. Only the numbering of the labels was changed.

## 1. The price is predictable

| | Price moved | Log loss: baseline | Logistic | LightGBM | Right direction, when it moved |
| --- | --- | --- | --- | --- | --- |
| AAPL | 38.7% | 0.995 | 0.918 | **0.915** | 60% / 60% |
| MSFT | 14.7% | 0.588 | 0.477 | **0.471** | 74% / 74% |
| INTC | 2.5% | 0.153 | **0.121** | 0.127 | 87% / 87% |
| BAC | 1.2% | 0.079 | **0.060** | 0.065 | 94% / 95% |
| SIRI | 0.03% | **0.0036** | 0.0043 | 0.0063 | too few to say |

The last column is logistic / LightGBM. On the first four stocks both models beat the baseline by more than 8 standard errors, and in each of the five test hours from 11:00, when they learn from all earlier hours.

**Accuracy shows none of this.** On MSFT it's 85.3% for all three, because "no change" is nearly always the likeliest single answer. That's why log loss and direction are reported.

**What they use:** mostly the imbalance at the best price. On MSFT, when bids outnumber offers three to one, 90% of moves are up.

**Moves of more than one tick:** AAPL had 13,837, and the models called 60% and 62% correctly. MSFT had 786 (73% and 75%). INTC had 59 and BAC 23: too few.

## 2. LightGBM isn't clearly better

Better on AAPL (2 standard errors) and MSFT (6), worse on INTC (7) and BAC (5). **I'd use logistic regression**: about as good, faster, and each weight can be explained.

## 3. The profit isn't proven

| Profit, 13:00 to 15:55 | No signal | Logistic: gain | LightGBM: gain | True future: gain |
| --- | --- | --- | --- | --- |
| AAPL | −$693 | +40 ± 125 | +225 ± 148 | +1,902 |
| MSFT | −$247 | +43 ± 64 | +39 ± 59 | +784 |
| INTC | −$209 | +55 ± 31 | +58 ± 31 | +205 |
| BAC | −$45 | −42 ± 23 | −30 ± 21 | +15 |
| SIRI | −$11 | +2 ± 4 | +0 ± 1 | +9 |

![Profit with and without a signal](../../docs/images/signal_profit.png)

**No gain reaches two standard errors.** Four stocks lean the right way and BAC the wrong way. Every run with a real signal still loses. The mark-outs barely change, and the fill rate falls a little.

With k = 2 and 4 the picture isn't consistent: MSFT looks better, AAPL clearly worse (−$571 and −$678 at k = 4). Picking the best k from this table would be choosing by luck, so I don't.

The last column cheats on purpose, by using the real future. AAPL and MSFT then turn a profit, so the wiring works and there's something to win. The models capture only a small part of it.

## 4. Why a right prediction earns so little

1. **It's smaller than a tick.** MSFT's average prediction is 0.06 cents. Quotes move in whole cents. The prediction exceeds half a cent, enough to move a quote alone, in 0.02% of cases. Otherwise it only tips a quote that was already close to moving.
2. **It's late.** Most of the harm after a fill is done within 10 ms (Part 1, mark-outs). A sample every 100 ms is on average 50 ms old.
3. **Moving costs the queue place.** Each new quote starts at the back.
4. **Everyone sees the same book.** When the imbalance says "up", others have already acted.

## 5. What leakage would look like

Three mistakes, made on purpose. Lower log loss is better:

| LightGBM | Honest | Random split | A feature 500 ms late |
| --- | --- | --- | --- |
| MSFT log loss | 0.471 | 0.454 | **0.125** |
| MSFT right direction | 74% | 76% | **98%** |
| AAPL log loss | 0.915 | 0.895 | **0.371** |
| AAPL right direction | 60% | 62% | **94%** |

- **The late feature** is easy to spot: nobody gets 98%.
- **The random split** is the dangerous one. It looks like a slightly better model. Part of the difference may be fair, because it also learns from other parts of the afternoon.
- **The true future** in section 3 is the third. A backtest with that leak shows a profit of $1,209 on AAPL.

| Guard | Stops |
| --- | --- |
| Features use only events before the moment. A test replaces the whole future and compares | Late features |
| Training ends 60 s before the test starts | Labels that reach into the test |
| Split by time, never at random | Neighbours in both parts |
| Averages and the stopping rule use training data only | Hints about the afternoon |
| Predictions arrive with the market data delay | Acting before the data arrives |

## What Part 2 doesn't show

- **One afternoon.** A gain of $55 ± 31 could be real. Several days could tell.
- **Predicting takes no time here.** A real model adds microseconds.
- **Only one way to use it.** Cancelling a quote when the prediction turns against it might do more. Not tested.
- **The maker sends a new quote at the next book update after the old one is gone,** not at once. The same for all runs.

`make signal` repeats everything in about a minute. Results: [results/signal](results/signal).
