# 12. Canonical File Tree

This is a logical repository organization, not a claim about any existing checkout. Source files may be grouped differently if module ownership and test boundaries remain equivalent.

```text
msearch/
├── README.md
├── LICENSE
├── CHANGELOG.md
├── Makefile
├── config/
│   ├── defaults.conf
│   └── stopwords.txt
├── docs/
│   ├── 00_MASTER_INDEX.md
│   ├── 01_PROJECT_CHARTER.md
│   ├── 02_OBJECTIVES_AND_REQUIREMENTS.md
│   ├── 03_PRODUCT_AND_USER_EXPERIENCE.md
│   ├── 04_SYSTEM_ARCHITECTURE.md
│   ├── 05_FUNCTIONAL_SPECIFICATION.md
│   ├── 06_DATA_AND_STORAGE_SPECIFICATION.md
│   ├── 07_SEARCH_RANKING_AND_EVIDENCE.md
│   ├── 08_FETCH_EXTRACTION_AND_SECURITY.md
│   ├── 09_PROTOCOL_AND_CLI_SPECIFICATION.md
│   ├── 10_WORKFLOWS_AND_STATE_MACHINES.md
│   ├── 11_MILESTONES_AND_ACCEPTANCE.md
│   ├── 12_CANONICAL_FILE_TREE.md
│   └── 13_GLOSSARY_AND_DECISION_REGISTER.md
├── include/
│   ├── agent.h
│   ├── protocol.h
│   ├── cli.h
│   ├── query.h
│   ├── search.h
│   ├── search_provider.h
│   ├── rank.h
│   ├── fetch.h
│   ├── extract.h
│   ├── corpus.h
│   ├── session.h
│   ├── evidence.h
│   ├── relation.h
│   ├── budget.h
│   └── error.h
├── src/
│   ├── main.c
│   ├── agent/
│   │   ├── agent.c
│   │   ├── lifecycle.c
│   │   ├── budget.c
│   │   └── cancel.c
│   ├── cli/
│   │   ├── cli.c
│   │   ├── commands.c
│   │   └── render.c
│   ├── protocol/
│   │   ├── decode.c
│   │   ├── encode.c
│   │   └── events.c
│   ├── query/
│   │   ├── tokenize.c
│   │   ├── planner.c
│   │   └── perspectives.c
│   ├── search/
│   │   ├── orchestrator.c
│   │   ├── native_provider.c
│   │   └── candidate.c
│   ├── rank/
│   │   ├── rank.c
│   │   ├── components.c
│   │   └── diversity.c
│   ├── fetch/
│   │   ├── url.c
│   │   ├── ssrf.c
│   │   ├── transport.c
│   │   └── redirects.c
│   ├── extract/
│   │   ├── classify.c
│   │   ├── html.c
│   │   ├── json.c
│   │   ├── entities.c
│   │   ├── normalize.c
│   │   └── passages.c
│   ├── storage/
│   │   ├── sqlite.c
│   │   ├── corpus.c
│   │   ├── session.c
│   │   ├── schema.c
│   │   ├── migrations.c
│   │   └── integrity.c
│   ├── evidence/
│   │   ├── claims.c
│   │   ├── evidence.c
│   │   └── gate.c
│   ├── relation/
│   │   ├── fingerprints.c
│   │   ├── duplicates.c
│   │   └── roots.c
│   └── model/
│       ├── provider.c
│       └── task_policy.c
├── migrations/
│   ├── corpus/
│   └── session/
├── third_party/
│   └── json_parser/
├── tests/
│   ├── unit/
│   ├── integration/
│   ├── protocol/
│   ├── corpus/
│   ├── fetch/
│   ├── extraction/
│   ├── ranking/
│   ├── evidence/
│   ├── fixtures/
│   │   ├── html/
│   │   ├── json/
│   │   └── http/
│   └── golden/
├── tools/
│   ├── g0_capability_test.sh
│   ├── corpus_benchmark.sh
│   └── corpus_inspect.sh
└── build/
```

## Ownership rules

- `query/` does not fetch or access SQLite.
- `fetch/` does not extract or persist.
- `extract/` transforms bytes into normalized metadata/passages; it does not decide whether content is authoritative.
- `storage/` owns SQL and transactions.
- `search/native_provider.c` owns FTS query execution and row mapping, not relevance policy.
- `rank/` owns score computation, not candidate acquisition.
- `evidence/` owns support predicates, not retrieval ranking.
- `relation/` owns duplicate/derivative/independence relationships.
- `model/` is optional and cannot become a dependency of the core.
- `cli/` is presentation and command routing, not business logic.
