# 11. Milestones and Acceptance

## 11.1 Roadmap

The roadmap is intentionally ordered by dependency. A milestone does not silently absorb future capabilities.

| Milestone | Scope | Exit condition |
|---|---|---|
| M0 | Protocol, CLI shell, session lifecycle, schema bootstrap/read-only memory lifecycle, stub/offline fixtures | CLI and NDJSON contract work; tests pass; session is disposable |
| M1 | Deterministic query planning and ranking foundation; provider interfaces and provenance boundaries | Ranking and query planning are deterministic and testable |
| M2 | Native corpus: FETCH, EXTRACT, INDEX, native RETRIEVE, existing RANK | URL→page/passages→FTS5→native ranked results works |
| M3 | Link extraction/discovery controls, robots policy, scenario/source metadata foundations | Controlled discovery and source metadata are testable |
| M4 | RELATE/EVIDENCE foundations, claim clusters, evidence gate, research loop | Claim/evidence acceptance corpus passes |
| M5 | Optional external acquisition providers and explicit corpus promotion/policy operations | Providers remain optional and acquisition-only |
| M6 | Anti-duplication and typed relations: SimHash/related fingerprints, duplicate/derivative/citation, independent roots | Syndicated/derivative corpus tests pass |
| M7 | Optional task-scoped AI adapter; operational hardening and corpus rebuild/repair tooling | Model-off baseline remains green; model output is constrained |
| M8 | Local HTTP API/UI and multi-client operation | Same runtime/protocol semantics work through HTTP |

External discovery providers arrive at M5 in the revised roadmap. Native retrieval does not depend on them.

## 11.2 M2-G0 empirical gate

M2 implementation begins only after the G0 capability checks establish that the target SQLite/libcurl/toolchain supports the required behavior.

### G0.1 — capability and vocabulary test

Test the exact FTS5 tokenizer configuration against:
- `component-model`
- `component_model`
- `wasi.preview1`
- `wasm32-wasi`
- `wasm32-unknown-wasi`
- `preview1`
- representative HTTP and HTTPS URLs embedded in extracted prose.

Record tokenization and MATCH behavior. The exact tokenizer SQL is:

```sql
tokenize = 'unicode61 tokenchars ''_-.'''
```

Test FTS5 contentless behavior, including `contentless_delete=1` where SQLite 3.43.0 or newer is available. If unsupported, use `content=''` without `contentless_delete=1`; M2 does not delete/reindex existing rows.

### G0.2 — performance and storage gate

At 100,000 passages, measure:
- worst-case query latency: up to eight clauses, phrases included, K=100;
- process RSS;
- passage insertion latency;
- database + FTS index size;
- FTS index bytes / corpus text bytes ratio.

Provisional pass budgets:
- query latency < 500 ms;
- RSS < 200 MB;
- insertion < 10 ms per passage;
- database + index < 500 MB.

“Comfortably” means every metric is at or below 50% of its budget. If any metric exceeds 50% at 100k, do not proceed to 1M until the cause is understood. Flag an index/text ratio above 0.75 in the G0 report.

Proceed to 1M passages only if 100k passes comfortably and storage is available.

### G0.3 — real corpus quality

- Index at least 100 real pages.
- Test MATCH queries:
  - `wasi`
  - `"component model"`
  - `component-model`
  - `wasm32-wasi`
  - `preview1`
- Verify that hyphen/underscore/dot behavior is appropriate.
- Manually inspect extracted passages from five selected pages.
- Confirm no navigation/script/style/comment pollution, no unexpected head metadata passages, and sensible paragraph/block boundaries.
- Include at least one real WASI specification paragraph, not only synthetic text.

### G0.4 — contentless index integrity

Verify insert, MATCH, and deletion semantics for the installed SQLite build. Run `db_corpus_integrity_check()` from tests. Confirm that a rebuild from authoritative `passage.text` reproduces the index.

## 11.3 M2 acceptance

M2 is complete when:
- `msearch add URL` fetches one safe HTTP(S) URL under limits;
- duplicate canonical URLs are successful no-ops;
- redirects obey same-host and same-scheme policy;
- unsafe/private/loopback/link-local/ULA targets are rejected;
- HTML and JSON/JSON-LD extraction follows the rules;
- unsupported media types produce page rows with zero passages;
- passages satisfy normalization, length, dedup, and ordinal rules;
- FTS5 indexes passage text and zero-passage pages are not indexed;
- native retrieval returns deterministic top-K candidates;
- empty MATCH returns zero candidates without SQL error;
- result fields map to page/passage data correctly;
- corpus writes are transactional;
- ordinary search opens the corpus read-only;
- all prior regression tests remain green.

## 11.4 M4 acceptance

M4 tests must operationally define repeated claims by normalized sentence fingerprint. Use corpora containing:
- independent sources repeating the same assertion;
- syndicated copies from one publisher group;
- derivative pages;
- multiple scenarios;
- explicit disagreement cases.

The evidence gate defaults to at least 3 passages, 2 independent groups, and 2 scenarios. The gate must not count duplicated/syndicated copies as independent roots once relation data is available.

## 11.5 M6 anti-dup acceptance

Use a syndicated article corpus and derivative-page corpus. Measure false merges and missed duplicates. Keep relation method and confidence visible. Independent-root counting must be testable and explainable.

## 11.6 Regression and release policy

Every milestone retains prior acceptance tests. Schema changes require migration tests. Golden HTTP fixtures should be used for fetch/extraction behavior. Tests must cover malformed input, empty corpus, zero-passage pages, redirect rejection, byte/time limits, cancellation, corruption, and deterministic ranking.
