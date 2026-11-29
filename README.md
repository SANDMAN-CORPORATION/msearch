# msearch

**A local-first, deterministic web-research engine.** msearch turns a question into
structured, inspectable research over a persistent, user-controlled corpus — no AI
required, no cloud required.

> msearch is a product of **Sandman Corporation**.
> Licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal,
    educational, and noncommercial use. **Commercial use requires a paid license**
    (see [COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md)).

## Why msearch

Most search tools hide the work behind a generated answer. msearch makes the research
**inspectable**: the query perspectives it planned, the passages it retrieved, the source
provenance, the ranking components, and whether the evidence is actually sufficient.

- **Local-first** — a persistent local corpus is the primary retrieval substrate.
- **Deterministic** — identical corpus + query produce identical, explainable rankings.
- **No AI required** — works fully offline with no model and no third-party search API.
- **Honest** — distinguishes relevance from evidence; never claims support the corpus lacks.
- **Portable** — C11/POSIX; runs on Linux, Android Termux, and other POSIX systems.

## Features

- Deterministic multi-perspective query planning (`base`, `definition`, `implementation`, `research`).
- Native FTS5 retrieval over a local corpus (works offline).
- Explicit, SSRF-safe URL acquisition (`msearch add URL`) with HTML/JSON extraction.
- Explainable ranking: `0.60·lexical + 0.20·phrase + 0.10·authority + 0.10·novelty`.
- Evidence gating (≥3 passages, ≥2 independent groups, ≥2 scenarios).
- Three modes: **rank**, **investigate** (fetch + extract + evidence), **research** (claims + gate).
- Optional external providers (Brave, SearXNG) for acquisition only.
- Local HTTP/NDJSON API for scripts and other clients.
- Event-sourced audit trail (NDJSON) and a persistent corpus independent of chat sessions.

## Install

Requirements: a C11 compiler (`cc`/`clang`/`gcc`), `sqlite3`, `libcurl`, and `make`.

```sh
git clone https://github.com/Sandman-Corporation/msearch.git
cd msearch
make
```

On Android Termux:

```sh
pkg install clang sqlite libcurl make
make
```

## Usage

```sh
msearch                       # interactive session
msearch "What is the WASI component model?"   # one-shot rank
msearch add https://example.com/page          # acquire a page into the corpus
msearch serve 8765            # local HTTP API on 127.0.0.1:8765
msearch promote https://example.com/page      # mark a source preferred
msearch policy https://example.com/page 2.0   # set source weight
msearch forget https://example.com/page       # remove a link
msearch recrawl https://example.com/page      # mark for recrawl
```

The corpus lives at `~/.msearch/memory.db` (override with `MSEARCH_MEMORY`).

## Providers

`MSEARCH_PROVIDER` selects the search provider: `native` (default, FTS5 corpus),
`local` (alias), `stub` (offline fixtures), `brave` (needs `MSEARCH_BRAVE_API_KEY`),
`searxng`.

## Modes

| Mode | Behavior |
|---|---|
| `rank` | Plan queries, retrieve, deterministic ranking, report ranked results. |
| `investigate` | Rank, then fetch + extract the top pages and evaluate evidence. |
| `research` | Rank, cluster claims, apply the evidence gate, report sufficiency. |

## HTTP API

`GET http://127.0.0.1:8765/search?q=<query>&mode=rank` streams NDJSON events
(`started`, `query_planned`, `result_ranked`, `page_fetched`, `claim_scored`, `completed`).
See [docs/HTTP_API.md](docs/HTTP_API.md).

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
`licensing@sandmancorporation.dev`. See [LICENSE](LICENSE) and
[COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md).