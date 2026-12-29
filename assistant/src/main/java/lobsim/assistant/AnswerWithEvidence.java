package lobsim.assistant;

import com.fasterxml.jackson.annotation.JsonPropertyDescription;
import java.math.BigDecimal;
import java.util.List;

/** What the model must return. Nothing in it is true until {@link NumberCheck} has looked. */
public record AnswerWithEvidence(
        @JsonPropertyDescription("The answer in plain English, a few sentences")
        String answer,
        @JsonPropertyDescription("Every result number that the answer uses. Empty if there is none")
        List<Figure> figures) {

    public AnswerWithEvidence {
        answer = answer == null ? "" : answer;
        figures = figures == null ? List.of() : List.copyOf(figures);
    }

    public record Figure(
            @JsonPropertyDescription("The field of the tool result, copied exactly, such as net_profit")
            String field,
            @JsonPropertyDescription("The number with its sign, as in the tool result. It may be rounded")
            BigDecimal value,
            @JsonPropertyDescription("The run id, or the name of the experiment, that it comes from")
            String source) {}
}
