package lobsim.assistant;

import com.fasterxml.jackson.annotation.JsonProperty;
import java.math.BigDecimal;
import java.math.RoundingMode;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import lobsim.assistant.AnswerWithEvidence.Figure;
import tools.jackson.databind.JsonNode;

/**
 * Compares every number in an answer with what the tools returned. The system prompt asks the
 * model to use only those; this finds out whether it did.
 *
 * <p>It can't tell whether a number was put to the right use: a real number with a wrong
 * explanation passes.
 */
public final class NumberCheck {

    /** @param found the exact number in the tool result, or null if there is none */
    public record CheckedFigure(Figure figure, BigDecimal found) {
        @JsonProperty  // The page and the evaluation read it.
        public boolean verified() {
            return found != null;
        }
    }

    /** @param unverified numbers in the text that neither a verified figure nor a setting explains */
    public record Report(List<CheckedFigure> figures, List<String> unverified) {
        public boolean clean() {
            return unverified.isEmpty() && figures.stream().allMatch(CheckedFigure::verified);
        }
    }

    // Not the digits inside a word, such as "Q1".
    private static final Pattern NUMBER = Pattern.compile("(?<![\\w.])[-+\u2212]?\\$?(\\d+(?:,\\d{3})*(?:\\.\\d+)?)\\s?(%|percent)?");
    private static final String MONTH =
            "(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[a-z]*";
    private static final Pattern DATE_OR_TIME = Pattern.compile(
            "\\b\\d{1,2}:\\d{2}(?::\\d{2}(?:\\.\\d+)?)?\\b|\\b\\d{4}-\\d{2}-\\d{2}\\b|\\b\\d{1,2} " + MONTH
                    + "(?: \\d{4})?\\b|\\b" + MONTH + " \\d{1,2}(?:, \\d{4})?\\b");
    // The year of the data, and the rule from the system prompt.
    private static final Pattern FIXED_PHRASE = Pattern.compile("\\b2019\\b|\\b2[ -]standard[ -]errors?\\b");
    private static final Pattern LIST_MARKER = Pattern.compile("(?m)^\\s*\\d+[.)]\\s");
    // Columns that say what was run, not what came out.
    private static final Set<String> SETTINGS = Set.of("latency_us", "qty", "max_position", "requote_ticks", "gamma",
            "strength", "hour", "resolution_seconds");
    private static final BigDecimal HUNDRED = BigDecimal.valueOf(100);
    private static final BigDecimal LARGEST_ERROR = new BigDecimal("0.1");

    private NumberCheck() {}

    public static Report check(String question, AnswerWithEvidence answer, Evidence evidence) {
        List<CheckedFigure> figures = new ArrayList<>();
        for (Figure figure : answer.figures()) {
            figures.add(new CheckedFigure(figure, find(figure, evidence).orElse(null)));
        }
        Set<BigDecimal> settings = settings(question, evidence);
        // "After 0.01 s" belongs to mark_out_0.01s.
        figures.stream().filter(CheckedFigure::verified)
                .forEach(f -> addNumbers(f.figure().field().replace('_', ' '), settings));
        String text = withoutNames(answer.answer(), evidence);
        Set<String> unverified = new LinkedHashSet<>();
        for (Matcher number = NUMBER.matcher(text); number.find(); ) {
            BigDecimal value = parse(number.group(1));
            boolean percent = number.group(2) != null;
            boolean known = settings.contains(value.stripTrailingZeros())
                    || figures.stream().anyMatch(f -> f.verified() && shows(value, percent, f.found().abs()));
            if (!known) {
                unverified.add(number.group().strip());
            }
        }
        return new Report(figures, List.copyOf(unverified));
    }

    private static Optional<BigDecimal> find(Figure figure, Evidence evidence) {
        if (figure.value() == null || figure.field() == null || figure.source() == null) {
            return Optional.empty();
        }
        return evidence.numbers(figure.source(), figure.field()).stream()
                .filter(number -> isRounded(figure.value(), number))
                .findFirst();
    }

    /** The text writes "lost $1,010" for -1010.44, and "74%" for 0.7416. So: without the sign. */
    static boolean shows(BigDecimal written, boolean percent, BigDecimal actual) {
        return isRounded(written, actual) || (percent && isRounded(written, actual.multiply(HUNDRED)));
    }

    /**
     * Is `written` what you get by rounding `actual` to as many decimals? Rounding may change it
     * by at most a tenth, or 0 would do for every small number.
     */
    static boolean isRounded(BigDecimal written, BigDecimal actual) {
        int decimals = Math.max(0, written.stripTrailingZeros().scale());
        if (actual.setScale(decimals, RoundingMode.HALF_UP).compareTo(written) != 0
                && actual.setScale(decimals, RoundingMode.HALF_EVEN).compareTo(written) != 0) {
            return false;
        }
        BigDecimal error = written.subtract(actual).abs();
        return error.compareTo(actual.abs().multiply(LARGEST_ERROR)) <= 0;
    }

    /** Numbers that aren't results: from the question, the tool arguments, settings and descriptions. */
    private static Set<BigDecimal> settings(String question, Evidence evidence) {
        Set<BigDecimal> settings = new LinkedHashSet<>();
        addNumbers(question, settings);
        for (Evidence.Result result : evidence.results()) {
            result.arguments().values().forEach(argument -> addNumbers(String.valueOf(argument), settings));
            result.contents().values().forEach(content -> addSettings(content, settings));
        }
        return settings;
    }

    private static void addSettings(JsonNode node, Set<BigDecimal> settings) {
        for (Map.Entry<String, JsonNode> entry : node.properties()) {
            JsonNode value = entry.getValue();
            if (value.isNumber() && SETTINGS.contains(entry.getKey())) {
                settings.add(value.decimalValue().stripTrailingZeros());
            } else if (value.isString() && entry.getKey().equals("description")) {
                addNumbers(value.stringValue(), settings);
            }
            addSettings(value, settings);
        }
        if (node.isArray()) {
            node.forEach(child -> addSettings(child, settings));
        }
    }

    private static void addNumbers(String text, Set<BigDecimal> settings) {
        for (Matcher number = NUMBER.matcher(DATE_OR_TIME.matcher(text).replaceAll(" ")); number.find(); ) {
            settings.add(parse(number.group(1)).stripTrailingZeros());
        }
    }

    private static String withoutNames(String text, Evidence evidence) {
        for (Evidence.Result result : evidence.results()) {
            for (String source : result.contents().keySet()) {
                text = text.replace(source, " ");
            }
        }
        for (Pattern harmless : List.of(DATE_OR_TIME, FIXED_PHRASE, LIST_MARKER)) {
            text = harmless.matcher(text).replaceAll(" ");
        }
        return text;
    }

    private static BigDecimal parse(String digits) {
        return new BigDecimal(digits.replace(",", ""));
    }
}
