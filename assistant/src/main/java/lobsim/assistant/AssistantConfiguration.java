package lobsim.assistant;

import com.google.genai.Client;
import com.google.genai.types.HttpOptions;
import com.google.genai.types.HttpRetryOptions;
import java.util.List;
import org.springframework.ai.tool.execution.DefaultToolExecutionExceptionProcessor;
import org.springframework.ai.tool.execution.ToolExecutionExceptionProcessor;
import org.springframework.ai.model.google.genai.autoconfigure.chat.GoogleGenAiConnectionProperties;
import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

@Configuration(proxyBeanMethods = false)
class AssistantConfiguration {

    /**
     * Google's client retries by itself for about 19 seconds when the quota is used up. Spring AI
     * can't change that, so this makes the client. The backup should take over sooner.
     */
    @Bean
    @ConditionalOnProperty(name = "spring.ai.model.chat", havingValue = "google-genai")
    Client googleGenAiClient(GoogleGenAiConnectionProperties properties) {
        String apiKey = properties.getApiKey();
        if (apiKey == null || apiKey.isBlank()) {
            throw new IllegalStateException("GEMINI_API_KEY is empty. Paste the key into the file .env");
        }
        return Client.builder().apiKey(apiKey)
                .httpOptions(HttpOptions.builder().apiVersion("v1beta")
                        .retryOptions(HttpRetryOptions.builder().attempts(3)).build())
                .build();
    }

    /** By default every exception in a tool is told to the model. Ours end the question instead. */
    @Bean
    ToolExecutionExceptionProcessor toolExecutionExceptionProcessor() {
        return new DefaultToolExecutionExceptionProcessor(false, List.of(BacktesterException.class));
    }
}
