package lobsim.assistant;

import java.math.BigDecimal;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import tools.jackson.databind.JsonNode;

/** Everything the tools returned for one question. */
public class Evidence {

    /** @param contents what is known about each source, which is a run id or an experiment's name */
    public record Result(String tool, Map<String, Object> arguments, Map<String, JsonNode> contents) {}

    // The framework may call tools from another thread than ours.
    private final List<Result> results = new ArrayList<>();

    public synchronized void add(Result result) {
        results.add(result);
    }

    public synchronized List<Result> results() {
        return List.copyOf(results);
    }

    /** All numbers that the results of this source hold under this field name. */
    public List<BigDecimal> numbers(String source, String field) {
        List<BigDecimal> found = new ArrayList<>();
        for (Result result : results()) {
            result.contents().forEach((name, content) -> {
                // Some models add details: "maker_runs (MSFT, naive)". No name contains a space.
                if (source.equals(name) || source.startsWith(name + " ")) {
                    collect(content, field, found);
                }
            });
        }
        return found;
    }

    private static void collect(JsonNode node, String field, List<BigDecimal> found) {
        for (Map.Entry<String, JsonNode> entry : node.properties()) {
            if (entry.getKey().equals(field) && entry.getValue().isNumber()) {
                found.add(entry.getValue().decimalValue());
            }
            collect(entry.getValue(), field, found);
        }
        if (node.isArray()) {
            node.forEach(child -> collect(child, field, found));
        }
    }
}
