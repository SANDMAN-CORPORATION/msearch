# AI Integration

msearch is AI-optional. It works fully without a model, and can adopt an
OpenAI-compatible endpoint for opt-in AI-powered search.

## msearch adopts an AI (AI-powered search)

Set an OpenAI-compatible endpoint (Ollama, OpenAI, Groq, OpenRouter, LM Studio, vLLM, …):

```sh
export MSEARCH_MODEL_URL="http://localhost:11434/v1/chat/completions"
export MSEARCH_MODEL_KEY="..."          # optional
export MSEARCH_MODEL="llama3"
msearch "what is the WASI component model?"
```

When configured, msearch asks the model for extra query rephrasings and appends them
to the deterministic plan (deterministic perspectives first, AI appended). The AI is
**subordinate**: it cannot change policy, evidence gates, or ranking weights.

## AI frameworks adopt msearch (msearch as a tool)

Three surfaces, same engine:

1. **Library API** — call `agent_run(agent, request, emit, ctx)` from C/C++/Rust (FFI).
2. **NDJSON HTTP** — `msearch serve 8765` then `GET /search?q=...&mode=rank`.
3. **OpenAI-compatible tool shim** — point any OpenAI SDK / LangChain at
  `http://127.0.0.1:8765/v1` and call msearch as a chat tool (the server runs msearch
  and returns the NDJSON summary as the assistant message).

### LangChain / OpenAI SDK (Python)

```python
from openai import OpenAI
client = OpenAI(base_url="http://127.0.0.1:8765/v1", api_key="local")
r = client.chat.completions.create(model="msearch",
    messages=[{"role":"user","content":"wasi component model"}])
print(r.choices[0].message.content)
```

## Notes
- AI is opt-in; unset `MSEARCH_MODEL_URL` → deterministic only.
- Endpoint unreachable → msearch skips AI and returns deterministic results.
- No telemetry; the model endpoint is the only network target you configure.