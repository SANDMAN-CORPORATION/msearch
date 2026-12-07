# Meta Seer

**A local-first meta-search & web crawler for data collection and research.** Meta Seer
turns a question into structured, inspectable research over a persistent, user-controlled
corpus — crawling live web scenarios (online) into Local Datasets (offline) for data science,
research, and investigation. No AI required; no cloud required.

> **Meta Seer** is the official project name. The binary and GitHub repository are named
> `msearch` (so commands read `msearch …`); "Meta Seer" and "msearch" refer to the same
> product, a project of **Sandman Corporation**.
> Licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal,
    educational, and noncommercial use. **Commercial use requires a paid license**
    (see [COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md)).

## Why msearch

Most search tools hide the work behind a generated answer. msearch makes the research
**inspectable** and **works from the CLI as a first-class web crawler**: it plans multiple
queries, searches the web (keyless by default), fetches the top results, extracts passages,
and stores them in an offline, indexable corpus for research and data science.

- **Crawler-first, local-first** — the autonomous crawler builds a persistent local
  corpus; search runs over that corpus offline. Third-party search (SearXNG/Brave) is
  optional, opt-in discovery for finding seed URLs, with a guided setup (`msearch guide`).
- **Local-first** — every fetched page is stored in a persistent local corpus; later
  queries run offline against the index.
- **Deterministic** — identical corpus + query produce identical, explainable rankings.
- **No AI required** — works fully offline with no model; optional AI query expansion is
  subordinate (env-gated).
- **Honest** — distinguishes relevance from evidence; never claims support the corpus lacks.
- **Portable** — C11; builds on Linux, Android Termux, and Windows (MinGW/MSYS with
  Winsock). A `ms_compat.h` layer maps sockets/clock/mkdir per platform.

## Features

- Crawler-first, seed-driven: `msearch <url>` fetches a page, `msearch crawl/discover <url>`
  expands a host (sitemaps + links), `--seed-file <list>` seeds the frontier. Search queries
  YOUR own index; no third-party engine is the discovery source.
- Dataset profile: `msearch profile [collection]` — deterministic content-type/host/timeline
  breakdown + near-duplicate clusters, rendered as terminal charts (no AI).
- Deterministic single-query planning over the local FTS index (works offline).
- Native FTS5 retrieval over a local corpus (works offline).
- Autonomous same-host crawler with a persistent, resumable frontier, bounded concurrency,
  per-host politeness (robots.txt allow/disallow subset; configurable delay, not robots Crawl-delay), sitemap ingestion, and a real crawl-graph dataset.
- Capability-based acquisition (`msearch add URL` / `msearch crawl URL`): HTML/JSON/XML/CSV/text
  parsed to passages; PDF/binary stored raw with a parse status.
- Source registry + relevance gate: `msearch discover URL` fills a metadata-only source/links
  registry; `msearch scrape --relevant "query"` promotes only relevant sources (lazy Range fetch)
  and scrapes them. Query output lists sources alongside ranked results.
- Query intensity: `--intensity low|medium|high` (or `MSEARCH_INTENSITY`) scales query breadth,
  results, source count, and crawl depth in one preset.
- Named collections (datasets): label pages into many-to-many collections
  (`msearch collections new|use|list|rename|rm|label`), then scope `stats`/`export` to one.
- Search-engine feel: `!gh`/`!yt`/`!so`/`!w`/`!mdn` scope a query to a host, `!! <host>` crawls that
  host, results show host chips + a facet line, and empty states suggest the next move.
- Full auto-pipeline: a URL crawls itself, `add` auto-enqueues links, a background worker drains
  the frontier, and a topic query on an empty corpus auto-seeds (bounded inline + background).
- Compact + dedup: per-record gzip of raw bodies (text pages keep passages only),
  exact-hash + SimHash near-duplicate gate + MinHash-LSH + per-host/collection
  boilerplate stripping; `msearch compact` re-gzips/dedupes an existing corpus.
  Only new, non-redundant content is stored.
- Search-engine freshness: adaptive recrawl intervals + conditional GET (304) +
  sitemap `lastmod` hints + surface-mode depth cap for mega-hosts.
- Bulk ingest & connectors: `msearch ingest cc|wiki` (Common Crawl/Wikipedia) and
  `msearch ds arxiv|data.gov|oai|github` build the corpus from keyless sources.
- Rookie-to-data-scientist guidance: just-in-time tips after add/crawl/search/export and
  `msearch learn collect|search|organize|export` short lessons.
- TTY-aware output: color only on a terminal, honors `NO_COLOR`, `--no-color`, `--plain`
  (one record per line), `--border`, and `--json` (NDJSON, no ANSI).
- Explainable ranking: `0.60·lexical + 0.20·phrase + 0.10·authority + 0.10·novelty`.
- Evidence gating (≥3 passages, ≥2 independent groups, ≥2 scenarios).
- Three modes: **rank**, **investigate** (fetch + extract + evidence), **research** (claims + gate).
- Optional external providers (Brave, SearXNG) for acquisition only.
- Local HTTP/NDJSON API for scripts and other clients.
- Event-sourced audit trail (NDJSON) and a persistent corpus independent of chat sessions.

## Install

**One-shot bootstrapper (recommended)** — clones (if needed), installs deps, builds,
and installs the binary to `~/.local/bin` (override with `PREFIX`):

```sh
# Linux / Termux / macOS
curl -fsSL https://raw.githubusercontent.com/Sandman-Corporation/msearch/main/install.sh | sh
# or, from a clone:
sh install.sh
```

```powershell
# Windows (PowerShell)
irm https://raw.githubusercontent.com/Sandman-Corporation/msearch/main/install.ps1 | iex
# or, from a clone:
.\install.ps1
```

**Manual build** (requirements: C11 compiler, `sqlite3`, `libcurl`, `make`):

```sh
git clone https://github.com/Sandman-Corporation/msearch.git
cd msearch
make
```

On Android Termux: `pkg install clang sqlite libcurl make`.
On Windows (MinGW/MSYS2): install `mingw-w64-x86_64-{gcc,sqlite3,curl}` + `make`.

Then `./msearch` (or `msearch help`). The bootstrapper and installer are **human-facing**
convenience only — no network calls beyond your OS package manager.

## Usage

```sh
msearch                       # interactive session (first-run guided setup)
msearch guide                 # configure optional discovery (SearXNG / Brave)
msearch "What is the WASI component model?"   # one-shot: local search + rank
msearch crawl https://example.com            # autonomous same-host scrape (foreground)
msearch crawl https://example.com --depth 3 --max-pages 200 --workers 8
msearch crawl --resume         # continue a pending frontier
msearch crawl --status         # frontier + last-run overview
msearch crawl --seed-file <list>  # seed the frontier from a URL list
msearch discover https://example.com         # metadata-only source registry fill
msearch scrape --relevant "your query"       # relevance-gated scrape of registry
msearch scrape https://example.com/page      # scrape one URL
msearch "your query" --intensity high        # query with intensity preset
msearch add https://example.com/page          # acquire a single page into the corpus
msearch add <url1> <url2> --file list.txt      # bulk acquire
msearch collections new research               # create a named dataset
msearch collections use research              # switch the active dataset
msearch collections list                      # list datasets + page counts
msearch stats research                        # per-collection overview
msearch profile research                      # dataset profile (types, hosts, timeline)
msearch export csv out.csv research           # export one dataset (pandas/R)
msearch learn collect                         # short data-science lesson
msearch ingest wiki "WASI"                     # bulk ingest a Wikipedia article
msearch ingest cc "example.com/*" --limit 20   # bulk ingest from Common Crawl (zlib)
msearch ds arxiv "wasi" --max 5                # data connectors (metadata pages)
msearch ds data.gov "climate" --max 5
msearch serve 8765            # local HTTP API on 127.0.0.1:8765
msearch export corpus.json    # dump the corpus as JSON (data science)
msearch promote https://example.com/page      # mark a source preferred
msearch policy https://example.com/page 2.0   # set source weight
msearch forget https://example.com/page       # remove a link
msearch recrawl https://example.com/page      # mark for recrawl
```

The corpus lives at `~/.msearch/memory.db` (override with `MSEARCH_MEMORY`); optional
discovery config lives at `~/.msearch/config` (mode 0600).

## Providers

`MSEARCH_PROVIDER` selects the provider: `native`/`local` (default — offline FTS5 corpus
built by the crawler), `stub` (offline fixtures), `web` (DuckDuckGo → SearXNG discovery),
`ddg`, `brave` (needs `MSEARCH_BRAVE_API_KEY`), `searxng` (needs `MSEARCH_SEARXNG_URL`).
Run `msearch guide` for a guided, validating setup that writes `~/.msearch/config`.

## Modes

| Mode | Behavior |
|---|---|
| `rank` | Plan queries, retrieve, deterministic ranking, report ranked results. |
| `investigate` | Rank, then fetch + extract the top pages and evaluate evidence. |
| `research` | Rank, cluster claims, apply the evidence gate, report sufficiency. |

## HTTP API

- `GET http://127.0.0.1:8765/search?q=<query>&mode=rank` streams NDJSON events
  (`started`, `query_planned`, `result_ranked`, `page_fetched`, `claim_scored`, `completed`).
- `POST http://127.0.0.1:8765/crawl` with `{"url":...,"depth":4,"max_pages":500,"scope":"host"}`
  enqueues a crawl (non-blocking, `202 Accepted`).
- `POST http://127.0.0.1:8765/scrape` with `{"query":...,"intensity":2}` relevance-gates the
  source registry and scrapes (non-blocking).
- `GET http://127.0.0.1:8765/crawl/status` returns frontier counts
  (`{"pending":..,"active":..,"done":..,"failed":..,"skipped":..}`).
- `GET http://127.0.0.1:8765/registry/status` returns `{total,scraped,pending}`.

See [docs/HTTP_API.md](docs/HTTP_API.md).

## AI integration (optional)

Point msearch at any OpenAI-compatible endpoint for AI-powered query expansion:
```sh
export MSEARCH_MODEL_URL="http://localhost:11434/v1/chat/completions"
export MSEARCH_MODEL="llama3"
msearch "what is the WASI component model?"
```
Or plug msearch into your agent framework via the OpenAI-compatible tool shim
(`POST /v1/chat/completions`) / NDJSON HTTP / `agent_run` C API. See
[docs/AI_INTEGRATION.md](docs/AI_INTEGRATION.md).

## Data science & visualization

```sh
msearch stats                       # corpus overview (bar + sparkline)
msearch query "wasi"                # deterministic FTS over passages
msearch graph                       # near-duplicate clusters (SimHash)
msearch export md report.md         # human + AI report
msearch export csv corpus.csv       # pandas / spreadsheets
msearch export graph corpus.graphml # Gephi / Observable
msearch export bib refs.bib         # BibTeX
```
Parquet via DuckDB. See [docs/DATA_SCIENCE.md](docs/DATA_SCIENCE.md) and
[docs/VISUALIZATION.md](docs/VISUALIZATION.md).

## Build & test

```sh
make          # build the msearch binary
make test     # run the test suite
make g0       # M2 capability/performance gate (FTS5 tokenizer, 100k corpus)
```

## Documentation

- [docs/USER_GUIDE.md](docs/USER_GUIDE.md) — end-user guide.
- [docs/HTTP_API.md](docs/HTTP_API.md) — HTTP/NDJSON protocol.
- [docs/MSEARCH_Frozen_Project_Documentation/](docs/MSEARCH_Frozen_Project_Documentation/) — full frozen specification.
- [CONTRIBUTING.md](CONTRIBUTING.md) · [CHANGELOG.md](CHANGELOG.md) · [NOTICE](NOTICE).

## License

PolyForm Noncommercial License 1.0.0. Free for personal, educational, and noncommercial
use. **Commercial use requires a separate paid license** — contact
`zsarfreelance@gmail.com`. See [LICENSE](LICENSE) and
[COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md).

## Support

msearch is free for personal and noncommercial use. If it helps your research or
workflow, you can support development:

- **[Support via Razorpay](https://razorpay.me/@zsar)** — one-time contribution.
- Commercial licensing: see [COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md).

Contributions are appreciated but never required. See [SUPPORT.md](SUPPORT.md).