package lobsim.assistant;

import static org.assertj.core.api.Assertions.assertThat;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;

import java.io.IOException;
import org.junit.jupiter.api.AfterAll;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.springframework.ai.chat.messages.AssistantMessage;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;
import org.springframework.boot.test.context.TestConfiguration;
import org.springframework.boot.webmvc.test.autoconfigure.AutoConfigureMockMvc;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Import;
import org.springframework.http.MediaType;
import org.springframework.test.context.DynamicPropertyRegistry;
import org.springframework.test.context.DynamicPropertySource;
import org.springframework.test.web.servlet.assertj.MockMvcTester;
import org.springframework.test.web.servlet.assertj.MvcTestResult;
import tools.jackson.databind.JsonNode;
import tools.jackson.databind.json.JsonMapper;

/** The whole application, with a scripted model and a fake backtester on real HTTP. */
@SpringBootTest(properties = {
    "spring.ai.model.chat=none", "assistant.backup.api-key=", "assistant.question-timeout=4s", "assistant.run-timeout=1s",
    "assistant.backtester-timeout=1s"})
@AutoConfigureMockMvc
@Import(AssistantTest.Fakes.class)
class AssistantTest {

    @TestConfiguration
    static class Fakes {
        @Bean
        ScriptedModel model() {
            return new ScriptedModel();
        }
    }

    private static final FakeBacktester backtester;

    static {
        try {
            backtester = new FakeBacktester();
        } catch (IOException e) {
            throw new ExceptionInInitializerError(e);
        }
    }

    @DynamicPropertySource
    static void url(DynamicPropertyRegistry registry) {
        registry.add("assistant.backtester-url", backtester::url);
    }

    @AfterAll
    static void stop() {
        backtester.close();
    }

    private static final String TABLE = """
            {"name": "maker_runs", "description": "Dollars", "rows": [{"symbol": "MSFT", "net_profit": -1010.44}]}""";
    private static final String NOTHING = "{\"answer\": \"I don't have that data\", \"figures\": []}";

    @Autowired
    MockMvcTester mvc;
    @Autowired
    ScriptedModel model;

    @BeforeEach
    void reset() {
        model.reset();
        backtester.reset();
    }

    private MvcTestResult ask(String question) {
        return mvc.perform(post("/ask").contentType(MediaType.APPLICATION_JSON)
                .content(JsonMapper.shared().writeValueAsString(java.util.Map.of("question", question))));
    }

    private JsonNode answer(String question) throws Exception {
        MvcTestResult result = ask(question);
        assertThat(result).hasStatusOk();
        return JsonMapper.shared().readTree(result.getResponse().getContentAsString());
    }

    @Test
    void usesAToolAndVerifiesTheAnswer() throws Exception {
        backtester.on("GET /experiments/maker_runs?symbol=MSFT&latency_us=200", 200, TABLE);
        model.calls("get_experiment", """
                {"name": "maker_runs", "symbol": "MSFT", "latencyUs": 200}""").says("""
                {"answer": "It lost $1,010.", "figures":
                 [{"field": "net_profit", "value": -1010.44, "source": "maker_runs"}]}""");
        JsonNode reply = answer("What did MSFT make at 200 us? {odd} braces");
        assertThat(reply.get("verified").booleanValue()).isTrue();
        assertThat(reply.get("answer").stringValue()).isEqualTo("It lost $1,010.");
        assertThat(reply.get("figures").get(0).get("verified").booleanValue()).isTrue();
        assertThat(reply.get("figures").get(0).get("found").decimalValue()).isEqualByComparingTo("-1010.44");
        assertThat(reply.get("toolCalls").get(0).stringValue()).contains("get_experiment", "maker_runs", "MSFT");

        var first = model.prompts.getFirst();
        assertThat(first.getSystemMessage().getText()).contains("Every result number", "Never give trading advice");
        assertThat(first.getUserMessage().getText()).contains("{odd} braces");
        // The model saw the table itself, not a string with the table in it.
        assertThat(JsonMapper.shared().readTree(ScriptedModel.toolResults(model.prompts.getLast()).getFirst())
                .get("rows").get(0).get("net_profit").decimalValue()).isEqualByComparingTo("-1010.44");
    }

    @Test
    void flagsAnInventedNumber() throws Exception {
        model.says("""
                {"answer": "By about $430.", "figures":
                 [{"field": "overstated_by", "value": 430, "source": "maker_overstatement"}]}""");
        JsonNode reply = answer("How much did naive overstate MSFT?");
        assertThat(reply.get("verified").booleanValue()).isFalse();
        assertThat(reply.get("unverified").get(0).stringValue()).isEqualTo("$430");
    }

    @Test
    void evidenceOfOneQuestionDoesNotCountForTheNext() throws Exception {
        String claim = """
                {"answer": "It lost $1,010.", "figures":
                 [{"field": "net_profit", "value": -1010.44, "source": "maker_runs"}]}""";
        backtester.on("GET /experiments/maker_runs", 200, TABLE);
        model.calls("get_experiment", "{\"name\": \"maker_runs\"}").says(claim);
        assertThat(answer("First?").get("verified").booleanValue()).isTrue();
        model.reset();
        model.says(claim);
        assertThat(answer("Second?").get("verified").booleanValue()).isFalse();
    }

    @Test
    void waitsForABacktestAndComparesRuns() throws Exception {
        backtester.on("POST /backtests", 202, "{\"run_id\": \"run-a\", \"status\": \"queued\"}");
        backtester.on("GET /backtests/run-a", 200, "{\"run_id\": \"run-a\", \"status\": \"running\"}");
        backtester.on("GET /backtests/run-a", 200, """
                {"run_id": "run-a", "status": "done", "summary": {"net_profit": 5.25}}""");
        backtester.on("GET /comparisons?run_id=run-a&run_id=run-b", 200, """
                {"configs": {"run-a": {}, "run-b": {}},
                 "summaries": {"run-a": {"net_profit": 5.25}, "run-b": {"net_profit": 12.75}},
                 "minus_first": {"run-b": {"net_profit": 7.5}}}""");
        model.calls("run_backtest", """
                {"symbol": "MSFT", "strategy": "best", "fillModel": "naive", "latencyUs": 20}""")
                .calls("compare_runs", "{\"runIds\": [\"run-a\", \"run-b\"]}")
                .says("""
                {"answer": "run-a made $5.25, and run-b $7.50 more.", "figures": [
                 {"field": "net_profit", "value": 5.25, "source": "run-a"},
                 {"field": "net_profit", "value": 7.5, "source": "run-b"}]}""");
        assertThat(answer("Compare them").get("verified").booleanValue()).isTrue();
        JsonNode sent = JsonMapper.shared().readTree(backtester.requests.getFirst().substring("POST /backtests ".length()));
        assertThat(sent).isEqualTo(JsonMapper.shared().readTree("""
                {"symbol": "MSFT", "strategy": "best", "fill_model": "naive", "latency_us": 20}"""));
    }

    @Test
    void aComparisonDoesNotMixUpTheRuns() throws Exception {
        backtester.on("GET /comparisons?run_id=run-a&run_id=run-b", 200, """
                {"configs": {"run-a": {}, "run-b": {}},
                 "summaries": {"run-a": {"net_profit": 5.25}, "run-b": {"net_profit": 12.75}},
                 "minus_first": {"run-b": {"net_profit": 7.5}}}""");
        model.calls("compare_runs", "{\"runIds\": [\"run-a\", \"run-b\"]}").says("""
                {"answer": "run-a made $12.75.", "figures": [
                 {"field": "net_profit", "value": 12.75, "source": "run-a"}]}""");
        assertThat(answer("What did run-a make?").get("verified").booleanValue()).isFalse();
    }

    @Test
    void tellsTheModelWhyARequestWasRefused() throws Exception {
        backtester.on("GET /experiments/magic", 404, "{\"detail\": \"no such experiment. There are: maker_runs\"}");
        model.calls("get_experiment", "{\"name\": \"magic\"}").says(NOTHING);
        assertThat(answer("Magic?").get("verified").booleanValue()).isTrue();
        assertThat(ScriptedModel.toolResults(model.prompts.getLast()).getFirst()).contains("error", "There are: maker_runs");
    }

    @Test
    void asksForFiltersIfATableIsTooLarge() throws Exception {
        for (int rows : new int[] {30, 31}) {
            reset();
            backtester.on("GET /experiments/maker_runs", 200, "{\"rows\": [" + "{},".repeat(rows - 1) + "{}]}");
            model.calls("get_experiment", "{\"name\": \"maker_runs\"}").says(NOTHING);
            assertThat(answer("All?").get("toolCalls").size()).isEqualTo(rows == 30 ? 1 : 0);
            assertThat(ScriptedModel.toolResults(model.prompts.getLast()).getFirst().contains("Use filters")).isEqualTo(rows == 31);
        }
    }

    @Test
    void startsOnlyThreeBacktests() throws Exception {
        backtester.on("POST /backtests", 202, "{\"run_id\": \"run-a\", \"status\": \"queued\"}");
        backtester.on("GET /backtests/run-a", 200, "{\"run_id\": \"run-a\", \"status\": \"done\"}");
        for (int i = 0; i < 5; i++) {
            model.calls("run_backtest", """
                    {"symbol": "MSFT", "strategy": "best", "fillModel": "naive", "latencyUs": %d}""".formatted(i));
        }
        model.says(NOTHING);
        answer("Run many");
        assertThat(backtester.requests).filteredOn(r -> r.startsWith("POST")).hasSize(3);
        assertThat(ScriptedModel.toolResults(model.prompts.getLast())).last().asString().contains("No more backtests");
    }

    @Test
    void allowsEightCallsThenWarnsThenStops() {
        backtester.on("GET /experiments/maker_runs", 200, TABLE);
        model.calls("get_experiment", "{\"name\": \"maker_runs\"}");  // Forever.
        assertThat(ask("Loop")).hasStatus(502).bodyText().contains("kept calling tools");
        assertThat(backtester.requests).hasSize(8);
        assertThat(ScriptedModel.toolResults(model.prompts.getLast())).last().asString().contains("No more tool calls");
        assertThat(model.prompts).hasSize(12);
    }

    @Test
    void aModelThatHeedsTheWarningCanStillAnswer() throws Exception {
        backtester.on("GET /experiments/maker_runs", 200, TABLE);
        for (int i = 0; i < 9; i++) {
            model.calls("get_experiment", "{\"name\": \"maker_runs\"}");
        }
        model.says(NOTHING);
        assertThat(answer("Nearly").get("toolCalls").size()).isEqualTo(8);
    }

    @Test
    void asksAgainIfTheAnswerIsNotTheRightJson() throws Exception {
        model.says("Sure! It lost a lot.").says(NOTHING);
        assertThat(answer("Shape?").get("answer").stringValue()).contains("don't have");
        assertThat(model.prompts).hasSize(2);
    }

    @Test
    void saysSoIfTheBacktesterFailsOrHangs() {
        model.calls("get_experiment", "{\"name\": \"maker_runs\"}").says(NOTHING);
        backtester.on("GET /experiments/maker_runs", 500, "{}");
        assertThat(ask("Broken?")).hasStatus(503).bodyText().contains("Python API");
        assertThat(model.prompts).hasSize(1);  // It isn't left to the model to explain.

        model.reset();
        model.calls("get_experiment", "{\"name\": \"maker_runs\"}").says(NOTHING);
        backtester.delayMillis = 2000;
        assertThat(ask("Slow?")).hasStatus(503);
    }

    @Test
    void aBacktestThatNeverEndsIsReportedToTheModel() throws Exception {
        backtester.on("POST /backtests", 202, "{\"run_id\": \"run-a\", \"status\": \"queued\"}");
        backtester.on("GET /backtests/run-a", 200, "{\"run_id\": \"run-a\", \"status\": \"running\"}");
        model.calls("run_backtest", """
                {"symbol": "MSFT", "strategy": "best", "fillModel": "naive", "latencyUs": 1}""").says(NOTHING);
        answer("Forever?");
        assertThat(ScriptedModel.toolResults(model.prompts.getLast()).getFirst()).contains("takes too long");
    }

    @Test
    void givesUpOnASlowModel() {
        model.does(prompt -> {
            try {
                Thread.sleep(30_000);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
            return new AssistantMessage(NOTHING);
        });
        long start = System.nanoTime();
        assertThat(ask("Slow model?")).hasStatus(504);
        assertThat(System.nanoTime() - start).isLessThan(10_000_000_000L);
    }

    @Test
    void keepsTheProvidersErrorToItself() {
        model.does(prompt -> {
            throw new IllegalStateException("invalid key sk-secret");
        });
        assertThat(ask("Key?")).hasStatus(502).bodyText().doesNotContain("secret");
    }

    @Test
    void servesThePage() {
        assertThat(mvc.get().uri("/")).hasStatusOk().hasForwardedUrl("index.html");
    }

    @Test
    void refusesEmptyAndHugeQuestions() {
        assertThat(ask(" ")).hasStatus(400);
        assertThat(ask("x".repeat(1001))).hasStatus(400);
        assertThat(model.prompts).isEmpty();
    }
}
