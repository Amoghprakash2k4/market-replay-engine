package lobsim.assistant;

import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;
import java.util.concurrent.TimeoutException;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.http.HttpStatus;
import org.springframework.http.ProblemDetail;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RestController;

@RestController
public class AskController {

    public record Question(@NotBlank @Size(max = 1000) String question) {}

    private static final Logger log = LoggerFactory.getLogger(AskController.class);
    private final Assistant assistant;

    public AskController(Assistant assistant) {
        this.assistant = assistant;
    }

    @PostMapping("/ask")
    public Assistant.Reply ask(@Valid @RequestBody Question question) throws TimeoutException, InterruptedException {
        return assistant.ask(question.question());
    }

    @ExceptionHandler
    ProblemDetail unavailable(BacktesterException.Unavailable error) {
        return ProblemDetail.forStatusAndDetail(HttpStatus.SERVICE_UNAVAILABLE, error.getMessage());
    }

    @ExceptionHandler
    ProblemDetail tooManyCalls(BacktesterException.TooManyCalls error) {
        return ProblemDetail.forStatusAndDetail(HttpStatus.BAD_GATEWAY, error.getMessage());
    }

    @ExceptionHandler
    ProblemDetail tooSlow(TimeoutException error) {
        return ProblemDetail.forStatusAndDetail(HttpStatus.GATEWAY_TIMEOUT, "This question took too long");
    }

    /** The provider's message may hold details of the account, so it goes to the log only. */
    @ExceptionHandler
    ProblemDetail modelFailed(RuntimeException error) {
        log.error("The model gave no usable answer", error);
        return ProblemDetail.forStatusAndDetail(HttpStatus.BAD_GATEWAY, "The model gave no usable answer. See the log");
    }
}
