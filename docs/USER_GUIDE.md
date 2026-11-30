# msearch User Guide

msearch is a local-first web-research engine. It searches a persistent local corpus,
plans multiple query perspectives, ranks results deterministically, and — in the
investigate/research modes — fetches pages and evaluates whether the evidence is
sufficient.

## Install

```sh
pkg install clang sqlite libcurl make   # Termux
# or: apt install build-essential libsqlite3-dev libcurl4-openssl-dev
make
```

## First query

**App mode (recommended):** just run `msearch` — a full-screen menu app with buttons
(Search, Add URL, Stats, Graph, Export, Update, Quit). Use ↑/↓ + Enter, `q` to quit.

**Classic CLI (developers):**
```sh
msearch --cli                 # classic prompt
msearch "who runs sandman corporation?"   # one-shot (formatted)
msearch --json "..."          # NDJSON for scripts
msearch update                # pull latest + rebuild
```

## Online / Offline
msearch auto-detects connectivity and branches:
- **Online**: live web search + fetch top pages into the local corpus.
- **Offline**: native full-text search over the local corpus only.
Use the menu **Online/Offline** item to force a mode.

## Optional AI (Ollama)
If `ollama` is installed, the menu **AI (Ollama)** item lets you pull/use a local
model (optional, subordinate). If not installed, it shows `pkg install ollama`.
The deterministic search works without any AI.

You will see the planned queries, the ranked sources with score breakdowns, and a
terminal status (`ranked`). With an empty corpus, native retrieval returns zero results
and suggests seeding it.

## Seeding the corpus

```sh
msearch add https://example.com/some-page
```

This fetches the page (SSRF-safe, size/time limited), extracts passages, indexes them,
and stores them in `~/.msearch/memory.db`. Repeat for the sources you care about; native
retrieval then works fully offline.

## Modes

- **rank** (default): plan + retrieve + rank.
- **investigate**: rank, then fetch and extract the top pages, and report evidence state.
- **research**: rank, cluster claims, and apply the evidence gate (≥3 passages, ≥2 groups,
  ≥2 scenarios) → `answered` or `insufficient_evidence`.

Set the mode via the HTTP API (`?mode=investigate|research`) or by editing the request in
`cli.c`.

## Corpus management

```sh
msearch promote <url>          # mark source preferred + authority 1.0
msearch policy <url> <weight>  # set user weight
msearch forget <url>           # remove a link
msearch recrawl <url>          # mark source for recrawl
```

## Providers

`MSEARCH_PROVIDER` selects the provider: `native` (default, offline FTS5), `local`,
`stub` (fixtures), `brave` (needs `MSEARCH_BRAVE_API_KEY`), `searxng`.

## HTTP API

```sh
msearch serve 8765
curl "http://127.0.0.1:8765/search?q=wasi&mode=rank"
```

Streams NDJSON events. See [HTTP_API.md](HTTP_API.md).

## Configuration

| Env var | Purpose |
|---|---|
| `MSEARCH_MEMORY` | Corpus path (default `~/.msearch/memory.db`) |
| `MSEARCH_PROVIDER` | Provider: native/local/stub/brave/searxng |
| `MSEARCH_BRAVE_API_KEY` | Brave API key |
| `MSEARCH_FETCH_TIMEOUT_MS` | Fetch timeout (default 15000) |
| `MSEARCH_FETCH_MAX_BYTES` | Max body bytes (default 4 MiB) |
| `MSEARCH_MODEL_URL` | Optional model endpoint (subordinate; disabled if unset) |

## License

Free for personal and noncommercial use (PolyForm Noncommercial 1.0.0). Commercial use
requires a paid license — see [../COMMERCIAL-LICENSE.md](../COMMERCIAL-LICENSE.md).