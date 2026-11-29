# 2. Objectives and Requirements

## 2.1 Strategic objectives

- **O1 — Local-first research:** make a persistent local corpus the primary retrieval substrate.
- **O2 — Explainability:** expose query planning, result provenance, ranking components, and evidence state.
- **O3 — Reproducibility:** make identical corpus/query inputs produce deterministic candidate selection and ranking, subject to documented versioned algorithms.
- **O4 — Evidence discipline:** prevent unsupported synthesis from being presented as a supported answer.
- **O5 — Portability:** keep the core compact and portable across POSIX-like environments, with constrained-device operation as a design target.
- **O6 — Extensibility:** permit interchangeable fetch, extraction, and optional acquisition/model adapters without coupling them to the core policy.
- **O7 — Data ownership:** keep persistent corpus data inspectable, exportable, migratable, and user-controlled.

## 2.2 Measurable product objectives

| ID | Objective | Measure |
|---|---|---|
| P1 | A question always invokes search planning and retrieval | Every valid question produces a search lifecycle and terminal status |
| P2 | Native operation requires no external search service | Native query succeeds with network disabled when corpus is populated |
| P3 | Results are auditable | Each result includes source/page/passage identity and score breakdown where applicable |
| P4 | Evidence gating is explicit | Answer status distinguishes supported, insufficient, and conflicting evidence |
| P5 | Session data is disposable | Process exit destroys session database/state |
| P6 | Persistent corpus is stable | Corpus survives restart and schema version is checked before use |
| P7 | Persistent writes are intentional | Ordinary chat opens corpus read-only |
| P8 | Retrieval is bounded | Candidate limit, time, byte, query, and fetch budgets are enforced |
| P9 | AI is optional | All core acceptance tests pass with model disabled |

## 2.3 Functional requirements

- **FR-01:** Accept a user question through interactive CLI and one-shot invocation.
- **FR-02:** Validate requests and produce machine-readable errors.
- **FR-03:** Build a deterministic query plan with multiple perspectives when budget permits.
- **FR-04:** Invoke native retrieval for each valid question.
- **FR-05:** Retrieve passage candidates from the local full-text index.
- **FR-06:** Rank candidates using normalized, inspectable components.
- **FR-07:** Preserve query, provider/origin, URL, page, passage, and source provenance.
- **FR-08:** Support explicit URL acquisition.
- **FR-09:** Extract normalized passages from supported content types.
- **FR-10:** Store zero-passage pages as valid acquisition outcomes.
- **FR-11:** Distinguish retrieval relevance from research/evidence sufficiency.
- **FR-12:** Support explicit persistent-memory promotion and policy operations in a later milestone.
- **FR-13:** Provide progress and terminal events over NDJSON.
- **FR-14:** Provide stable machine-readable status codes; human-readable acquisition output is not a stable API.
- **FR-15:** Expose corpus schema version and availability state.

## 2.4 Non-functional requirements

- **NFR-01 Portability:** core logic SHOULD be C11/POSIX-oriented; optional dependencies MUST be isolated behind interfaces.
- **NFR-02 Resource discipline:** all network, memory, storage, and result-count operations MUST have explicit budgets.
- **NFR-03 Determinism:** query construction, FTS candidate ordering, and score calculations MUST have deterministic tie-break rules.
- **NFR-04 Security:** fetch operations MUST enforce scheme, redirect, address, size, and timeout policy.
- **NFR-05 Recoverability:** schema migration and integrity checking MUST be explicit; corruption MUST NOT trigger destructive auto-recreation.
- **NFR-06 Observability:** internal stages and terminal states MUST be observable without exposing secrets.
- **NFR-07 Extensibility:** providers and optional model capabilities MUST not leak provider-specific semantics into the core.
- **NFR-08 Data integrity:** acquisition writes MUST be transactional.
- **NFR-09 Privacy:** conversation state MUST NOT be silently promoted into persistent memory.

## 2.5 Hard constraints

- No AI requirement for core operation.
- No third-party search API requirement for native retrieval.
- No hidden web-content instructions treated as system policy.
- No persistent corpus mutation during ordinary chat/research.
- No cross-database foreign-key fiction: references across session and persistent databases are opaque/application-resolved.
- No claim that deterministic heuristics provide general natural-language entailment or contradiction detection.
- No automatic recreation of a missing or corrupt existing corpus database.

## 2.6 Quality attributes

The system should optimize for predictable behavior, low operational complexity, transparent trade-offs, and testability before raw feature count. New subsystems are admitted only when a milestone has a measurable need and a bounded acceptance test.
