# MSEARCH — Frozen Project Documentation

**Document set:** MSEARCH project baseline  
**Status:** Planned and frozen  
**Baseline:** Product and architecture specification, independent of any prior implementation  
**Version:** 1.0  
**Date:** 29 November 2026

> **Implementation status (2026-12).** This set is the frozen *planning baseline*. The
> shipped implementation has since evolved; where they differ, the current behavior is
> documented in the top-level docs (README, `docs/USER_GUIDE.md`, `docs/HTTP_API.md`,
> `docs/DATA_SCIENCE.md`). Key deltas vs. this baseline:
> - **Crawler-first auto-pipeline** (seed → frontier → fetch → own FTS index → query);
>   a URL crawls itself and topic queries auto-seed on an empty corpus.
> - **Single real query** per search — the multiple deterministic perspectives
>   (base/definition/implementation/research) were removed as noise.
> - **Named collections** (schema v7), `msearch profile`, bulk `ingest`, and `ds`
>   connectors were added.
> - The `no such table: page` query-path defect was fixed (native search now
>   schema-qualifies the ATTACHed corpus and scopes by active collection).

## Purpose

This package is the canonical planning baseline for MSEARCH. It defines what the system is, why it exists, how it behaves, its architecture, data model, security boundaries, workflows, milestones, and acceptance criteria. It does not assume an existing repository, codebase, database, provider account, or deployment.

## Document map

| File | Authority / purpose |
|---|---|
| `01_PROJECT_CHARTER.md` | Project synopsis, concept, scope, principles, non-goals |
| `02_OBJECTIVES_AND_REQUIREMENTS.md` | Goals, measurable objectives, requirements, invariants |
| `03_PRODUCT_AND_USER_EXPERIENCE.md` | User model, modes, CLI experience, output behavior |
| `04_SYSTEM_ARCHITECTURE.md` | Components, seven-operation model, boundaries, lifecycle |
| `05_FUNCTIONAL_SPECIFICATION.md` | Normative behavior and operation contracts |
| `06_DATA_AND_STORAGE_SPECIFICATION.md` | Persistent corpus, session state, schemas, migrations |
| `07_SEARCH_RANKING_AND_EVIDENCE.md` | Query planning, retrieval, ranking, claims, evidence gate |
| `08_FETCH_EXTRACTION_AND_SECURITY.md` | URL handling, transport, SSRF, extraction rules |
| `09_PROTOCOL_AND_CLI_SPECIFICATION.md` | NDJSON protocol, events, commands, exit behavior |
| `10_WORKFLOWS_AND_STATE_MACHINES.md` | End-to-end workflows and failure paths |
| `11_MILESTONES_AND_ACCEPTANCE.md` | Frozen roadmap, gates, tests, definition of done |
| `12_CANONICAL_FILE_TREE.md` | Implementation-independent repository organization |
| `13_GLOSSARY_AND_DECISION_REGISTER.md` | Terms, frozen decisions, explicit deferred items |

## Normative language

The terms **MUST**, **MUST NOT**, **SHOULD**, **SHOULD NOT**, and **MAY** are used as requirement terms. A MUST-level requirement is part of the frozen baseline. A deferred capability is not part of the current milestone merely because its future boundary is described here.

## Precedence

1. Project invariants and security requirements.
2. Architecture and data lifecycle.
3. Functional and protocol specifications.
4. Milestone-specific acceptance criteria.
5. File tree and implementation notes.

A later implementation may choose different internal algorithms or source files, but it MUST preserve observable behavior, data semantics, security boundaries, and compatibility requirements in this package. Any change to a frozen decision requires a documented revision rather than an undocumented implementation divergence.

## Baseline summary

MSEARCH is a local-first, CLI-first research and web-evidence system. A user submits a question; the system invokes its search subsystem, plans multiple deterministic perspectives, searches its local corpus, retrieves passages, ranks them, and reports results with provenance and evidence state. The corpus is persistent; the conversational session is disposable. External discovery providers are optional acquisition adapters, not a requirement for native search. AI is optional and task-scoped. The system MUST be able to operate without an AI service and without an external search API.
