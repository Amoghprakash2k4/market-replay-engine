package lobsim.assistant;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.ai.chat.client.ChatClient;
import org.springframework.ai.chat.client.ResponseEntity;
import org.springframework.ai.chat.model.ChatModel;
import org.springframework.ai.chat.model.ChatResponse;
import org.springframework.ai.model.tool.ToolCallingManager;
import org.springframework.ai.openai.OpenAiChatModel;
import org.springframework.ai.openai.OpenAiChatOptions;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.core.io.Resource;
import org.springframework.stereotype.Service;

/** Question in, checked answer out. */
@Service
public class Assistant implements AutoCloseable {

    /**
     * @param verified every number was found in a tool result, or is a setting
     * @param tokens   used by all calls to the model, as the provider counts them
     */
    public record Reply(String answer, boolean verified, List<NumberCheck.CheckedFigure> figures,
                        List<String> unverified, List<String> toolCalls, String model, Integer tokens) {}

    private static final Logger log = LoggerFactory.getLogger(Assistant.class);

    /** The main model, and the backup if there is one. */
    private final List<ChatClient> clients = new ArrayList<>();
    private final BacktestApi api;
    private final AssistantProperties properties;
    private final ExecutorService threads = Executors.newVirtualThreadPerTaskExecutor();

    public Assistant(ChatClient.Builder builder, BacktestApi api, AssistantProperties properties,
                     ToolCallingManager toolCalling, @Value("classpath:system-prompt.md") Resource systemPrompt) throws java.io.IOException {
        String instructions = systemPrompt.getContentAsString(StandardCharsets.UTF_8);
        clients.add(builder.defaultSystem(instructions).build());
        if (properties.backup().isSet()) {
            clients.add(ChatClient.builder(backupModel(properties.backup(), toolCalling))
                    .defaultSystem(instructions).build());
        }
        this.api = api;
        this.properties = properties;
    }

    // Not a bean: Spring AI would no longer know which model is the main one.
    private static ChatModel backupModel(AssistantProperties.Backup backup, ToolCallingManager toolCalling) {
        return OpenAiChatModel.builder()
                .options(OpenAiChatOptions.builder()
                        .baseUrl(backup.baseUrl()).apiKey(backup.apiKey()).model(backup.model())
                        .replayReasoningContent(false)  // Groq refuses requests that contain it.
                        .maxRetries(6)  // Free limits are per minute, so waiting helps. The question timeout still holds.
                        .build())
                .toolCallingManager(toolCalling)
                .build();
    }

    /** Gives up after the question timeout, whatever is slow: the model, the tools, or many of both. */
    public Reply ask(String question) throws TimeoutException, InterruptedException {
        Future<Reply> reply = threads.submit(() -> answer(question));
        try {
            return reply.get(properties.questionTimeout().toMillis(), TimeUnit.MILLISECONDS);
        } catch (ExecutionException error) {
            if (error.getCause() instanceof RuntimeException cause) {
                throw cause;
            }
            throw new IllegalStateException(error.getCause());
        } finally {
            reply.cancel(true);
        }
    }

    private Reply answer(String question) {
        for (ChatClient client : clients.subList(0, clients.size() - 1)) {
            try {
                return answer(question, client);
            } catch (BacktesterException error) {  // Another model wouldn't help.
                throw error;
            } catch (RuntimeException error) {
                if (Thread.currentThread().isInterrupted()) {  // Out of time.
                    throw error;
                }
                log.warn("The main model failed, so the backup starts this question again", error);
            }
        }
        return answer(question, clients.getLast());
    }

    /** With new tools, so that an answer never rests on what another model looked up. */
    private Reply answer(String question, ChatClient client) {
        BacktestTools tools = new BacktestTools(api, properties);
        ResponseEntity<ChatResponse, AnswerWithEvidence> response = client.prompt()
                .user(question)
                .tools(tools)
                .call()
                .responseEntity(AnswerWithEvidence.class, spec -> spec.validateSchema());
        AnswerWithEvidence answer = response.entity();
        NumberCheck.Report report = NumberCheck.check(question, answer, tools.evidence());
        List<String> calls = tools.evidence().results().stream()
                .map(result -> result.tool() + result.contents().keySet() + (result.arguments().isEmpty() ? "" : " "
                        + result.arguments()))
                .toList();
        var metadata = response.response().getMetadata();
        return new Reply(answer.answer(), report.clean(), report.figures(), report.unverified(), calls,
                metadata.getModel(), metadata.getUsage().getTotalTokens());
    }

    @Override
    public void close() {
        threads.shutdownNow();
    }
}
