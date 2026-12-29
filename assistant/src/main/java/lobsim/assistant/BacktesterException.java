package lobsim.assistant;

/** The question can't be answered at all. These aren't told to the model but to the user. */
public abstract class BacktesterException extends RuntimeException {
    protected BacktesterException(String message, Throwable cause) {
        super(message, cause);
    }

    public static class Unavailable extends BacktesterException {
        public Unavailable(Throwable cause) {
            super("The backtester doesn't answer. Is the Python API running?", cause);
        }
    }

    public static class TooManyCalls extends BacktesterException {
        public TooManyCalls() {
            super("The model kept calling tools after its limit, so this question was stopped", null);
        }
    }
}
