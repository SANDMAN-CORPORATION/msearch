# Changelog

All notable changes to msearch are documented here. This project adheres to
semantic versioning (pre-1.0: minor = feature, patch = fix).

## [Unreleased]

### Added
- **Compact storage + layered dedup** (schema v8): per-record gzip of raw bodies
  (text pages keep passages only), exact-hash + SimHash near-duplicate gate +
  MinHash-LSH + per-host/per-collection boilerplate stripping; `msearch compact`
  re-gzips/dedupes an existing corpus; optional remote-embedding semantic dedup
  (opt-in, `MSEARCH_EMBED_URL`/`KEY`/`MODEL`).
- **Search-engine freshness**: adaptive recrawl intervals (`frontier.next_crawl_at`),
  conditional GET (ETag/If-Modified-Since → 304), sitemap `lastmod` hints, and
  surface-mode depth cap for mega-hosts.
- **Crawler-first auto-pipeline**: `msearch <url>` crawls (fetch + follow links);
  `msearch add` auto-enqueues same-host links; a background worker drains the
  frontier; a topic query on an empty corpus auto-seeds (bounded inline + background)
  from a starter list (`share/msearch/seeds.txt`, `MSEARCH_SEEDS`, `~/.msearch/seeds.txt`).
- **Named collections** (schema v7): `msearch collections list|new|use|rename|rm|label`;
  collection-scoped `search` / `stats` / `profile` / `export` (`MSEARCH_COLLECTION`).
- **`msearch profile [collection]`**: deterministic dataset profile — content-type,
  host concentration, crawl timeline, near-duplicate clusters, top terms (no AI).
- **Bulk ingest**: `msearch ingest cc <pattern>` (Common Crawl, needs zlib) and
  `msearch ingest wiki <title>`; provenance via `source_registry.via`.
- **DS connectors**: `msearch ds arxiv|data.gov|oai|github` — keyless metadata pages.
- **Type-first TUI** (persistent search bar, `:` command palette, scroll viewport) and
  TTY-aware CLI output (`--plain`, `--no-color`, `--border`, `NO_COLOR`).
- **Guidance**: `msearch learn collect|search|organize|export` + just-in-time tips.

### Fixed
- **`no such table: page`** on the query path: native search now schema-qualifies the
  ATTACHed corpus (`mem.`) and scopes results by the active collection.
- `msearch <url>` no longer searches for the URL string — it fetches/crawls it.

### Changed
- Dropped the `base`/`definition`/`implementation`/`research` query perspectives;
  a single real query is planned per search.

## [0.1.0] — 2026-11-29

Initial public release of the msearch engine (Sandman Corporation).

### Added
- **One-shot cross-platform bootstrapper**: `install.sh` (Linux/Termux/macOS) and
  `install.ps1` (Windows) install deps, build, and print next steps — no manual setup.
- Human UX: `msearch help`, `msearch version`, `msearch doctor`, friendly usage banner,
  non-TTY no-args prints help instead of blocking. (Human-facing only; no AI tools.)
- **Web-first, keyless default**: `web` provider (DuckDuckGo HTML → SearXNG fallback);
  `ddg` provider. `msearch "query"` now searches the live web with zero config.
- `msearch export <fmt> <file>` — export the corpus as `md` (human+AI report), `json`,
  `csv`, `graph` (GraphML), `bib` (BibTeX); Parquet via DuckDB.
- `msearch stats` (bar + sparkline overview), `msearch query` (FTS), `msearch graph`
  (SimHash near-duplicate clusters), `msearch viz` (terminal charts).
- **OpenAI-compatible AI adapter** (`MSEARCH_MODEL_URL`/`KEY`/`MODEL`) + opt-in AI query
  expansion; OpenAI-compatible tool shim in the HTTP server for agent frameworks.
- Docs: AI_INTEGRATION, DATA_SCIENCE, VISUALIZATION.
- M0: NDJSON protocol, CLI shell, disposable session, schema bootstrap, stub provider.
- M1: deterministic query planning + ranking; providers native/local/stub/brave/searxng;
  provenance and budgets.
- M2: native corpus — FETCH (SSRF-safe, size/time budgets), EXTRACT (HTML/JSON, entities,
  passages), INDEX (FTS5), `msearch add URL`.
- M3: link extraction, robots.txt, scenario/source_scenario metadata.
- M4: claim fingerprints, evidence gate, `investigate` and `research` modes.
- M5: `promote` / `policy` / `forget` / `recrawl` corpus management.
- M6: SimHash near-duplicate fingerprints and hamming distance.
- M7: optional task-scoped model adapter (env-gated, subordinate; disabled by default).
- M8: local HTTP/NDJSON server (`msearch serve`).
- Docs: frozen specification, user guide, HTTP API, license (PolyForm Noncommercial 1.0.0).

### License
- PolyForm Noncommercial License 1.0.0. Commercial use requires a paid license.