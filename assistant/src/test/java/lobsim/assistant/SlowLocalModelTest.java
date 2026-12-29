package lobsim.assistant;

import static org.assertj.core.api.Assertions.assertThat;

import org.junit.jupiter.api.Test;
import org.springframework.boot.SpringApplication;
import tools.jackson.databind.json.JsonMapper;

/** The real Ollama client against a fake Ollama that is slower than the backtester may be. */
class SlowLocalModelTest {

    @Test
    void isGivenTheTimeItNeeds() throws Exception {
        try (var ollama = new FakeBacktester()) {
            ollama.delayMillis = 1500;
            ollama.on("POST /api/chat", 200, """
                    {"model": "some-model", "created_at": "2026-01-01T00:00:00Z", "done": true, "done_reason": "stop",
                     "prompt_eval_count": 10, "eval_count": 5, "message": {"role": "assistant",
                     "content": "{\\"answer\\": \\"I don't have that data\\", \\"figures\\": []}"}}""");
            try (var context = new SpringApplication(AssistantApplication.class).run("--server.port=0",
                    "--ASSISTANT_PROVIDER=ollama", "--ASSISTANT_MODEL=some-model",
                    "--spring.ai.ollama.base-url=" + ollama.url(), "--assistant.backtester-timeout=500ms")) {
                var reply = context.getBean(Assistant.class).ask("What about Tesla?");
                assertThat(reply.answer()).isEqualTo("I don't have that data");
                assertThat(reply.tokens()).isEqualTo(15);
            }
            var request = JsonMapper.shared().readTree(ollama.requests.getFirst().substring("POST /api/chat ".length()));
            assertThat(request.get("options").get("num_ctx").intValue()).isEqualTo(16384);
            assertThat(request.get("tools").size()).isEqualTo(6);
        }
    }
}
