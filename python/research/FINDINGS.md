# Findings: how much does a naive fill model overstate a market maker?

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
