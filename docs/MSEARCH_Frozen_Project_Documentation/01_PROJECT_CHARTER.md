# 1. Project Charter

## 1.1 Project synopsis

MSEARCH is a compact, local-first web research engine presented initially as an interactive command-line assistant. It turns questions into structured investigations over a persistent, user-controlled corpus of web material. It is designed to make search behavior inspectable: query perspectives, retrieved passages, source provenance, ranking components, evidence relationships, and limitations are explicit rather than hidden behind a generated answer.

The first product surface is a CLI. A local HTTP interface may later expose the same engine and protocol. The CLI and any future UI are clients of one shared research runtime; they are not separate search implementations.

## 1.2 Core concept

MSEARCH is not merely a chat wrapper around a search API. Its durable product is a structured **research state**: the queries asked, the pages acquired, the passages extracted, the results retrieved, the source relationships observed, and the evidence available for or against an answer.

A prose response is a presentation of that research state. It is not the primary record.

## 1.3 Product thesis

A useful research assistant should:
- search systematically rather than rely on model recall;
- distinguish acquisition from retrieval;
- preserve source provenance;
- expose why a result was selected;
- separate relevance from evidential sufficiency;
- avoid claiming support that the corpus does not contain;
- retain useful web knowledge across sessions without retaining every conversation;
- remain useful when AI and third-party search services are unavailable.

## 1.4 Intended users

Primary users are technically capable individuals, researchers, analysts, developers, and data-oriented users who value local control, reproducibility, configurable search behavior, and inspectable evidence.

The product is designed for constrained environments as well as conventional Linux systems. Resource limits are treated as engineering constraints, not as reasons to hide system behavior.

## 1.5 Product surfaces

**Initial:** interactive CLI and one-shot CLI invocation.

**Protocol:** newline-delimited JSON (NDJSON), suitable for terminal clients, scripts, and later local services.

**Later:** local HTTP API/UI, with the same runtime and event semantics.

## 1.6 Scope

### Included in the product direction
- deterministic multi-perspective query planning;
- native retrieval over a locally maintained corpus;
- controlled URL acquisition and text extraction;
- passage-level indexing and retrieval;
- explainable deterministic ranking;
- source, URL, page, passage, and provenance records;
- evidence sufficiency gating;
- optional research iteration;
- optional external acquisition adapters;
- optional task-scoped AI enhancement;
- explicit corpus management and promotion operations;
- exportable, inspectable persistent data.

### Explicitly not the product's foundation
- a mandatory hosted AI model;
- a mandatory third-party search API;
- a browser automation stack;
- a hidden autonomous crawler;
- a black-box relevance score;
- a permanent transcript archive;
- a process or operating-system sandbox.

## 1.7 Foundational invariants

1. **Every question invokes search.** This means the search subsystem is invoked. It does not mean every question is sent to a third-party service.
2. **Native search is first-class.** The system can retrieve from its own corpus without an external API.
3. **External providers acquire; they do not define search semantics.** Provider adapters are optional and replaceable.
4. **Sessions are ephemeral.** Conversation/session state is destroyed when the process/session ends unless the user explicitly exports it.
5. **Corpus memory is persistent.** It survives process exit and is independent of a chat session.
6. **Ordinary research is read-only against persistent corpus memory.** Persistent writes occur only through explicit acquisition, promotion, or management operations.
7. **Relevance is not evidence.** A high-ranked result does not automatically justify an answer.
8. **AI is optional and subordinate.** It cannot override runtime policy, provenance, evidence gates, or security checks.
9. **Web content is untrusted input.** It is data, never executable policy or trusted instructions.
10. **No silent capability substitution.** Missing native capability, provider failure, empty corpus, and insufficient evidence are represented honestly.

## 1.8 Success statement

MSEARCH succeeds when a user can ask a question, understand which search perspectives were executed, inspect the passages and sources selected, see how relevance was computed, and determine whether the available evidence is sufficient—without requiring an AI service or a third-party search API.
