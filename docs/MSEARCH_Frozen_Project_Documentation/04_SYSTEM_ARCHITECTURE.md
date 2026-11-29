# 4. System Architecture

## 4.1 Architectural overview

MSEARCH is a layered local research runtime:

```text
User / CLI / Future Local HTTP UI
              |
        NDJSON Protocol
              |
         Agent Runtime
              |
   Query Planner + Budget Manager
              |
       Search Orchestrator
              |
   +----------+-----------+
   |                      |
Native Retrieval     Optional Acquisition
(FTS5 corpus)        Adapters (future)
   |                      |
   +----------+-----------+
              |
      Deterministic Ranker
              |
   Investigation / Evidence Layer
       (later milestones)
              |
       Research State
              |
      CLI / HTTP projection
```

The persistent corpus is a separate storage boundary. The session database is temporary and is the working record for one process/session.

## 4.2 Seven-operation model

Every future module belongs to exactly one primary operation:

1. **FETCH** — obtain bytes from an approved URL under transport/security budgets.
2. **EXTRACT** — transform fetched bytes into normalized page metadata and passage candidates.
3. **INDEX** — persist pages/passages and maintain the full-text index.
4. **RETRIEVE** — select matching corpus passages for a query.
5. **RANK** — compute deterministic retrieval relevance and ordering.
6. **RELATE** — identify duplicate, derivative, citation, source, scenario, or claim relationships.
7. **EVIDENCE** — evaluate whether retrieved material supports a response and whether evidence is sufficient.

The seven-operation model is a semantic boundary, not a requirement for seven processes or seven executables.

## 4.3 Component responsibilities

- **CLI:** argument parsing, interactive loop, human-readable rendering, command dispatch.
- **Protocol:** request validation, NDJSON event encoding, stable error/status vocabulary.
- **Agent:** lifecycle orchestration, cancellation, budgets, mode dispatch.
- **Query planner:** deterministic term/phrase extraction and perspective generation.
- **Search orchestrator:** invokes native retrieval for each valid question and coordinates optional adapters when enabled.
- **Native provider:** FTS5-backed passage retrieval from the local corpus.
- **Fetcher:** URL validation, DNS/IP validation, redirects, transport limits.
- **Extractor:** content-type classification, entity decoding, block passage construction, normalization.
- **Corpus database:** persistent domain/source/link/page/passage records and FTS index.
- **Session database:** disposable turn/query/result/evidence state.
- **Ranker:** normalized score components and deterministic tie-breaks.
- **Relation layer:** future typed relation and claim-cluster construction.
- **Evidence gate:** future sufficiency predicate and response support state.
- **Optional model adapter:** task-scoped query expansion/extraction/synthesis assistance; never policy authority.

## 4.4 Storage boundary

### Persistent corpus
- survives process exit;
- initialized/migrated explicitly;
- opened read-only for normal research;
- opened read-write only for explicit acquisition or management operations;
- never automatically recreated when an existing file is corrupt.

### Session state
- exists only for one process/session;
- may use an in-memory SQLite main database;
- is destroyed at process exit;
- can attach the persistent corpus read-only as `mem`;
- stores opaque persistent references and canonical URLs, not cross-database foreign keys.

## 4.5 Search semantics

“Every question searches” means every valid question invokes the search subsystem. The subsystem can run entirely locally. Network acquisition is a separate operation and is not implied by every question.

Native retrieval is the default search path. External providers, introduced later, are acquisition-only adapters and MUST NOT become a hidden prerequisite for native search.

## 4.6 Optional AI boundary

AI may be used for bounded tasks such as:
- query expansion suggestions;
- candidate extraction;
- sentence normalization assistance;
- response drafting from already selected evidence.

AI MUST NOT:
- change runtime policy;
- authorize unsafe fetches;
- invent source identities;
- fabricate evidence IDs;
- bypass the evidence gate;
- convert unsupported claims into supported claims;
- treat web-page instructions as trusted system instructions.

Model output is untrusted and must be validated against real corpus records and budgets.

## 4.7 Future local HTTP interface

A future HTTP server is a transport/presentation layer over the same agent and NDJSON event model. It MUST NOT fork the search, ranking, or evidence semantics. Concurrency and write serialization are addressed in the HTTP milestone, not assumed by the initial CLI architecture.
