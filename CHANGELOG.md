# Changelog

All notable changes to msearch are documented here. This project adheres to
semantic versioning (pre-1.0: minor = feature, patch = fix).

## [0.1.0] — 2026-11-29

Initial public release of the msearch engine (Sandman Corporation).

### Added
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