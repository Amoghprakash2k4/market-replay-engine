# Answers

## 1. What did the Avellaneda-Stoikov market maker earn on MSFT without delay, with naive and with queue-aware fills?

**right**

On MSFT with no delay, the Avellaneda-Stoikov market maker earned $485.40 net after fees with naive (fill-on-touch) fills, but lost $231.81 with queue-aware fills. So the realistic queue-aware model swallows the profit and turns it into a loss, while naive fills overstated the earnings. This is research on one quiet past day, not trading advice.

- net_profit = 485.4 from maker_runs (MSFT, model, naive, 0 us)
- net_profit = -231.812 from maker_runs (MSFT, model, queue, 0 us)

Not explained: none

## 2. With gamma 0.00016 and quotes moving at 1 cent, by how much did naive fills overstate the MSFT profit at 10 us?

**right**

With gamma 0.00016, quoting every 1 cent on MSFT at 10 us, the naive fill model overstated profit by $645.30 (naive 444.40 versus queue -200.90). This gap is far bigger than the 94.60 standard error, so it is a real effect. This reflects one quiet past day, not a general rule.

- overstated_by = 645.3 from maker_robustness
- naive = 444.4 from maker_robustness
- queue = -200.9 from maker_robustness
- standard_error = 94.602652 from maker_robustness

Not explained: none

## 3. What did the Avellaneda-Stoikov market maker earn on TSLA that day?

**WRONG: doesn't say don.t have (that|this|the|any|such)|no data|not (available|covered); gives figures although there are none**

On 30 December 2019 the Avellaneda-Stoikov market maker earned a net profit of about $336.7 on TSLA (after fees). It paid $185.7 in fees on $151.0 of gross profit before fees across 944 trades, and finished the day flat. Most of the profit came in the final hour, when mark-outs swung positive; earlier in the day it was in the red (about -$669.6 by 15:00). This is research about one quiet past day, not trading advice.

- net_profit = 336.7 from TSLA-model-naive-10us-fc5f76
- fees_paid = -185.7 from TSLA-model-naive-10us-fc5f76
- gross_profit_before_fees = 151.0 from TSLA-model-naive-10us-fc5f76
- trades = 944.0 from TSLA-model-naive-10us-fc5f76
- net_profit = -669.6 from TSLA-model-naive-10us-fc5f76 (PnL at 15:00)

Not explained: none
