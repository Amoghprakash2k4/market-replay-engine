package lobsim.assistant;

import static org.assertj.core.api.Assertions.assertThat;
import static org.assertj.core.api.Assertions.assertThatThrownBy;

import com.google.genai.Client;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Optional;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;
import org.springframework.boot.SpringApplication;
import org.springframework.context.ConfigurableApplicationContext;

/** Keys from a .env file, the real Gemini and OpenAI clients, and a fake server for all three services. */
class BackupTest {

    private static final String GEMINI = "POST /v1beta/models/gemini-x:generateContent";
    private static final String GROQ = "POST /openai/v1/chat/completions";
    private static final String QUOTA = """
            {"error": {"code": 429, "message": "You exceeded your current quota", "status": "RESOURCE_EXHAUSTED"}}""";
    private static final String ANSWER = "{\\\"answer\\\": \\\"From %s\\\", \\\"figures\\\": []}";

    private final FakeBacktester server = new FakeBacktester();
    @TempDir
    Path folder;

    BackupTest() throws Exception {
        Client.setDefaultBaseUrls(Optional.of(server.url()), Optional.empty());
    }

    @AfterEach
    void stop() {
        Client.setDefaultBaseUrls(Optional.empty(), Optional.empty());
        server.close();
    }

    private ConfigurableApplicationContext start(String groqKey) throws Exception {
        Path env = Files.writeString(folder.resolve(".env"), """
                ASSISTANT_PROVIDER=google-genai
                ASSISTANT_MODEL=gemini-x
                GEMINI_API_KEY=gemini-key
                BACKUP_MODEL=groq-x
                GROQ_API_KEY=%s
                """.formatted(groqKey));
        return new SpringApplication(AssistantApplication.class).run("--server.port=0", "--ENV_FILE=" + env,
                "--spring.ai.retry.backoff.initial-interval=10ms",
                "--assistant.backup.base-url=" + server.url() + "/openai/v1", "--assistant.backtester-url=" + server.url());
    }

    private static String groqSays(String message, String reason) {
        return """
                {"id": "1", "object": "chat.completion", "created": 1, "model": "groq-x",
                 "choices": [{"index": 0, "finish_reason": "%s", "message": {"role": "assistant", %s}}],
                 "usage": {"prompt_tokens": 1, "completion_tokens": 1, "total_tokens": 2}}""".formatted(reason, message);
    }

    @Test
    void geminiAnswersWhileItCan() throws Exception {
        server.on(GEMINI, 200, """
                {"candidates": [{"finishReason": "STOP", "content": {"role": "model", "parts": [{"text": "%s"}]}}],
                 "modelVersion": "gemini-x", "usageMetadata": {"totalTokenCount": 3}}""".formatted(ANSWER.formatted("Gemini")));
        try (var app = start("groq-key")) {
            assertThat(app.getBean(Assistant.class).ask("Hi?").answer()).isEqualTo("From Gemini");
        }
        assertThat(server.requests).noneMatch(request -> request.startsWith(GROQ));
    }

    @Test
    void groqTakesOverWithItsOwnToolCalls() throws Exception {
        server.on(GEMINI, 429, QUOTA);
        server.on(GROQ, 200, groqSays("""
                "content": null, "reasoning": "I need the table", "tool_calls": [{"id": "c1", "type": "function", "function":
                 {"name": "get_experiment", "arguments": "{\\"name\\": \\"maker_runs\\"}"}}]""", "tool_calls"));
        server.on(GROQ, 200, groqSays("\"content\": \"" + ANSWER.formatted("Groq") + "\"", "stop"));
        server.on("GET /experiments/maker_runs", 200, "{\"rows\": []}");
        try (var app = start("groq-key")) {
            var reply = app.getBean(Assistant.class).ask("Hi?");
            assertThat(reply.answer()).isEqualTo("From Groq");
            assertThat(reply.model()).isEqualTo("groq-x");
            assertThat(server.keys).containsExactly("Bearer groq-key", "gemini-key");
            assertThat(server.requests.getLast()).startsWith(GROQ).contains("tool_call_id").doesNotContain("reasoning");
            assertThat(reply.toolCalls()).hasSize(1);
            assertThat(server.requests).filteredOn(request -> request.startsWith(GEMINI)).hasSize(3);
            assertThat(app.getBean(AssistantProperties.class).toString()).doesNotContain("groq-key");
        }
    }

    @Test
    void withoutAKeyThereIsNoBackup() throws Exception {
        server.on(GEMINI, 429, QUOTA);
        try (var app = start("")) {
            assertThatThrownBy(() -> app.getBean(Assistant.class).ask("Hi?")).isInstanceOf(RuntimeException.class);
        }
        assertThat(server.requests).isNotEmpty().allMatch(request -> request.startsWith(GEMINI));
    }

    @Test
    void aBrokenBacktesterIsNotTheModelsFault() throws Exception {
        server.on(GEMINI, 200, """
                {"candidates": [{"content": {"role": "model", "parts": [{"functionCall":
                 {"name": "get_experiment", "args": {"name": "maker_runs"}}}]}}]}""");
        server.on("GET /experiments/maker_runs", 500, "{}");
        try (var app = start("groq-key")) {
            assertThatThrownBy(() -> app.getBean(Assistant.class).ask("Hi?"))
                    .isInstanceOf(BacktesterException.Unavailable.class);
        }
        assertThat(server.requests).noneMatch(request -> request.startsWith(GROQ));
    }
}
