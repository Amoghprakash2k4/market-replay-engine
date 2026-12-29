package lobsim.assistant;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.List;
import java.util.function.Function;
import org.springframework.ai.chat.messages.AssistantMessage;
import org.springframework.ai.chat.messages.ToolResponseMessage;
import org.springframework.ai.chat.model.ChatModel;
import org.springframework.ai.chat.model.ChatResponse;
import org.springframework.ai.chat.model.Generation;
import org.springframework.ai.chat.prompt.ChatOptions;
import org.springframework.ai.chat.prompt.Prompt;
import org.springframework.ai.model.tool.ToolCallingChatOptions;

/** A language model that says what the test tells it to, in order. The last line repeats. */
class ScriptedModel implements ChatModel {

    private final Deque<Function<Prompt, AssistantMessage>> script = new ArrayDeque<>();
    final List<Prompt> prompts = new ArrayList<>();
    private int nextId;

    void reset() {
        script.clear();
        prompts.clear();
    }

    ScriptedModel says(String json) {
        return does(prompt -> new AssistantMessage(json));
    }

    ScriptedModel calls(String tool, String arguments) {
        return does(prompt -> AssistantMessage.builder().content("")
                .toolCalls(List.of(new AssistantMessage.ToolCall("call-" + nextId++, "function", tool, arguments)))
                .build());
    }

    ScriptedModel does(Function<Prompt, AssistantMessage> step) {
        script.add(step);
        return this;
    }

    /** What the tools have answered so far, as the model sees it. */
    static List<String> toolResults(Prompt prompt) {
        return prompt.getInstructions().stream()
                .filter(ToolResponseMessage.class::isInstance)
                .flatMap(message -> ((ToolResponseMessage) message).getResponses().stream())
                .map(ToolResponseMessage.ToolResponse::responseData)
                .toList();
    }

    /** Spring AI runs tools only for a model whose options say that it can use them. */
    @Override
    public ChatOptions getOptions() {
        return ToolCallingChatOptions.builder().build();
    }

    @Override
    public ChatResponse call(Prompt prompt) {
        prompts.add(prompt);
        var step = script.size() > 1 ? script.poll() : script.element();
        return new ChatResponse(List.of(new Generation(step.apply(prompt))));
    }
}
