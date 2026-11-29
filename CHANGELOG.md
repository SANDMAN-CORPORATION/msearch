# Changelog

All notable changes to msearch are documented here. This project adheres to
semantic versioning (pre-1.0: minor = feature, patch = fix).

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