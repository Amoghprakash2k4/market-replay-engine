# assistant

Answers questions about the backtests in plain English, and checks every number in its own answer.

```mermaid
flowchart LR
    U["Page or POST /ask"] --> A["Spring Boot<br/>+ Spring AI"]
    A <--> M["Language model<br/>(your choice)"]
    A -->|"6 tools"| P["Python API"]
    P --> R[("Finished experiments<br/>and new runs")]
    A --> C["Number check"] --> U
```

A language model can write a convincing number that nobody measured. So the answer isn't trusted:

- The model returns its text and a list of figures, each with a field and a source (a run or an experiment).
- `NumberCheck` looks up each figure in that field of that source, among what the tools returned **for this question**.
- Every number in the text must be a verified figure, or a setting such as "200 µs". Anything else is flagged on the page.

What the check can't see: a real number with a wrong explanation, or "earned $1,010" for a loss of $1,010.

## Run it

Needs Java 21+, Maven and the trading day in `data/`.

1. Copy `.env.example`, next to the Makefile, to `.env` and paste your keys into it. Git ignores `.env`.
   - Gemini, the main model: https://aistudio.google.com/apikey
   - Groq, the backup: https://console.groq.com/keys. Leave it empty to have none.
2. `make api` in one terminal.
3. `make assistant` in another.

Then open http://localhost:8080. Questions and tool results are sent to the provider,
except with Ollama. On Gemini's free tier, Google may use them to improve its products.

**The backup.** If the main model fails, for example because its quota is used up, the question starts again from the beginning on the
backup, with its own tool calls. An answer never mixes two models, and the page names the one that gave it. Groq's free tier allows
8,000 tokens a minute for `qwen3.8-27b` (December 2026). A question with several tool calls can need more, and then fails there too.

Why Qwen: `openai/gpt-oss-120b` failed all three questions tried, because it "called" its final answer as if it were a tool, which
Groq refuses. Qwen answered the same three.

**Other providers.** Set these in `.env`, and add the key:

| `ASSISTANT_PROVIDER` | Key | `ASSISTANT_MODEL` |
| --- | --- | --- |
| `google-genai` | `GEMINI_API_KEY` | such as `gemini-helium` |
| `anthropic` | `ANTHROPIC_API_KEY` | `claude-sonnet-5-6` if left out |
| `openai` | `OPENAI_API_KEY` | required |
| `ollama`, on your own computer | none | required, a model that can call tools |

`make assistant-eval` asks 20 questions with known answers and counts the right ones, for each model separately. `make assistant-test` needs no model and no key.

## Limits per question

8 tool calls, 3 new backtests, 90 seconds per backtest, 3 minutes in total. A model that keeps calling tools is first told to stop,
and is cut off after 3 more calls. All are `assistant.*` properties; see `AssistantProperties`.

## Code

| File | Does |
| --- | --- |
| `Assistant` | One question from start to end, with the time limit |
| `BacktestTools` | The six tools the model may use, their limits, and the evidence |
| `NumberCheck` | Compares the answer with the evidence |
| `BacktestApi` | HTTP calls to the Python API |
| `system-prompt.md` | The instructions to the model |
| `../python/api/` | The Python side: `app.py`, `runs.py`, `experiments.py`, and `evaluate.py` with the 20 questions |
