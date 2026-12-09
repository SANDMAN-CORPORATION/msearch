# Meta Seer User Guide

**Meta Seer** (official project name; binary and repository: `msearch`) is a **local-first,
crawler-first search engine and data-science companion**. It crawls the web itself from seed
URLs, builds its **own** full-text index, and queries that index — no third-party search
engine is required. Everything is stored in a persistent local corpus
(`~/.msearch/memory.db`) that doubles as a dataset.

## Install

```sh
pkg install clang sqlite libcurl make   # Termux
# or: apt install build-essential libsqlite3-dev libcurl4-openssl-dev zlib1g-dev
make
```

## The 30-second tour

```sh
msearch                                   # full-screen app (type to search)
msearch "who runs sandman corporation?"   # topic query (auto-seeds + crawls on empty corpus)
msearch https://example.com/page          # URL input -> fetch + follow links + index
msearch crawl https://example.com         # crawl a whole site (same-host)
msearch stats                             # corpus overview
msearch profile                           # dataset profile (types, hosts, timeline, terms)
msearch export csv out.csv                # hand off to pandas/R
```

There are **no manual crawl/add steps** for the common case: a URL crawls itself, and a
topic query on an empty corpus auto-seeds from a starter list, crawls a bounded slice
inline, then continues in a background worker.

## How search works (crawler-first)

1. **Seed** — a URL you give, `msearch crawl/discover <url>`, or `--seed-file <list>`
   (starter: `share/msearch/seeds.txt`, override `MSEARCH_SEEDS` or `~/.msearch/seeds.txt`).
2. **Frontier** — a persistent, robots-aware, rate-limited, SSRF-safe BFS queue.
3. **Fetch + extract + index** — pages are parsed to passages and stored in your own
   FTS5 index, tagged with their source host.
4. **Query** — `msearch <topic>` searches your index and ranks results deterministically.
   A single real query is used (the old base/definition/implementation/research
   perspectives were removed as noise).

Modes: **online** = fetch/crawl live (web scenarios); **offline** = query the local
index (Local Datasets). Auto-detected; the TUI toggle switches between them.

## App mode (TUI)

`msearch` opens a **type-first** full-screen app: a persistent search bar (just type and
press Enter), `Tab` to move focus, `:` for a command palette (add, crawl, stats, graph,
export, learn, collections, quit), `↑/↓` to scroll results, `?` help, `q` quit. Typing a
URL fetches it; typing a topic searches (auto-seeding when empty).

## Classic CLI

```sh
msearch --cli                 # classic prompt
msearch "question"            # one-shot (formatted)
msearch --json "question"     # NDJSON for scripts
msearch --plain "question"    # one record per line (no color/ANSI)
msearch --no-color ...        # disable color
```

Output is TTY-aware: color only on a terminal, honors `NO_COLOR`, `--no-color`,
`--plain`, `--border`, `--json`.

## Collecting data

```sh
msearch add <url> [<url> ...] [--file list.txt]   # fetch page(s); auto-enqueues links
msearch crawl <url> [--depth N] [--max-pages N] [--workers N]
msearch crawl --seed-file <list>                    # seed the frontier from a list
msearch crawl --resume | --status
msearch discover <url>                              # metadata-only registry fill
msearch scrape --relevant "<query>"                 # relevance-gated scrape
```

A background worker drains the frontier automatically (POSIX); `--no-worker` /
`--foreground` disables it. `msearch crawl --status` shows frontier + last run.

## Organizing (collections)

Collections are named, many-to-many labels over pages (a page can be in several).

```sh
msearch collections new research
msearch collections use research      # set the active collection
msearch collections list
msearch collections rename research rsch
msearch collections label <url> research
msearch collections rm research
```

The active collection scopes `search`, `stats`, `profile`, and `export`
(`MSEARCH_COLLECTION` env overrides).

## Inspecting the dataset

```sh
msearch stats [collection]            # counts, top hosts (bar), passages/page (sparkline)
msearch profile [collection]          # content-type, host concentration, timeline,
                                       #   near-duplicate clusters, top terms
msearch query "<terms>"               # deterministic FTS over passages
msearch graph                         # SimHash near-duplicate clusters (hamming<=3)
```

## Export (analysis handoff)

```sh
msearch export csv   out.csv [collection]
msearch export json  out.json [collection]
msearch export md    report.md [collection]
msearch export graph out.graphml
msearch export bib   refs.bib [collection]
```

## Compact storage & dedup (reduce redundancy)
Meta Seer stores only new, non-redundant content:
- **Compact**: raw bodies are per-record gzipped; text pages keep passages only.
  `msearch compact` re-gzips/dedupes an existing corpus (opt-in, reports bytes saved).
- **Dedup ladder**: exact hash → SimHash near-duplicate (hamming≤3) → MinHash-LSH
  (tunable Jaccard) → boilerplate stripping (repeated nav/header/footer/templates
  removed per-host and per-collection). Optional remote-embedding semantic dedup is
  opt-in (`MSEARCH_EMBED_URL`/`KEY`/`MODEL`) and never required.
- **Freshness**: adaptive recrawl intervals, conditional GET (304), sitemap `lastmod`
  hints, and surface-mode depth caps for mega-hosts.

## Bulk ingest & data connectors

```sh
msearch ingest wiki "WASI"                    # Wikipedia summary -> corpus
msearch ingest cc "example.com/*" --limit 20  # Common Crawl (needs zlib)
msearch ds arxiv "wasi" --max 5               # arXiv metadata pages
msearch ds data.gov "climate" --max 5         # data.gov (CKAN) metadata pages
msearch ds oai <base-url> [--set s] [--prefix oai_dc]
msearch ds github <owner/repo> [path]
```

Ingest/connectors are explicit, keyless, bounded (`--limit`/`--max`), and tag provenance
in `source_registry.via` (`commoncrawl`/`wikipedia`/`arxiv`/`data.gov`/`oai`/`github`).

## Guidance (rookie -> data scientist)

Just-in-time tips appear after add/crawl/search/export (suppressed under
`--json`/`--plain`/non-TTY/`--yes`), and `msearch learn collect|search|organize|export`
gives short interactive lessons that end with a real command.

## Corpus management

```sh
msearch promote <url>          # mark source preferred + authority 1.0
msearch policy <url> <weight>  # set user weight
msearch forget <url>           # remove a link (+ registry entry)
msearch recrawl <url>          # mark source for recrawl
```

## Providers

`MSEARCH_PROVIDER` selects the provider: `native` (default, offline FTS5), `local`,
`stub` (fixtures), `brave` (needs `MSEARCH_BRAVE_API_KEY`), `searxng`. Providers are
**opt-in and secondary** — the crawler + your own index is the primary path.

## HTTP API

```sh
msearch serve 8765
curl "http://127.0.0.1:8765/search?q=wasi"
```

Streams NDJSON events. See [HTTP_API.md](HTTP_API.md).

## Configuration

| Env var | Purpose |
|---|---|
| `MSEARCH_MEMORY` | Corpus path (default `~/.msearch/memory.db`) |
| `MSEARCH_PROVIDER` | Provider: native/local/stub/brave/searxng |
| `MSEARCH_BRAVE_API_KEY` | Brave API key |
| `MSEARCH_SEEDS` | Seed file for auto-seed (overrides `~/.msearch/seeds.txt`) |
| `MSEARCH_COLLECTION` | Active collection override |
| `MSEARCH_INTENSITY` | Query intensity preset (low/medium/high) |
| `MSEARCH_FETCH_TIMEOUT_MS` | Fetch timeout (default 15000) |
| `MSEARCH_FETCH_MAX_BYTES` | Max body bytes (default 4 MiB) |
| `MSEARCH_MODEL_URL` | Optional model endpoint (subordinate; disabled if unset) |
| `NO_COLOR` | Disable color output |

## License

Free for personal and noncommercial use (PolyForm Noncommercial 1.0.0). Commercial use
requires a paid license — see [../COMMERCIAL-LICENSE.md](../COMMERCIAL-LICENSE.md).
## Web Discovery, Crawling, and Local Corpus

msearch is a local-first crawler and search engine. It does not automatically discover the entire web from a natural-language question. Crawlers require seed URLs (and submissions, sitemaps, DNS/domain data, feeds, or inbound links) to begin traversal; coverage grows by following links from already-fetched pages. msearch therefore needs seeds or an optional external discovery provider (SearXNG/Brave) to obtain starting URLs.

msearch stores acquired pages and passages in a local SQLite corpus. Crawling and seeding consume device storage, so limit crawl depth, page counts, and scope on low-storage edge devices.

Large search engines differ: they maintain massive indexed databanks and serve results from those indexes. Users query their databanks; they do not crawl or fetch the web themselves. msearch instead keeps a smaller, inspectable corpus under user control.
