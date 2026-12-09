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

Two surfaces today, same engine:

1. **Library API** — call `agent_run(agent, request, emit, ctx)` from C/C++/Rust (FFI).
2. **NDJSON HTTP** — `msearch serve 8765` exposes these routes on
   `http://127.0.0.1:8765`:
   - `GET /?q=<query>&mode=rank|investigate|research` — NDJSON event stream
     (`application/x-ndjson`), one JSON object per line.
   - `POST /crawl` — body `{"url":...,"depth":N,"max_pages":N,"scope":"host|domain|external"}`;
     enqueues a bounded crawl and returns `202`.
   - `GET /crawl/status` — frontier counts (`pending/active/done/failed/skipped`).
   - `POST /scrape` — body `{"query":...,"intensity":0..4}`; promotes relevant
     registry sources and drains them.
   - `GET /registry/status` — source-registry totals.

### OpenAI-compatible tool shim

`msearch serve` exposes an OpenAI-compatible adapter (integration layer over the
agent; the core stays protocol-independent):

- `POST /v1/chat/completions` — body `{model, messages:[...]}`; uses the last
  `role:"user"` message, runs the agent in research mode, and returns a
  non-streaming OpenAI response. `content` is a deterministic evidence summary
  (search/evidence status + supporting/contradicting/independent counts + top
  source URLs); it never fabricates an answer. `stream:true` → 400.
- `GET /v1/models` — lists the local `msearch` model.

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
## Web Discovery, Crawling, and Local Corpus

msearch is a local-first crawler and search engine. It does not automatically discover the entire web from a natural-language question. Crawlers require seed URLs (and submissions, sitemaps, DNS/domain data, feeds, or inbound links) to begin traversal; coverage grows by following links from already-fetched pages. msearch therefore needs seeds or an optional external discovery provider (SearXNG/Brave) to obtain starting URLs.

msearch stores acquired pages and passages in a local SQLite corpus. Crawling and seeding consume device storage, so limit crawl depth, page counts, and scope on low-storage edge devices.

Large search engines differ: they maintain massive indexed databanks and serve results from those indexes. Users query their databanks; they do not crawl or fetch the web themselves. msearch instead keeps a smaller, inspectable corpus under user control.
