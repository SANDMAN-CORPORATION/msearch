# Meta Seer (`msearch`) — Repository Audit and Upgrade Brief

**Audit date:** 6 December 2026  
**Repository:** https://github.com/SANDMAN-CORPORATION/msearch  
**Branch:** `main`  
**Audited HEAD:** `5e4d8b6c3dd1ee4796cf463cd68176c534ea8652`  
**Project:** Meta Seer / `msearch`, C11, SQLite, libcurl, local-first crawler and research engine

## 1. Executive assessment

**Verdict: promising architecture, but not release-ready at this commit.** The recent M9–M12 work is directionally important: the project now has per-entry crawl scope, durable frontier leases, manual redirect handling, source snapshots, claim extraction, a capability dispatch layer, and an OpenAI-compatible HTTP adapter. Several earlier defects have been addressed.

However, the current public `main` has release-blocking CI failures and multiple runtime correctness defects. Two user-visible HTTP features are particularly affected: the default `/crawl` route does not enqueue a valid host scope, and the JSON field parser cannot reliably read fields after the first top-level property. The freshness implementation also fails to update an existing page after it changes, undermining recrawl and snapshot history. The new evidence evaluator is still a lexical/negation heuristic and can mislabel weakly related passages as supporting or contradictory evidence.

**Recommended posture:** pause feature expansion. Stabilize CI, acquisition, frontier/job semantics, HTTP parsing, and evidence correctness first. Then extend the agent protocol and human research experience on top of those dependable primitives.

### What is working architecturally

- Local-first corpus ownership and native FTS5 retrieval are the right center of gravity.
- Search, acquisition, ranking, evidence, and presentation are reasonably separable.
- The project has a C API/event model as well as CLI, HTTP, and optional model integration.
- The latest work correctly moves toward explicit URL redirect validation, persistent frontier leases, scoped acquisition, and source/page provenance.
- The application does not require an LLM to function. That is a useful long-term constraint for privacy, portability, cost, and agent interoperability.

## 2. Audit scope and limitations

This was a source-level audit of the published default branch, including the README, build configuration, CI workflow, database migration code, crawler/frontier, fetch/SSRF, HTTP server, agent/capability layer, evidence evaluator, retrieval, deduplication, extraction, and selected tests. I also inspected the GitHub Actions logs for the current HEAD.

**Verified:** current remote CI is failing.  
**Not performed:** I did not clone and compile the repository in a separate local environment, run a live crawl, perform a live penetration test, fuzz the HTTP/parser surfaces, or benchmark a large corpus. Findings below distinguish direct source/CI evidence from risks requiring dynamic validation.

Current CI run: https://github.com/SANDMAN-CORPORATION/msearch/actions/runs/47680444024

Pinned source locations at the audited HEAD:
- [URL/domain handling](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/url.c)
- [HTTP server and JSON parsing](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/server/http.c)
- [Crawler and worker pool](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/core/crawl.c)
- [Fetch transport and redirect policy](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/fetch/transport.c)
- [Database and migrations](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/db.c)
- [Evidence evaluator](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/evidence/gate.c)
- [Deduplication](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/src/core/dedup.c)
- [HTTP regression test](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/tests/test_http.c)
- [Migration regression test](https://github.com/SANDMAN-CORPORATION/msearch/blob/5e4d8b6c3dd1ee4796cf463cd68176c534ea8652/tests/test_migrate.c)

## 3. Findings — ordered by priority

### P0 — release blockers

#### F-01. Linux build fails when libpsl is present

**Location:** `src/url.c`, `url_registrable_domain()`  
**Evidence:** the CI build reports an incompatible first argument and too few arguments to `psl_registrable_domain()` at `src/url.c:119`.

The source calls `psl_registrable_domain(host)` but the installed libpsl header expects the context and hostname arguments. The normal `build-test` job therefore stops during compilation. Because the job fails at `make`, its test step is skipped.

**Required correction:** call the supported libpsl API using the built-in PSL context (or a deliberately initialized context), and keep the no-libpsl fallback as a separately tested build configuration.

**Acceptance:** clean build succeeds with `HAVE_LIBPSL` enabled and disabled; domain tests pass in both configurations.

#### F-02. The sanitizer test target no longer compiles

**Location:** `tests/test_migrate.c`, `include/db.h`, `src/db.c`  
**Evidence:** the sanitizer job builds the program, then fails compiling `tests/test_migrate.c` because it invokes the old four-argument `frontier_pop_batch()` and four-argument `frontier_set_state()`. The current API requires scope/value output arrays, owner, and updated arguments. The migration test still expects schema version 8 while the current schema version is 11.

This means the sanitizer job has not executed the regression suite. Updating only the function signatures is insufficient: the migration test must validate the new schema, scope metadata, leases, and owner-guarded transitions.

**Required correction:** update migration fixtures and tests for schema v11. Add explicit v4/v8-to-v11 migration coverage, including a partially initialized legacy database. Keep the tests independent of assumptions about implementation-only SQL layout.

**Acceptance:** both CI jobs get past compilation; all tests execute under ASAN/UBSAN and normal build.

### P1 — high-impact runtime and correctness defects

#### F-03. Default HTTP `POST /crawl` enqueues an unusable scope

**Location:** `src/server/http.c`, `handle_crawl_post()`; `src/core/crawl.c`, `in_scope_entry()`

The handler enqueues the seed with:

```c
frontier_enqueue_scoped(db, url, 0, 1000000.0, scope, NULL);
```

The default scope is `host`, but the crawler's host-scope check requires a non-empty `scope_value` and compares it with the candidate host. Because the handler stores an empty value, the worker marks the seed out of scope. The `domain` scope has the same problem. The route can return `202 Accepted` even though its background worker will skip the requested seed.

**Required correction:** validate and canonicalize the URL before enqueueing; derive the canonical host or registrable domain; persist that value in `scope_value`; reject unsupported scope names. Treat `external` as an explicit opt-in.

**Acceptance:** end-to-end tests POST a host-scope seed and a domain-scope seed, then prove the requested URL is fetched and the expected child URLs are admitted/rejected.

#### F-04. HTTP JSON field traversal stops before later properties

**Location:** `src/server/http.c`, `jget()` and `json_last_user()`; `third_party/jsmn/jsmn.c`; `tests/test_http.c`

The bundled parser's object token `size` represents the number of object key/value pairs, not the index of the final token. The current `jget()` sets `end = 1 + toks[0].size` and uses that as a token-index boundary. For an ordinary object such as:

```json
{"url":"https://example.com","depth":3}
```

it reads the first property but stops before the second. The existing `test_http.c` explicitly expects `jget(..., "depth", ...)` to work, so this test should fail once the CI compile blockers are fixed.

`json_last_user()` repeats the same traversal assumption. A typical OpenAI request puts `model` before `messages`; the adapter can therefore fail to locate the user message. It also copies the raw JSON string contents without decoding escaped quotes, backslashes, or Unicode escapes.

**Required correction:** create one shared, recursive token traversal/JSON utility. It must distinguish object pair counts from token boundaries, recursively skip nested values, verify token types, and decode JSON strings correctly. Avoid duplicating JSON parsing logic in the protocol and HTTP server.

**Acceptance:** tests cover arbitrary top-level key order, nested objects/arrays, escaped strings, Unicode escapes, empty content, malformed/truncated JSON, duplicate keys, and the standard OpenAI message ordering.

#### F-05. Recrawl does not update existing canonical URLs

**Location:** `src/db.c`, `db_acquire_page()`; `src/core/crawl.c`, `process_url()`

`db_acquire_page()` treats an existing canonical entry URL as a successful no-op and returns `1` before updating the existing page. The crawler calls this same function for a fetched recrawl. When the page has changed, the new fetch is therefore not applied to the stored title, body, passages, FTS rows, validators, or content hash. The new snapshot/claim extraction calls occur only after a newly inserted page ID is returned, so changed content for an existing URL does not produce a new page snapshot either.

This makes the advertised freshness/recrawl capability materially incomplete: conditional 304 responses can be recognized, but a changed 200 response for an already-known URL is discarded.

**Required correction:** separate `insert_new_page()` from `apply_page_revision()` (or make acquisition explicitly version-aware). On changed content, create an immutable page snapshot and a new extracted passage/claim revision, update the current-page pointer/FTS atomically, and preserve prior snapshots for audit/reproducibility. Identical content should remain a no-op apart from freshness metadata.

**Acceptance:** tests cover initial insert, identical 200 recrawl, changed 200 recrawl, 304 recrawl, extraction-version change, historical snapshot retrieval, and rollback after a failed revision transaction.

#### F-06. Redirect DNS pinning is incorrect for non-default ports

**Location:** `src/fetch/transport.c`, `resolve_and_pin()`

The resolver builds its `CURLOPT_RESOLVE` key using hard-coded port `80` or `443` based only on scheme. A URL such as `https://host.example:8443/` uses port 8443, so the resolve entry does not match the actual connection. libcurl can then perform its own DNS resolution instead of using the validated/pinned IP. This weakens the SSRF protection for custom-port URLs.

**Required correction:** parse the effective port from the URL, normalize the default port, and use that exact port in the resolve entry. Test IPv4 and IPv6 formatting as well.

Additional SSRF hardening required in the same change:
- Reject URL userinfo (`user:password@host`) before fetch.
- Preserve the original scheme and reject HTTPS-to-HTTP downgrade redirects unless there is a documented reason to allow them.
- Use one resolver result for both policy validation and pinning; do not validate one DNS answer then resolve again for the connection.
- Expand address classification beyond the current partial private/loopback/link-local checks. Include IPv4-mapped IPv6 and non-global/reserved ranges; prefer an explicit globally-routable-unicast policy.
- Make DNS resolution cancellable/bounded, or clearly include resolver timeout limitations in the fetch contract.

**Acceptance:** local adversarial test server proves a non-default-port hostname never escapes the pinned address; tests cover mixed public/private DNS answers, mapped IPv6, URL userinfo, redirect downgrade, private targets, and custom ports.

#### F-07. Host politeness is not coordinated across processes

**Location:** `src/core/crawl.c`, `host_acquire()` / `host_release()`; `src/db.c`, `host_state_get()` / `host_state_set()`

The process-local mutex protects worker threads inside one crawler process, but it does not coordinate multiple crawler processes. The host-state read/modify/write sequence is not an atomic database reservation. Two separate processes can both observe `in_flight=0` and both reserve the same host, violating the documented one-in-flight-per-host intent.

**Required correction:** implement an atomic SQL reservation (transaction/conditional update) with a per-host owner/lease and expiry. Host request timing and in-flight state should be recoverable after a process crash without resetting a live peer's slot.

**Acceptance:** a multi-process test launches two independent crawler processes against one fixture host and proves the maximum concurrent requests for that host remains one and the configured delay is respected.

#### F-08. Crawler time and byte budgets are soft, not strict

**Location:** `src/core/crawl.c`, `worker_main()` / `process_url()`; `src/fetch/transport.c`

The shared worker checks elapsed time and total bytes before claiming another URL. However:
- An active fetch uses the normal per-request timeout (up to 15 seconds) rather than the remaining run-time budget.
- Multiple workers can all claim work while `total_bytes` is still below the budget, then each fetch up to `raw_max`; the final total can overshoot the configured byte budget substantially.
- DNS, robots fetches, and retry waits are not consistently charged against the same run deadline.

**Required correction:** reserve byte budget atomically before starting a fetch, pass the remaining byte allowance into the transport, and stop the current transfer at the remaining allowance. Compute one absolute monotonic deadline for the run and derive every fetch/robots/retry timeout from it. Document any non-interruptible resolver behavior.

**Acceptance:** concurrency tests prove aggregate decompressed bytes do not exceed the configured cap, and a slow fixture proves total run time stays within a defined tolerance of the deadline.

#### F-09. Thread creation failure can join the wrong pthread IDs

**Location:** `src/core/crawl.c`, `run_pool()`

The code increments `started` for each successful `pthread_create()`, but then joins `th[0]` through `th[started-1]`. If creation fails at a middle index and a later creation succeeds, the array is sparse; the code can join an uninitialized/failed entry and omit a successfully created thread.

**Required correction:** maintain a compact list of successfully created thread IDs or track the exact successful indices; join each successful thread exactly once. Add a test seam for simulated thread-creation failures.

#### F-10. Cancellation while waiting for a host slot can still issue a request

**Location:** `src/core/crawl.c`, `host_acquire()` and `process_url()`

`host_acquire()` returns `void`. If cancellation is observed while a worker is waiting for a host slot, the function unlocks and returns, but `process_url()` continues into `fetch_url_cond()` and then calls `host_release()`. That means a cancelled worker can still send a request without having acquired the host slot, and the release path can decrement a slot owned by another worker/process.

**Required correction:** make `host_acquire()` return an explicit acquired/cancelled/error result. Only fetch and release when the slot was successfully acquired. Make cancellation stop retry sleeps and network operations promptly.

#### F-11. Long-running crawl jobs can be marked interrupted while still alive

**Location:** `src/db.c`, `crawl_run_mark_interrupted()`; `src/core/crawl.c`, `crawl_setup()`

Startup recovery marks any `crawl_run` with status `running` and `started_at < now - 300` as interrupted. It does not check a worker heartbeat, live owner lease, or frontier lease. A second crawler process starting while a legitimate run has lasted more than five minutes can mark that live run interrupted.

**Required correction:** add a heartbeat/lease timestamp to `crawl_run` and only mark a run interrupted after its worker lease expires. Reuse the same owner identity and expiry semantics as frontier claims.

#### F-12. Windows HTTP background jobs acknowledge work they never execute

**Location:** `src/server/http.c`, `handle_crawl_post()` and `handle_scrape_post()`

The worker-spawn code is enclosed in `#ifndef _WIN32`. On Windows, the handlers enqueue/promote work and return `202 Accepted`, but do not call a synchronous drain or start a Windows worker. This conflicts with the README's MinGW/MSYS portability claim and the HTTP API's non-blocking-job claim.

**Required correction:** either implement a Windows worker process/thread, or make the handler explicitly run the work synchronously on Windows and document that behavior. Check fork/create-process failure and never return `202` unless the job has actually been accepted by a durable scheduler.

#### F-13. Evidence sufficiency can be falsely asserted

**Location:** `src/evidence/gate.c`, `src/evidence/claims.c`, `src/agent.c`; schema in `src/db.c`

The v11 evidence layer is a useful first persistence step, but its current evaluator is not yet a reliable evidence engine:

- A sentence is considered supporting if it contains any query token. This is lexical overlap, not support/entailment.
- A sentence is considered contradictory if it contains any simple negation cue (`not`, `no`, `never`, etc.) anywhere. This ignores scope and grammar; for example, “not only … but also” can be marked contradictory.
- Query overlap uses substring matching rather than token boundaries (`art` can match `partial`).
- The evaluator scans an unordered first 500 claim rows, considers at most 128 matching items, and does not rank them by query relevance or freshness.
- `evidence_evaluate()` does not apply scenario diversity, even though the README advertises a two-scenario gate.
- Transient claims collected during `investigate` lose their source provenance: `evidence_claim_t` contains text/IDs but no host, URL, publisher, ownership, or snapshot. They are evaluated with an empty independence key.
- `snapshot_id` is set to zero by the evaluator. The current evaluator does not use the evidence relationship table or source citation table to establish claim lineage/independence.
- The `claim` schema stores extracted sentences per page/passage; this is not yet a globally resolved claim cluster with reliable typed support/contradiction relations.
- `agent.c` can emit overall `status:"answered"` while `answer` is null and `answer_status` is `unavailable`. This is internally inconsistent: evidence sufficiency is not the same as an answer having been generated.

**Required correction:** treat the current evaluator as a provisional lexical evidence heuristic. Do not expose its result as a definitive “answered” state. Add a distinct status such as `evidence_sufficient` or `research_complete_with_evidence`, and reserve `answered` for an actual answer object with cited evidence. Preserve provenance for every claim and passage. Apply query-ranked retrieval before evidence evaluation. Model support, contradiction, qualification, duplicate/syndicated lineage, and source independence as explicit, explainable relations. If semantic entailment is not available, say `unclassified` rather than guessing.

**Acceptance:** a labelled evaluation corpus includes positive support, unrelated lexical overlap, explicit contradiction, double negation, “not only”, quoted claims, syndicated copies, multiple scenarios, and stale-vs-current documents. Publish precision/recall and false-positive counts for the deterministic gate. A false positive must never silently become an answered result.

#### F-14. Database initialization and migration failures are swallowed

**Location:** `src/db.c`, `db_memory_init()` and `db_corpus_open_rw()`

The current initialization path calls the FTS setup and `db_migrate()` but does not consistently propagate their return codes. `db_corpus_open_rw()` also ignores the return value of `db_migrate()` and can return a database handle after migration failure. A partially initialized or incompatible database can then fail later with opaque “no such table/column” errors or incomplete FTS state.

**Required correction:** make every required schema/FTS/migration step checked and fail closed with a structured error containing the SQLite code and migration step. Add an explicit `open_existing` vs `create_new` boundary so an unexpected path or damaged corpus is not silently treated as a fresh corpus.

**Acceptance:** corrupt database, failed migration, FTS creation failure, read-only filesystem, and missing-corpus cases each produce deterministic non-zero outcomes and never report successful initialization.

### P2 — important quality, data integrity, and scalability upgrades

#### F-15. SimHash duplicate filtering ignores the active collection

**Location:** `src/core/dedup.c`, `dedup_check()`

The SimHash lookup filters only by host and scans up to 200 stored page hashes; it does not filter by the active collection. The MinHash candidate path does check collection membership. This makes the two duplicate paths inconsistent and can cause content in one named dataset to suppress ingestion into another dataset.

**Required correction:** define whether dedup is corpus-global or collection-scoped. Match the documented policy consistently across SimHash and MinHash and test two collections with identical pages.

#### F-16. Boilerplate comparison truncates passages to 512 bytes

**Location:** `src/core/dedup.c`, `dedup_strip_boilerplate()`

Passage rows are copied into `char text[512]` even though the extraction schema permits up to 2,000 characters. Passages longer than 511 bytes are truncated before the equality check, so long repeated boilerplate is generally missed rather than recognized. The newer implementation is non-destructive (it flags the passage), which is an improvement, but missed boilerplate can still waste retrieval slots and reduce ranking quality.

**Required correction:** compare full text using SQLite values or dynamically allocated buffers. Add long-prefix collision tests.

#### F-17. Robots policy and crawl politeness are not fully represented

**Location:** `src/fetch/robots.c`, `src/core/crawl.c`; README

The robots parser now documents a tested subset, which is better than silently claiming full compliance. However, it explicitly does not implement `Crawl-delay`, while the README says per-host politeness includes “robots + Crawl-delay”. Also, robots cache and host politeness are keyed only by host, not scheme/effective port; services on different ports can share the same cached robots policy and have the wrong `/robots.txt` endpoint selected.

**Required correction:** either implement the advertised directive with documented units/precedence or remove the claim. Decide and document whether crawler origin identity includes scheme and port; key robots policy and rate limiting accordingly.

#### F-18. Native host filtering still happens after the candidate limit

**Location:** `src/search_native.c`, `native_execute()`

Collection and boilerplate restrictions were correctly moved into the FTS candidate CTE. However, include/exclude host filters are still applied after the CTE's `LIMIT` (100 or 1,000). A highly restrictive host filter can spend the candidate window on disallowed hosts and miss valid matches beyond the window.

**Required correction:** push host restrictions into candidate selection by joining source/domain before LIMIT, or use a measured strategy that continues paging until the requested number of allowed candidates or an explicit budget is reached.

#### F-19. HTTP framing/output still needs hardening

**Location:** `src/server/http.c`, `read_request()`, `send_json()`, `http_emit()`

The new reader is bounded and handles Content-Length, which fixes the previous one-read assumption. It does not implement chunked transfer encoding or explicitly reject `Transfer-Encoding`; it also does not robustly reject duplicate/conflicting Content-Length values. Response writes use a single `write()` call, which is not guaranteed to transmit the full buffer. The server is serial and has only a POSIX receive timeout.

**Required correction:** either implement strict HTTP/1.1 framing or reject unsupported transfer encodings and ambiguous headers; add a `write_all()` loop and send timeout. Keep request body limits and slow-client limits explicit.

#### F-20. Agent capability operations need job identity and security boundaries

**Location:** `src/agent_cap.c`, `include/agent_cap.h`

The capability layer is a good start, but `MS_CAP_CRAWL` runs synchronously, and `MS_CAP_JOB_STATUS` reports global frontier counts rather than a specific job the caller started. There is no durable job ID, idempotency key, per-job cancellation/status, or policy scope object. `MS_CAP_EXPLANATION` currently calls rank mode rather than providing a distinct explanation operation. `MS_CAP_EXPORT` writes to the caller-supplied filesystem path without a constrained export root.

**Required correction:** introduce a persisted `job` entity (`job_id`, operation, input, policy, budget, status, owner, timestamps, result/error) and make crawl/discover/scrape asynchronous capabilities return a job handle. Add status, cancel, resume, and get-result operations by job ID. Restrict export paths to an explicit user-selected output root and add an overwrite policy.

## 4. Earlier findings that appear fixed in the latest code

These should not be re-filed as new bugs without rechecking the current commit:

- Redirects are no longer automatically followed and post-validated; the current fetcher manually walks redirect hops and validates before the next request.
- The previous HTTP one-read parser was replaced with bounded Content-Length framing.
- The previous unescaped JSON interpolation in crawl/scrape responses now uses escaping.
- The previous empty-scope frontier drain problem was partly addressed by storing scope/value on frontier entries. It remains broken specifically in the HTTP `/crawl` handler because that handler does not store the value.
- The previous persisted-monotonic-clock issue was addressed by wall-clock host timestamps.
- Robots cache freshness now has a 24-hour check.
- Relative link resolution was added and the crawler calls `url_resolve()`.
- The compaction blob lifetime issue was addressed by copying SQLite-owned bytes before finalizing the statement.
- Short-document MinHash no longer leaves an all-`0xffffffff` signature.
- Boilerplate is now flagged rather than physically deleting passages.
- Collection and boilerplate filters moved inside the native FTS candidate CTE.
- The main command no longer calls `curl_global_cleanup()` before entering the HTTP server.

## 5. Product and architecture direction

Keep Meta Seer centered on a **local-first research engine**, not a chatbot. Humans, scripts, and autonomous agents should be different clients of the same durable capabilities.

### Proposed platform layers

1. **Acquisition plane** — URL validation, fetch, redirect policy, robots policy, rate limits, discovery, crawling, connectors, and durable jobs.
2. **Corpus plane** — immutable source snapshots, normalized documents, passages, extraction versions, content hashes, collections, and FTS indexes.
3. **Knowledge/evidence plane** — sentence candidates, globally resolved claims, typed relations, source lineage, publisher ownership, citation lineage, scenarios, dates, and evidence records.
4. **Retrieval plane** — exact identifier search, lexical FTS/BM25, metadata filters, source diversity, optional semantic retrieval/reranking, and reproducible ranking explanations.
5. **Agent capability plane** — typed operations, schemas, budgets, policies, idempotency, job IDs, events, cancellation, and structured errors.
6. **Human workspace** — search, source inspector, evidence graph, crawl/job monitor, collections, annotations, history, and report builder.

### Upgrades that create real future value

- **Reproducible research sessions:** persist query plan, corpus revision, selected passages, ranking version, policy version, and output references. A report should be rerunnable against the same evidence snapshot.
- **Temporal knowledge:** keep page revisions and claim observations over time. Separate “current best-known value” from “what the corpus said on a prior date”.
- **Source lineage:** record publisher, owner, syndication/original URL, citations, derivatives, and source families; use these relations when estimating independence.
- **Agent-safe job orchestration:** every operation has a job ID, budgets, allowlist, cancellation, resumability, and an inspectable event log.
- **Human feedback:** save relevance judgments, annotations, source trust overrides, and correction history without silently changing deterministic baseline scores.
- **Data export as a first-class interface:** stable JSONL/NDJSON schemas, CSV, Markdown, BibTeX, GraphML, and eventually Parquet via an optional external tool.
- **Optional semantic retrieval:** keep it a plugin/provider after lexical baseline and benchmark corpus are stable. Do not require embeddings or a remote model for core search.
- **Resource profiles:** define lightweight defaults for Android/Termux and larger profiles for desktop/server. All concurrency, body sizes, indexing, and model use should be explicit and configurable.

## 6. Suggested implementation sequence

### Milestone A — restore trustworthy green builds

- Fix libpsl API use and add with/without-libpsl CI jobs.
- Update `test_migrate.c` for schema v11 and owner/scope-aware frontier functions.
- Run all normal and sanitizer tests; fix all new failures instead of skipping or weakening tests.
- Add a release gate: no release tag while either CI job is red.

### Milestone B — repair HTTP and background job correctness

- Fix shared JSON token traversal and JSON string decoding.
- Fix `/crawl` scope-value derivation and validate input URL/scope/budgets.
- Make `/scrape`/`/crawl` acknowledge only after a durable job has been accepted.
- Add Windows behavior or explicitly disable async endpoints there.
- Implement write-all, strict Content-Length handling, reject unsupported chunked requests, and test slow clients.
- Add end-to-end tests for `/crawl`, `/scrape`, `/v1/models`, and `/v1/chat/completions`.

### Milestone C — secure and bounded acquisition

- Correct custom-port DNS pinning, original-scheme redirect checks, userinfo rejection, and global-address classification.
- Make hostname resolution cancellation/time bounded.
- Enforce cross-process per-origin concurrency and politeness atomically.
- Fix thread tracking/join logic.
- Enforce aggregate byte/time budgets with reservations and transport-level remaining allowance.
- Replace five-minute run age with live run heartbeat/lease recovery.

### Milestone D — trustworthy corpus versioning

- Implement changed-page revision commits, immutable snapshots, extraction versions, passage revision identity, and atomic FTS rebuild/update.
- Preserve old content and provenance; distinguish unchanged 200, changed 200, 304, failure, and unsupported content.
- Make every migration checked and transactional; fail closed on partial migration/corruption.

### Milestone E — evidence correctness

- Reframe raw extracted sentences as `claim_candidates` until they are normalized/classified.
- Preserve exact passage ID, page snapshot ID, URL, source, publisher/owner, scenario, date, and extraction version through every step.
- Add stable query-ranked evidence retrieval; no unordered first-500 scan.
- Separate lexical overlap, support, contradiction, qualification, and unknown/unclassified states.
- Implement source lineage and scenario independence before counting independent support.
- Add labelled benchmark corpora and report false-positive/false-negative rates.
- Change `answered` to mean an actual answer object exists; otherwise report evidence status only.

### Milestone F — complete agent and human interfaces

- Formalize capability input/output schemas and protocol versioning.
- Persist jobs; add job-specific status, cancel, resume, idempotency, and result retrieval.
- Make `explanation` return a real structured explanation (ranking factors, filters, source-diversity decisions, evidence links).
- Add export sandboxing and explicit read/write capability permissions.
- Add MCP/agent-framework adapter as an integration layer; keep core independent of any one protocol.
- Build an evidence inspector and research workspace only after the evidence API stabilizes.

## 7. Handover brief for your planner

Use the following as the planner's task:

> **Project:** Meta Seer (`msearch`) — local-first C11 research and web-acquisition engine.  
> **Baseline:** `main` at `5e4d8b6c3dd1ee4796cf463cd68176c534ea8652`.  
> **Objective:** turn the current feature-rich but insufficiently verified codebase into a dependable engine for humans and autonomous agents. Do not expand feature scope until correctness gates pass.
>
> **Planning rules:**
> 1. Create an issue for every finding F-01 through F-19. Mark P0/P1/P2 as in the audit.
> 2. Build a dependency graph. CI repair is the first gate; HTTP/parser correctness and data revision behavior precede feature development.
> 3. Split work into small reviewable PRs: build/tests; JSON/HTTP; HTTP crawl scope; revision/snapshots; fetch/SSRF; crawler concurrency/budgets; DB migration handling; evidence semantics; job/capability contract.
> 4. Every task must state the exact files/modules, regression tests, acceptance conditions, migration impact, and compatibility risks.
> 5. Preserve core constraints: C11, SQLite, libcurl, local-first, offline-capable, no mandatory LLM, optional heavyweight capabilities, portable POSIX-first code with explicit Windows behavior.
> 6. Do not make the evidence layer claim semantic certainty it cannot establish. Prefer `unknown` to an unsupported support/contradiction assertion.
> 7. Do not mark a task complete because it compiles. Completion requires targeted regression tests, full `make test`, sanitizer pass, and updated docs.
>
> **First deliverable:** a sequenced implementation plan for Milestones A–F, a test matrix, and a risk register. No code changes until that plan is reviewed.

## 8. Handover prompt for the coding AI agent

```text
You are the senior C11 systems engineer working on SANDMAN-CORPORATION/msearch (Meta Seer).

Baseline commit: 5e4d8b6c3dd1ee4796cf463cd68176c534ea8652.
Read the current source and tests before editing. Work only on the issue assigned by the planner.
Do not perform broad rewrites, invent APIs, silently change public behavior, or add mandatory third-party services.
Preserve C11, SQLite, libcurl, local-first/offline operation, and optional AI.

Required engineering discipline:
- Reproduce the defect with a focused failing test first.
- Keep changes minimal and module-local.
- Check all allocation, SQLite, curl, socket, thread, and migration return values.
- Use one shared JSON parser/traversal implementation; do not add ad-hoc substring parsers.
- Treat URL acquisition as untrusted input. Validate every redirect hop, scheme, host, port, and resolved address before connecting.
- Preserve exact provenance and immutable revisions. Never overwrite historic evidence without a snapshot.
- Keep relevance, authority, independence, support, contradiction, and answer generation distinct.
- Never return "answered" unless a concrete answer with evidence references exists.
- Add migration tests whenever schema changes. Do not edit old fixtures merely to hide a failure.
- Do not weaken/skip tests to achieve green CI.

For each issue, deliver:
1. Root cause and reproduction.
2. Minimal implementation change.
3. Regression tests, including failure paths.
4. Resource/security implications.
5. Migration and backward-compatibility notes.
6. Exact commands and results for clean build, full test suite, and ASAN/UBSAN suite.
7. Files changed and any remaining known limitations.

Do not start the next issue until the current issue passes its acceptance criteria.
```

## 9. Final recommendation

The project has a strong foundation and a meaningful direction. Its next leap should not be “more AI” or a larger feature list. It should be **trustworthy acquisition, durable versioned knowledge, correct evidence provenance, and a stable agent capability contract**.

The best immediate sequence is: **fix CI → fix HTTP JSON and `/crawl` → fix recrawl revisions → harden fetch and crawler scheduling → rework evidence semantics → formalize jobs/capabilities**. Once those pass, Meta Seer can credibly grow into a reusable local research substrate for humans, programs, and agents.
