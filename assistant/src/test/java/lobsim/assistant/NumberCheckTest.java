package lobsim.assistant;

import static org.assertj.core.api.Assertions.assertThat;

import java.math.BigDecimal;
import java.util.List;
import java.util.Map;
import lobsim.assistant.AnswerWithEvidence.Figure;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.CsvSource;
import tools.jackson.databind.JsonNode;
import tools.jackson.databind.json.JsonMapper;

class NumberCheckTest {

    private static final String RUN = "MSFT-model-queue-200us-3fa1c2";
    private final Evidence evidence = new Evidence();

    NumberCheckTest() {
        add("get_experiment", "maker_runs", Map.of("symbol", "MSFT", "latency_us", 200), """
                {"description": "Positions are at most 500 shares. Tested 13:00 to 15:55.",
                 "rows": [{"symbol": "MSFT", "latency_us": 200, "net_profit": -1010.44, "maker_share": 0.7416,
                           "fees": null, "shares": 515254}]}""");
        add("get_summary", RUN, Map.of(), """
                {"run_id": "%s", "config": {"qty": 100}, "summary": {"net_profit": -88.5, "trades": 12}}""".formatted(RUN));
    }

    private void add(String tool, String source, Map<String, Object> arguments, String json) {
        JsonNode content = JsonMapper.shared().readTree(json);
        evidence.add(new Evidence.Result(tool, arguments, Map.of(source, content)));
    }

    private static Figure figure(String field, String value, String source) {
        return new Figure(field, new BigDecimal(value), source);
    }

    private NumberCheck.Report check(String text, Figure... figures) {
        return NumberCheck.check("Why did it lose at 200 us?", new AnswerWithEvidence(text, List.of(figures)), evidence);
    }

    @Test
    void acceptsNumbersFromTheTools() {
        var report = check("MSFT lost $1,010 at 200 µs, and 74.2% of 515,254 shares were waiting orders.",
                figure("net_profit", "-1010.44", "maker_runs"), figure("maker_share", "0.7416", "maker_runs"),
                figure("shares", "515254", "maker_runs"));
        assertThat(report.unverified()).isEmpty();
        assertThat(report.clean()).isTrue();
        assertThat(report.figures().getFirst().found()).isEqualByComparingTo("-1010.44");
    }

    @Test
    void flagsAnInventedNumberInTheText() {
        var report = check("It lost $1,010, of which $430 were fees.", figure("net_profit", "-1010", "maker_runs"));
        assertThat(report.unverified()).containsExactly("$430");
        assertThat(report.clean()).isFalse();
    }

    @Test
    void flagsAnInventedFigureEvenIfTheTextIsSilent() {
        var report = check("It lost money.", figure("net_profit", "-999", "maker_runs"));
        assertThat(report.figures().getFirst().verified()).isFalse();
        assertThat(report.clean()).isFalse();
    }

    @Test
    void anInventedFigureDoesNotVouchForTheText() {
        assertThat(check("It lost $999.", figure("net_profit", "-999", "maker_runs")).unverified())
                .containsExactly("$999");
    }

    @Test
    void theNumberMustBeInThatFieldOfThatSource() {
        for (Figure wrong : List.of(
                figure("shares", "-1010.44", "maker_runs"),  // Another field.
                figure("net_profit", "-1010.44", RUN),  // Another run.
                figure("net_profit", "-1010.44", "signal_trades"),  // Never asked for.
                figure("net_profit", "-1010.44", "maker_runs_2"),  // Only starts the same.
                figure("net_profit", "-1010.44", "not maker_runs"),
                figure("net_profit", "1010.44", "maker_runs"))) {  // A profit instead of a loss.
            assertThat(check("Text.", wrong).clean()).as(wrong.toString()).isFalse();
        }
    }

    @Test
    void aSourceMayHaveDetailsAfterItsName() {
        assertThat(check("Text.", figure("net_profit", "-1010.44", "maker_runs (MSFT, 200 us)")).clean()).isTrue();
        assertThat(check("Text.", figure("net_profit", "-1011.44", "maker_runs (MSFT, 200 us)")).clean()).isFalse();
    }

    @Test
    void incompleteFiguresAreNotVerified() {
        var report = check("Text.", new Figure(null, null, null), new Figure("net_profit", null, "maker_runs"),
                figure("fees", "0", "maker_runs"));  // null in the table is not zero.
        assertThat(report.figures()).noneMatch(NumberCheck.CheckedFigure::verified);
    }

    @Test
    void settingsDatesTimesAndNamesNeedNoEvidence() {
        var report = check("""
                1. On 30 December 2019 (2019-12-30, December 30, 2019) from 13:00 to 15:55:30,
                2. run %s quoted 100 shares, held at most 500, with 200 µs of delay.""".formatted(RUN));
        assertThat(report.unverified()).isEmpty();
    }

    /** All four were false alarms in the first evaluation. */
    @Test
    void horizonsTheYearAndTheRuleNeedNoFigure() {
        add("get_experiment", "marks", Map.of(), "{\"mark_out_0.01s\": -0.3306, \"mark_out_1s\": -0.3079}");
        var report = check("In 2019, it was -0.3306 cents at 0.01s and -0.31 at the 1-second mark: over 2 standard errors.",
                figure("mark_out_0.01s", "-0.3306", "marks"), figure("mark_out_1s", "-0.3079", "marks"));
        assertThat(report.unverified()).isEmpty();
    }

    /** So was this, but it was a real mistake: 0.33 cents. */
    @Test
    void flagsAResultThatIsAHundredTimesTooLarge() {
        assertThat(check("About -33 cents.", figure("net_profit", "-1010", "maker_runs")).unverified())
                .containsExactly("-33");
    }

    @Test
    void aResultIsNotASetting() {
        // 12 trades and a profit of -88.5 are results: the text needs a figure for them.
        assertThat(check("It made 12 trades and lost $88.50.").unverified()).containsExactly("12", "$88.50");
    }

    @Test
    void percentOnlyWorksWithAPercentSign() {
        Figure share = figure("maker_share", "0.7416", "maker_runs");
        assertThat(check("It was 74 percent.", share).clean()).isTrue();
        assertThat(check("It was 74.", share).unverified()).containsExactly("74");
    }

    @ParameterizedTest
    @CsvSource({
        "-1010.44, -1010.44, true",
        "-1010,    -1010.44, true",
        "-1010.0,  -1010.44, true",
        "-1010.4,  -1010.44, true",
        "-1011,    -1010.44, false",
        "-1000,    -1010.44, false",  // Rounded to hundreds: too vague to trace.
        "0.5,      0.45,     false",  // More than a tenth away.
        "0.06,     0.0564,   true",
        "0,        0.04,     false",
        "0,        0,        true",
        "2,        2.5,      false",
        "13,       12.5,     true",
        "12,       12.5,     true",  // Both ways of rounding a half are in use.
    })
    void rounding(BigDecimal written, BigDecimal actual, boolean expected) {
        assertThat(NumberCheck.isRounded(written, actual)).isEqualTo(expected);
    }
}
