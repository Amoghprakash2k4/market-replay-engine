package lobsim.assistant;

import java.time.Duration;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Function;
import java.util.function.Supplier;
import org.springframework.ai.tool.annotation.Tool;
import org.springframework.ai.tool.annotation.ToolParam;
import tools.jackson.databind.JsonNode;
import tools.jackson.databind.node.JsonNodeFactory;

/**
 * What the model may do: read results and start backtests. One object per question, because it
 * counts the calls and keeps the results as evidence.
 */
public class BacktestTools {

    // Calls that are answered with "limit reached" before the question is stopped.
    private static final int WARNINGS = 3;
    private static final int MAX_ROWS = 30;
    private static final Duration POLL = Duration.ofMillis(200);

    private final BacktestApi api;
    private final AssistantProperties limits;
    private final Evidence evidence = new Evidence();
    private int calls;
    private int backtests;

    public BacktestTools(BacktestApi api, AssistantProperties limits) {
        this.api = api;
        this.limits = limits;
    }

    public Evidence evidence() {
        return evidence;
    }

    @Tool(name = "get_experiment", description = """
            The result table of a finished experiment, with an explanation of its columns. Prefer this \
            to new backtests. Use the filters to get only the rows you need. Names:
            maker_runs: 80 runs of two market makers on AAPL, MSFT, INTC, BAC, SIRI, both fill models, \
            0/10/50/200 us (profit, fees, fill rate, maker share, mark-outs).
            maker_overstatement: how much naive fills overstate the profit, for each of those pairs.
            maker_robustness: the same with other settings.
            signal_scores: how well logistic regression and LightGBM predict the next price move.
            signal_trades: the market maker's profit with and without those predictions.
            signal_walk_forward: the scores hour by hour.
            signal_leaks: what the scores look like with data leakage.
            signal_importance: which features the models use.""")
    public JsonNode getExperiment(
            @ToolParam(description = "One of the names above") String name,
            @ToolParam(required = false, description = "Such as MSFT") String symbol,
            @ToolParam(required = false, description = "best or model. Only for maker_ tables") String strategy,
            @ToolParam(required = false, description = "naive or queue. Only for maker_runs") String fillModel,
            @ToolParam(required = false, description = "0, 10, 50 or 200. Only for maker_ tables") Integer latencyUs,
            @ToolParam(required = false, description = "baseline, logistic or lightgbm. For signal_scores, "
                    + "signal_walk_forward and signal_importance") String model,
            @ToolParam(required = false, description = "none, logistic, lightgbm or oracle. Only for signal_trades")
            String signal,
            @ToolParam(required = false, description = "1, 2 or 4. Only for signal_trades") Double strength) {
        Map<String, Object> filters = present("symbol", symbol, "strategy", strategy, "fill_model", fillModel,
                "latency_us", latencyUs, "model", model, "signal", signal, "strength", strength);
        return use("get_experiment", filters, about(name), () -> withoutTooManyRows(api.get(uri -> {
            uri.path("/experiments/{name}");
            filters.forEach((key, value) -> uri.queryParam(key, value));
            return uri.build(name);
        })));
    }

    /** Every row is sent to the model again with each later request. */
    private static JsonNode withoutTooManyRows(JsonNode table) {
        int rows = table.path("rows").size();
        if (rows > MAX_ROWS) {
            throw new BacktestApi.Refused(rows + " rows are too many. Use filters to get at most " + MAX_ROWS);
        }
        return table;
    }

    @Tool(name = "run_backtest", description = """
            Runs a market maker on one stock on 30 December 2019 and returns the run id and a summary. \
            Takes seconds. Only for settings that no experiment covers.""")
    public JsonNode runBacktest(
            @ToolParam(description = "Such as MSFT") String symbol,
            @ToolParam(description = "best = always at the best price, model = Avellaneda-Stoikov") String strategy,
            @ToolParam(description = "naive = fills on touch, queue = queue-aware") String fillModel,
            @ToolParam(description = "Delay each way in microseconds") int latencyUs,
            @ToolParam(required = false, description = "Shares per quote, 100 if left out") Integer qty,
            @ToolParam(required = false, description = "Largest holding, 500 if left out") Integer maxPosition,
            @ToolParam(required = false, description = "Cents a quote must be off before it moves, 1 if left out")
            Integer requoteTicks,
            @ToolParam(required = false, description = "Dislike of risk, 0.00004 if left out. Only for model")
            Double gamma) {
        Map<String, Object> config = present("symbol", symbol, "strategy", strategy, "fill_model", fillModel,
                "latency_us", latencyUs, "qty", qty, "max_position", maxPosition, "requote_ticks", requoteTicks,
                "gamma", gamma);
        synchronized (this) {
            if (backtests >= limits.maxBacktests()) {
                countCall();
                return problem("No more backtests for this question. Answer with what you have.");
            }
            backtests++;
        }
        return use("run_backtest", config, run -> Map.of(run.get("run_id").stringValue(), run), () -> {
            String runId = api.post("/backtests", config).get("run_id").stringValue();
            return waitFor(runId);
        });
    }

    @Tool(name = "get_summary", description = """
            Summary of one run by its id: profit, fees, fill rate, maker share, mark-outs. Only for ids \
            that run_backtest returned.""")
    public JsonNode getSummary(@ToolParam(description = "Id from run_backtest") String runId) {
        return use("get_summary", Map.of(), about(runId),
                () -> api.get(uri -> uri.path("/backtests/{id}").build(runId)));
    }

    @Tool(name = "get_fills", description = "Totals of a run's fills in a period of the day, and the first 200.")
    public JsonNode getFills(
            @ToolParam(description = "Id from run_backtest") String runId,
            @ToolParam(required = false, description = "Such as 10:30. The open if left out") String from,
            @ToolParam(required = false, description = "Not included. The close if left out") String to) {
        Map<String, Object> period = present("from", from, "to", to);
        return use("get_fills", period, about(runId), () -> api.get(uri -> {
            uri.path("/backtests/{id}/fills");
            period.forEach((key, value) -> uri.queryParam(key, value));
            return uri.build(runId);
        }));
    }

    @Tool(name = "get_pnl", description = "Profit after fees and shares held through the day, for one run.")
    public JsonNode getPnl(
            @ToolParam(description = "Id from run_backtest") String runId,
            @ToolParam(required = false, description = "Seconds between rows, 1800 if left out")
            Integer resolutionSeconds) {
        Map<String, Object> resolution = present("resolution", resolutionSeconds);
        return use("get_pnl", resolution, about(runId), () -> api.get(uri -> {
            uri.path("/backtests/{id}/pnl");
            resolution.forEach((key, value) -> uri.queryParam(key, value));
            return uri.build(runId);
        }));
    }

    @Tool(name = "compare_runs", description = """
            Summaries of 2 to 8 runs side by side, and each one minus the first. Use it for every \
            difference between runs: never subtract yourself.""")
    public JsonNode compareRuns(@ToolParam(description = "Ids from run_backtest") List<String> runIds) {
        return use("compare_runs", Map.of(), BacktestTools::byRun,
                () -> api.get(uri -> uri.path("/comparisons").queryParam("run_id", runIds.toArray()).build()));
    }

    /** Taken apart, so that one run's number isn't accepted as another's. */
    private static Map<String, JsonNode> byRun(JsonNode comparison) {
        Map<String, JsonNode> runs = new LinkedHashMap<>();
        for (String runId : comparison.get("configs").propertyNames()) {
            var run = JsonNodeFactory.instance.objectNode();
            for (String part : List.of("configs", "summaries", "minus_first")) {
                run.set(part, comparison.get(part).path(runId));
            }
            runs.put(runId, run);
        }
        return runs;
    }

    private JsonNode waitFor(String runId) {
        long deadline = System.nanoTime() + limits.runTimeout().toNanos();
        while (true) {
            JsonNode run = api.get(uri -> uri.path("/backtests/{id}").build(runId));
            String status = run.get("status").stringValue();
            if (!status.equals("queued") && !status.equals("running")) {
                return run;
            }
            if (System.nanoTime() > deadline) {
                throw new BacktestApi.Refused("The run " + runId + " takes too long. Try get_summary later.");
            }
            try {
                Thread.sleep(POLL);
            } catch (InterruptedException e) {  // The question has timed out.
                Thread.currentThread().interrupt();
                throw new BacktesterException.Unavailable(e);
            }
        }
    }

    /** @param bySource splits the result into what is known about each run or experiment */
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

    private static Function<JsonNode, Map<String, JsonNode>> about(String source) {
        return content -> Map.of(String.valueOf(source), content);
    }

    private synchronized boolean countCall() {
        calls++;
        if (calls > limits.maxToolCalls() + WARNINGS) {
            throw new BacktesterException.TooManyCalls();
        }
        return calls <= limits.maxToolCalls();
    }

    private static JsonNode problem(String message) {
        return JsonNodeFactory.instance.objectNode().put("error", message);
    }

    /** The pairs whose value was given. */
    private static Map<String, Object> present(Object... pairs) {
        Map<String, Object> map = new LinkedHashMap<>();
        for (int i = 0; i < pairs.length; i += 2) {
            if (pairs[i + 1] != null) {
                map.put((String) pairs[i], pairs[i + 1]);
            }
        }
        return map;
    }
}
