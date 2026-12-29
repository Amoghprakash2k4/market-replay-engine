package lobsim.assistant;

import jakarta.validation.constraints.Min;
import java.net.URI;
import java.time.Duration;
import org.springframework.boot.context.properties.ConfigurationProperties;
import org.springframework.boot.context.properties.bind.DefaultValue;
import org.springframework.validation.annotation.Validated;

/**
 * @param backtesterUrl     where the Python API listens
 * @param backtesterTimeout for one request to it
 * @param maxToolCalls      per question
 * @param maxBacktests      per question, and part of the tool calls
 * @param runTimeout        how long to wait for one backtest
 * @param questionTimeout   for everything together
 * @param backup            asked when the main model fails
 */
@Validated
@ConfigurationProperties("assistant")
public record AssistantProperties(
        @DefaultValue("http://localhost:8000") URI backtesterUrl,
        @DefaultValue("15s") Duration backtesterTimeout,
        @DefaultValue("8") @Min(1) int maxToolCalls,
        @DefaultValue("3") @Min(0) int maxBacktests,
        @DefaultValue("90s") Duration runTimeout,
        @DefaultValue("3m") Duration questionTimeout,
        @DefaultValue Backup backup) {

    /** A second model, for when the first one fails. */
    public record Backup(String baseUrl, String apiKey, String model) {
        public boolean isSet() {
            return apiKey != null && !apiKey.isBlank();
        }

        /** Without the key, so that it can't end up in a log. */
        @Override
        public String toString() {
            return "Backup[" + baseUrl + ", " + model + "]";
        }
    }
}
