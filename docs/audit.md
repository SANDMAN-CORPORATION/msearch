# **Meta Seer (**`msearch`**) — preliminary software audit**

Public repository accessible

Security review required

**Repository:** [SANDMAN-CORPORATION/msearch](https://github.com/SANDMAN-CORPORATION/msearch?utm_source=chatgpt.com)\
**Branch reviewed:** `main`\
**Audit baseline:** December 6, 2026

My first impression: this is becoming a considerably more interesting project than a conventional metasearch CLI.

The strongest architectural idea is that Meta Seer treats the web as an acquisition layer and its own local corpus as the durable research substrate. Search, crawling, storage, retrieval, ranking, deduplication, and evidence evaluation can operate as distinct capabilities. That is a good foundation for both humans and autonomous agents.

However, the project has also expanded considerably. Its crawler, background workers, HTTP interface, data connectors, and source registry introduce risks that deserve attention before building additional capabilities.

## **1. Initial findings: issues worth addressing**

I have already identified several implementation problems in the HTTP and network-fetching paths.

**A. Redirect-based SSRF exposure**

High priority

In `src/fetch/transport.c`, libcurl follows redirects automatically. The implementation checks the effective destination and validates its host *after* the transfer.

That means an unsafe redirect destination could already have received a request before the rejection occurs. The original hostname's connection pin does not automatically protect requests to a different redirect hostname.

**Recommendation:** disable automatic redirect following and implement an explicit redirect loop. Validate every hop, resolve and pin every destination, and enforce scheme, host, address, and redirect-count policies before connecting.

**B. HTTP request parsing**

High priority

`src/server/http.c` reads each request once into an 8 KB buffer. It does not implement a proper HTTP body-reading state machine or robust JSON parsing.

This creates problems with partial requests, larger bodies, chunked transfer encoding, and malformed JSON. The current field extraction also uses simple string searches, which can mistake nested or unrelated JSON fields for the requested fields.

**Recommendation:** introduce bounded HTTP framing and a real JSON parser, with explicit request-size, body-size, and field-type validation.

**C. JSON response escaping**

High priority

The crawl and scrape handlers interpolate user-controlled strings into JSON using `snprintf()` without JSON string escaping.

A URL or query containing quotation marks, backslashes, or control characters can produce an invalid response or alter its JSON structure.

**Recommendation:** centralize JSON serialization. Never construct JSON responses by directly interpolating untrusted strings.

**D. Robots.txt interpretation**

Needs correction

`src/fetch/robots.c` currently ignores the supplied user-agent and parses a simplified set of Allow/Disallow rules.

It does not implement the full robots grouping and matching behavior. This means its result can differ from the rules applicable to the crawler.

**Recommendation:** implement a documented, tested subset with explicit unsupported-rule behavior, or use a mature parser. Never silently represent a simplified interpretation as complete robots compliance.

These are code-level observations, not hypothetical feature suggestions. The redirect problem is particularly important because the software fetches URLs supplied by users, discovered links, and potentially automated agents.

## **2. Crawler and persistent frontier**

I found a more fundamental problem in the crawler execution path.

**E. Frontier draining can skip everything**

Critical correctness issue

`crawl_drain()` calls `crawl_setup()` without a seed. However, the setup function only initializes the permitted host and domain when a seed is supplied.

The worker then calls `in_scope()` for every pending URL. With the default `host` scope and an empty permitted host, ordinary URLs fail the scope check and are marked `skipped`.

This affects the shared draining path used by:

- `msearch scrape` and frontier resumption;
- the background worker;
- HTTP crawl and scrape background processes;
- due recrawl processing.

**Recommendation:** separate seeded crawling from frontier draining. A drain operation should consume already-approved frontier entries using their persisted scope/run metadata, rather than requiring an absent seed.

This is a high-priority issue because it undermines several advertised workflows.

**F. Crawl page limits are not enforced**

High priority

`crawl_cfg_t.max_pages` is configured, but `worker_main()` continuously pops pending entries until the frontier is empty or cancellation occurs. There is no corresponding limit check in that loop.

The configured page limit therefore does not reliably bound the crawler's work.

**Recommendation:** enforce a shared, atomic run budget before claiming each frontier item. Include queued and in-flight work in the budget.

**G. Cross-process frontier coordination**

High priority

`frontier_pop_batch()` selects pending rows and updates their state without wrapping the claim operation in one transaction.

Additionally, `crawl_setup()` resets all active frontier entries to pending whenever a crawler starts. A second process can therefore interfere with an already-running crawler.

**Recommendation:** implement atomic frontier claims, lease ownership, expiry, and a run/worker identifier. Do not reset another live worker's active jobs.

**H. Domain-scope fallback**

Scope isolation

The fallback `registrable_domain()` implementation in `crawl.c` and `discover.c` has a suffix-selection error.

For example, without libpsl, it can reduce `example.com` to `com`. Different registrable domains could consequently be treated as the same domain.

**Recommendation:** use a correct public-suffix implementation or fail closed when domain-level scope cannot be established. Add tests for `.com`, `.co.in`, `.co.uk`, subdomains, and unknown suffixes.

### **Another important crawler issue**

Host politeness timestamps are calculated with `CLOCK_MONOTONIC` in `crawl.c`, but persisted in SQLite and reused by later processes.

Monotonic-clock values are only meaningful within the same system boot. Following a reboot, an old persisted timestamp may cause unnecessarily long delays. Use wall-clock timestamps for persisted scheduling and monotonic clocks for elapsed-time measurement.

The robots cache also stores `fetched_at` but does not check its age before reusing an entry. This means changed robots policies can remain cached indefinitely.

These issues suggest that the crawler needs a proper lifecycle and scheduling model, rather than more independent background-process launches.

## **3. Corpus integrity and extraction**

There are two additional defects here that I would prioritize alongside the crawler issues.

**I. Raw-body compaction uses an invalid pointer**

High priority

In [`src/core/dedup.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/core/dedup.c?utm_source=chatgpt.com), `compact_raw_body()` obtains a pointer using `sqlite3_column_blob()`, finalizes the SQLite statement, and subsequently reads and potentially compresses the pointed-to data.

SQLite owns that memory. Its lifetime does not extend beyond finalization of the statement.

This creates a memory-safety defect in a function used during corpus ingestion and compaction.

**Fix:** copy the blob into owned memory before finalizing the statement, or complete compression while the statement remains valid.

**J. MinHash produces identical signatures for short documents**

High priority

In the same file, MinHash uses five-word shingles:

```
int k = 5;
```

Its signature is initialized entirely to `0xffffffff`. When a document contains between one and four tokens, no shingles are generated, but the function still returns a successful 64-element signature.

Consequently, unrelated short documents receive identical MinHash signatures. The similarity comparison can treat them as duplicates.

This is especially concerning for short technical definitions, titles, documentation headings, and concise statements.

The existing `test_dedup.c` does test a four-word signature for determinism, but does not test whether two unrelated short documents produce different signatures.

**Fix:** explicitly handle short documents, using a different shingling strategy or disabling MinHash comparison when there are insufficient tokens.

**K. Boilerplate elimination is destructive**

Data integrity

`dedup_strip_boilerplate()` deletes repeated passages from the passage table and FTS index when they appear across multiple pages.

Repeated content is not necessarily useless content. A repeated legal provision, technical definition, policy statement, or scientific statement might be important evidence.

**Recommendation:** retain the passage and attach a boilerplate classification or reduced retrieval weight. Do not destroy potentially useful evidence simply because it is repeated.

### **Extraction and link discovery**

Two other areas need improvement:

**Link extraction:** [`src/extract/links.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/extract/links.c?utm_source=chatgpt.com) currently accepts absolute HTTP links and links beginning with `/`. It misses ordinary relative links such as `about`, `./documentation`, and `../articles`.

This reduces the crawler's ability to discover the actual structure of websites.

The solution should be proper relative-URL resolution against the fetched page's final URL, rather than increasingly complicated string handling.

**Unicode extraction:** [`src/extract/extract.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/extract/extract.c?utm_source=chatgpt.com) replaces numeric HTML character references above ASCII with `?`. This damages extracted content in non-English languages and technical documents containing Unicode symbols.

For a research system intended to handle diverse sources, UTF-8 preservation should be a basic corpus invariant.

## **4. The agent and research capabilities need a clearer contract**

This is arguably the most important architectural discussion for the future of Meta Seer.

Your project already has the beginnings of an agent-facing interface:

- `agent_run()` as a library entry point.
- An event-based execution model.
- A versioned NDJSON protocol.
- Search, investigate, and research modes.
- Explainable ranking components.
- A local persistent corpus.

That is a promising foundation. But the current semantics need work.

### **Research mode is not yet a genuine evidence engine**

In [`src/agent.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/agent.c?utm_source=chatgpt.com), the research implementation currently derives claim fingerprints from titles or URLs.

It counts distinct hosts as groups and scenarios, and uses the number of selected search results as its passage count.

The evidence gate itself is a simple threshold:

```
passages >= 3 && groups >= 2 && scenarios >= 2
```

This is not sufficient to establish independent evidence.

Consider this example:

- Three search results.
- Two different hosts.
- All three results repeat the same unsupported assertion.
- No actual supporting passages have been evaluated.

The current research gate can still classify the research as sufficient.

Similarly, investigate mode counts extracted passages without establishing that they support the user's question.

There is another important semantic issue: the final event can report `"status":"answered"` while the actual `"answer"` is `null`.

That is not necessarily a problem if Meta Seer is intentionally an evidence-acquisition engine rather than an answer generator. But the protocol should distinguish:

- Search completed.
- Evidence collected.
- Evidence sufficient.
- Evidence contradictory.
- Answer generated.
- Answer unavailable.

These should not be interchangeable statuses.

### **What I would build instead**

I would introduce a first-class evidence model.

**Proposed knowledge structure**

**Source**

Original URL, publisher, ownership, source metadata

**Document snapshot**

Fetched version, timestamp, content hash, extraction version

**Passages**

Stable passage IDs, original text, position and context

**Claims and evidence relationships**

Supports · contradicts · qualifies · supersedes · duplicates

**Research result**

Evidence sufficiency, disagreement, provenance and citations

The crucial distinction is between a source and an assertion.

Two websites repeating the same press release are not necessarily two independent confirmations. A publisher's ownership, citation relationships, source lineage, and original publication should influence independence assessment.

I would also preserve the original passage and link every extracted claim to the exact passage supporting or contradicting it.

This creates a foundation for several useful future capabilities:

- Detecting contradictions between sources.
- Tracking how claims change over time.
- Identifying outdated information.
- Comparing competing explanations.
- Producing reproducible research reports.
- Giving an autonomous agent verifiable evidence rather than just search snippets.

An LLM could optionally assist with extracting and classifying claims, but the evidence records, relationships, provenance, and evaluation rules should remain independently inspectable.

## **5. The HTTP interface and agent integration are not fully aligned**

There is a documentation-versus-implementation discrepancy worth correcting.

[`docs/AI_INTEGRATION.md`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/docs/AI_INTEGRATION.md?utm_source=chatgpt.com) describes an OpenAI-compatible tool shim at:

```
http://127.0.0.1:8765/v1
```

But the current [`src/server/http.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/server/http.c?utm_source=chatgpt.com) implements NDJSON search and crawl-related routes. It does not implement the OpenAI Chat Completions request and response contract at `/v1/chat/completions`.

The documented Python example therefore does not match the visible server implementation.

There is also a lifecycle issue: `main.c` calls `curl_global_cleanup()` before entering `http_serve()`, even though the server's investigate and crawling operations subsequently depend on libcurl. The lifecycle should be corrected, with cleanup occurring after the server has stopped.

### **My recommendation for agent integration**

Do not make an OpenAI-compatible endpoint the foundation of the entire project.

Instead, establish a stable, protocol-independent capability interface.

For example:

| Capability  | Agent operation                                |
| ----------- | ---------------------------------------------- |
| Discovery   | Find potential sources                         |
| Search      | Search the local corpus and external providers |
| Fetch       | Acquire a document                             |
| Crawl       | Start a bounded acquisition job                |
| Job status  | Inspect progress and failures                  |
| Retrieval   | Retrieve relevant passages                     |
| Evidence    | Inspect supporting and contradicting evidence  |
| Explanation | Explain ranking and evidence decisions         |
| Export      | Export research and source records             |

These operations should have typed inputs, typed outputs, stable IDs, explicit resource limits, cancellation, and structured error codes.

The existing `agent_run()` and event protocol give you a reasonable place to start.

Later, different adapters can expose the same capabilities to ordinary programs, AI agents, automation systems, and other research tools.

## **6. Search and retrieval opportunities**

There are also two issues in [`src/search_native.c`](https://github.com/SANDMAN-CORPORATION/msearch/blob/main/src/search_native.c?utm_source=chatgpt.com) worth addressing.

First, the FTS5 tokenizer treats `_`, `-`, and `.` as token characters, while `build_match()` splits queries on non-alphanumeric characters.

For technical searches, this can make identifiers such as `wasi.preview1` or `component-model` difficult to retrieve consistently.

The query normalization and indexing tokenization should share one vocabulary contract.

Second, the active collection filter is applied after the FTS candidate CTE has already limited its results. That can produce incomplete results for a collection even when matching passages exist outside the initial global candidate window.

Move the collection restriction into candidate selection before applying the limit.

### **Where search can evolve**

I would preserve the current deterministic scoring model as the baseline.

Then introduce independently measurable improvements:

- Field-aware ranking: title, heading, body, URL, metadata.
- BM25 and phrase-aware ranking.
- Freshness and publication-time handling.
- Better technical identifier handling.
- Language-aware retrieval.
- Domain and publisher diversity.
- Optional local embeddings or reranking.
- Relevance feedback from users.
- Ranking explanations that identify precisely why a result was selected.

A useful principle: never make a more sophisticated ranking model automatically a more trustworthy model. Relevance, authority, independence, and evidence quality should remain separate concepts.

## **7. What I think Meta Seer should ultimately become**

I would avoid positioning this as another AI search chatbot.

The more interesting direction is a **local-first research and knowledge infrastructure that both humans and autonomous agents can use**.

Its central value should be the ability to acquire, organize, retrieve, inspect, verify, and export information independently of any one model or user interface.

Four design priorities follow from this.

**First: persistent knowledge, not disposable search results.**

A search should be able to contribute to a durable corpus. Sources should have version histories. Research should be reproducible. Acquired content should have provenance.

**Second: evidence, not just relevance.**

Finding something relevant is different from establishing that it supports a claim. Keep these operations separate.

**Third: capabilities, not one giant agent.**

The crawler, retrieval engine, evidence system, and storage layer should be independently usable. A human interface or an autonomous agent should be a client of these capabilities.

**Fourth: bounded autonomy.**

Agents should be able to request discovery, acquisition, and research, but every operation should carry explicit limits: permitted domains, byte budgets, time budgets, concurrency, cancellation, and policy constraints.

This also makes future multi-agent and organization-wide deployments much easier to design.

## **8. Recommended development roadmap**

I would organize the next stages as follows.

**M9 — Reliability and security**

First priority

Fix the broken frontier drain, compaction pointer lifetime, short-text deduplication, redirect SSRF, HTTP parsing, response escaping, and page-budget enforcement.

Add regression tests before expanding the feature set.

**M10 — Crawler and acquisition infrastructure**

Introduce durable job leases, atomic frontier claims, worker ownership, retry scheduling, robots cache expiry, proper link resolution, and bounded crawl runs.

A crawler should survive process termination and device restarts without losing track of its work.

**M11 — Evidence and knowledge architecture**

Establish persistent source snapshots, passage identities, claim records, evidence relationships, source independence, contradictions, and temporal provenance.

This is where Meta Seer becomes meaningfully different from a metasearch engine.

**M12 — Agent capability interface**

Formalize the agent API and NDJSON event contract. Implement reliable search, fetch, crawl, retrieval, evidence-inspection and export operations.

Add an OpenAI-compatible adapter or an MCP adapter as an integration layer, rather than making either one responsible for core functionality.

**M13 — Human research workspace**

Build a proper evidence inspector, research projects, source comparison, crawl monitoring, annotations, reproducible reports, and citation-aware exports.

A useful human experience should be more than a terminal that prints ranked URLs.

**M14 — Advanced retrieval**

Introduce optional semantic retrieval, hybrid search, reranking, temporal analysis, and personalized retrieval profiles, backed by actual benchmark results.

## **9. Testing and audit limitations**

The repository contains a meaningful collection of C tests, including tests for the database, agents, extraction, native retrieval, crawler frontier, collections, and deduplication.

However, I did not execute the build or test suite during this review. I performed a static source audit of the published `main` branch, including the README, architecture documentation, implementation, and selected tests. I also did not perform a live penetration test.

I did not find a GitHub Actions workflow in the published branch tree.

I recommend establishing automated checks for:

- Normal and sanitizer builds.
- Frontier draining and maximum-page enforcement.
- Multiple concurrent crawler processes.
- SSRF and redirect adversarial cases.
- Malformed HTTP and JSON inputs.
- Extraction fixtures covering Unicode and relative URLs.
- Deduplication with short and long documents.
- Research-gate false-positive and false-negative cases.

These tests should become part of the definition of a completed milestone, not an optional final check.

## **My overall assessment**

# **Promising foundation. Significant stabilization needed.**

Meta Seer has a worthwhile architectural direction and a useful separation between deterministic search, local corpus storage, acquisition, and optional model assistance.

Its biggest present weakness is not a lack of features. It is that some of the newer capabilities have not yet acquired sufficiently strong correctness, lifecycle, and evidence guarantees.

I would not expand the AI layer yet. I would first make the crawler, storage, security boundaries, and evidence semantics dependable.

One architectural decision is especially important for our next discussion:

**Should Meta Seer be designed primarily as a personal research application with agent capabilities, or as a general-purpose local research engine that provides equal capabilities to human interfaces, agents, and external applications?**

My recommendation is the second. The engine should be the product's center, with the CLI, TUI, HTTP interface, and future agent integrations acting as different clients.

That direction also gives us a reason to preserve the compact native C11/SQLite foundation and make resource-intensive capabilities optional rather than mandatory.&#x20;

The next useful step is to turn M9 into a precise, test-driven stabilization specification, while simultaneously establishing the longer-term source, passage, claim, and evidence model.

---

## Implementation status (2026-12-06)

All near-term milestones from this audit are implemented and verified (schema v11; 53 C sources compile clean; `make test` is the Linux/Termux gate).

**M9 — Reliability & Security: complete.** Redirect SSRF (explicit per-hop validation, same-host policy, redirect cap); bounded HTTP framing + jsmn body parsing + JSON response escaping; documented/tested robots subset (UA groups, longest match, `*`/`$`); frontier drain preserves per-entry scope; page/time/byte budgets enforced; atomic frontier claim; shared fail-closed `registrable_domain`; compaction use-after-free fixed (blob copied before finalize); MinHash short-document signatures; non-destructive boilerplate flag; persisted wall-clock host state; robots-cache 24h TTL; relative link resolution (`url_resolve`); UTF-8 numeric entities preserved; collection+boilerplate filter applied before `LIMIT`; `curl_global_cleanup()` moved after `http_serve()`. CI workflow added (build/test + sanitizer).

**M10 — Crawler & acquisition infrastructure: complete.** Durable leases (`frontier.owner`/`lease_until`) with renewal and owner-guarded transitions; per-process worker identity; atomic claims; stale-only crash recovery (expired leases, interrupted runs, stale in-flight); retry scheduling with exponential backoff + attempt cap; clean-shutdown lease release.

**M11 — Evidence & knowledge architecture: complete (deterministic core).** `page_snapshot`, `claim` (linked to exact passage), `evidence` (supports/contradicts/qualifies/supersedes/duplicates), `source_citation`, source lineage columns; deterministic claim extraction (crawl-time, persisted + transient for live research pages); independence grouping (ownership/registrable domain); stance + contradiction; `evidence_evaluate` with provenance. Optional LLM stance deferred to M12.

**M12 — Agent capability interface: complete.** Additive status vocabulary (`search_status`/`evidence_status`/`answer_status`); typed protocol-independent capability layer (`agent_cap_invoke`: search/investigate/research/fetch/crawl/job_status/retrieval/evidence/explanation/export) with stable IDs, limits, cancellation, structured errors; OpenAI-compatible `/v1/chat/completions` + `/v1/models` adapter as an integration layer (core stays protocol-independent).

**Deferred (future milestones, not in this pass):**
- **M13** — human research workspace (evidence inspector, projects, source comparison, annotations, reproducible reports).
- **M14** — advanced retrieval (field-aware/BM25 tuning, language-aware, optional embeddings/reranking, relevance feedback) and the FTS tokenizer/query vocabulary contract alignment. Baseline deterministic rank components and FTS `bm25` already exist.

**Audit limitation note:** the original review was a static source audit; the items above were each implemented with regression tests and verified by build/syntax checks, with full `make test` on the Linux/Termux release gate.