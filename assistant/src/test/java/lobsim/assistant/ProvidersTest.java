package lobsim.assistant;

import static org.assertj.core.api.Assertions.assertThat;

import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.CsvSource;
import org.springframework.ai.chat.model.ChatModel;
import org.springframework.boot.SpringApplication;

/** Changing one property changes the provider. Nothing is sent to any of them. */
class ProvidersTest {

    @ParameterizedTest
    @CsvSource({"anthropic, AnthropicChatModel", "google-genai, GoogleGenAiChatModel", "ollama, OllamaChatModel",
            "openai, OpenAiChatModel"})
    void starts(String provider, String expected) {
        try (var context = new SpringApplication(AssistantApplication.class).run("--server.port=0",
                "--ASSISTANT_PROVIDER=" + provider, "--ASSISTANT_MODEL=some-model", "--ANTHROPIC_API_KEY=x",
                "--GEMINI_API_KEY=x", "--OPENAI_API_KEY=x")) {
            ChatModel model = context.getBean(ChatModel.class);
            assertThat(model.getClass().getSimpleName()).isEqualTo(expected);
            assertThat(model.getOptions().getModel()).isEqualTo("some-model");
        }
    }
}
