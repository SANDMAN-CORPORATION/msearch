msearch M0 Specification

Status: Frozen implementation specification
Target: Termux / C11 / POSIX
Purpose: Establish the smallest executable vertical slice of the web-search agent before network retrieval and deep research are added.

---

1. M0 objective

M0 proves the runtime contract without depending on a real web-search service.

It must demonstrate:

CLI input
   ↓
request object
   ↓
session state
   ↓
deterministic query planning
   ↓
stub search provider
   ↓
deterministic ranking
   ↓
NDJSON progress
   ↓
final response

M0 does not implement real HTTP search, page fetching, HTML extraction, evidence analysis, persistent memory mutation, AI, or deep research.

Those are later milestones.

The M0 executable is nevertheless the real agent core, not a throwaway prototype.

---

2. M0 hard invariants

I01 — No AI dependency

The runtime must work with:

AI = disabled

and no model provider loaded.

I02 — Every user turn is a search request

A normal chat turn cannot bypass search.

Even:

> what is WASI?

becomes a web-search operation.

I03 — Query planning produces structured queries

A user sentence is never sent directly to a provider as the only representation.

The runtime creates a query plan containing:

original input
normalized terms
phrases
perspectives
provider queries

I04 — Search provider is replaceable

The agent core does not know whether results came from:

Brave
SearXNG
another provider
stub

I05 — Ranking is deterministic

Identical:

request
context
provider results
memory state

must produce the same ranking.

I06 — Session state is disposable

M0 uses:

SQLite :memory:

for active conversation/research state.

No conversation is persisted when the process exits.

SQLite supports an in-memory database for this kind of connection-local state.

I07 — Persistent memory is a separate database

memory.db

contains web-source memory only.

I08 — No cross-database foreign keys

Session references to persistent memory are opaque IDs resolved by canonical URL/application code.

SQLite foreign-key enforcement does not cross attached database schemas.

I09 — No automatic memory writes

M0 never promotes session state into persistent memory.

I10 — CLI and future HTTP share the same request model

CLI is a transport/frontend, not part of the search engine.

I11 — Unsupported behavior is explicit

An unavailable capability produces an explicit status/error rather than silently degrading into a different behavior.

---

3. M0 process model

One process:

msearch

One active conversation:

stdin → agent → stdout

One session database:

SQLite :memory:

One persistent-memory connection:

memory.db

opened read-only during M0.

The process handles one request at a time.

No worker threads.

No daemon.

No HTTP server.

No async framework.

No browser.

No model runtime.

---

4. M0 dependency boundary

Required:

C11 compiler
libc / POSIX
SQLite
libcurl

For M0 specifically, libcurl is not used for live HTTP yet; the provider is stubbed.

JSON parsing:

jsmn

should be vendored into the source tree, rather than introduced as a package/runtime dependency.

Thus the effective M0 external runtime dependency is only:

SQLite

with libcurl becoming active at M1.

The future URL normalization layer should use libcurl's URL API rather than a hand-written general URL parser. "curl_url()" and its related API are available in modern libcurl versions.

---

5. M0 directory layout

msearch/
│
├── Makefile
│
├── src/
│   ├── main.c
│   ├── agent.c
│   ├── protocol.c
│   ├── query.c
│   ├── rank.c
│   ├── db.c
│   ├── search.c
│   └── cli.c
│
├── include/
│   ├── agent.h
│   ├── protocol.h
│   ├── query.h
│   ├── rank.h
│   ├── db.h
│   ├── search_provider.h
│   └── cli.h
│
├── third_party/
│   └── jsmn/
│       ├── jsmn.c
│       └── jsmn.h
│
└── tests/
    ├── test_protocol.c
    ├── test_query.c
    ├── test_rank.c
    ├── test_db.c
    └── fixtures/

No "server/", no "http.c", no HTML UI in M0.

---

6. JSON protocol

The canonical protocol name is:

msearch/0.1

The transport is NDJSON:

one JSON object per line

A request consists of one JSON object.

Execution produces zero or more event objects.

The final event is always:

event = completed

unless the request terminates with a cancellation or unrecoverable protocol error.

---

7. Request schema

Minimal request:

{
  "protocol": "msearch/0.1",
  "type": "request",
  "request_id": "000001",
  "mode": "rank",
  "input": {
    "text": "What is the WASI component model?"
  }
}

Full M0-compatible request:

{
  "protocol": "msearch/0.1",
  "type": "request",
  "request_id": "000001",

  "mode": "rank",

  "input": {
    "text": "What is the WASI component model?"
  },

  "search": {
    "perspectives": "auto",
    "use_memory": true,
    "recrawl_memory": false,
    "origins": [],
    "scenarios": [],
    "hosts": {
      "include": [],
      "exclude": []
    }
  },

  "budget": {
    "queries": 4,
    "results_per_query": 10,
    "pages": 8,
    "depth": 0,
    "seconds": 30,
    "bytes": 4000000,
    "parallel": 4
  },

  "model": {
    "enabled": false,
    "tasks": []
  },

  "response": {
    "include_queries": true,
    "include_links": true,
    "include_scores": true,
    "include_evidence": true
  }
}

M0 recognizes all of these fields but only actively uses:

protocol
type
request_id
mode
input.text
search.perspectives
budget.queries
budget.results_per_query
model.enabled

Unsupported capabilities are not silently invoked.

---

8. M0 modes

Accepted protocol values:

rank
investigate
research

M0 implementation status:

rank        IMPLEMENTED
investigate RESERVED
research    RESERVED

Therefore:

mode = investigate

must produce:

status = capability_unavailable

rather than pretending that investigation occurred.

"research" is reserved for M4.

---

9. CLI syntax

M0's primary interface is deliberately tiny.

Start:

$ msearch

Input:

> What is the WASI component model?

Blank line:

> 

exits the chat.

The CLI may also support one-shot mode:

$ msearch "What is the WASI component model?"

The shell interface converts the text into the canonical request structure.

M0 does not need "/remember", "/forget", "/recrawl", or other policy commands yet.

Those belong to M5.

---

10. Conversation interpretation

M0 maintains turns in the session DB.

Example:

Turn 1:
What is the WASI component model?

Turn 2:
Who is developing it?

The second request is not interpreted as an isolated string.

The query planner has access to earlier turn text and can preserve obvious lexical context.

M0 deliberately uses shallow deterministic context, not semantic reasoning.

---

11. Deterministic query planner

M0 query generation:

raw text
   ↓
ASCII lowercase
   ↓
tokenize
   ↓
remove basic stopwords
   ↓
discard very short tokens except meaningful numbers/acronyms
   ↓
derive adjacent bigrams
   ↓
rank candidate terms/phrases
   ↓
generate perspectives

No embedding model.

No ontology.

No LLM.

No semantic classifier.

Unicode text is preserved, but M0 only performs ASCII case normalization. Full Unicode linguistic processing is deferred.

---

12. M0 perspectives

"perspectives = auto" produces up to four deterministic perspectives, subject to the query budget:

base
definition
implementation
research

Example:

input:
WASI component model

base:
WASI component model

definition:
WASI component model definition

implementation:
WASI component model implementation

research:
WASI component model research

This is intentionally primitive.

The purpose of M0 is proving that:

one user request
→ multiple structured searches

works.

M1 can make this substantially more sophisticated.

AI query expansion will be optional later.

---

13. Query record

Every generated query becomes a session row:

query.id
query.turn_id
query.perspective
query.query_text
query.status

Example:

1 | 1 | base           | WASI component model
2 | 1 | definition     | WASI component model definition
3 | 1 | implementation | WASI component model implementation
4 | 1 | research       | WASI component model research

This is important because the system must be able to explain:

Why did you search this?

---

14. Search-provider interface

The core provider contract is intentionally small.

typedef struct search_provider search_provider_t;

typedef struct {
    const char *text;
    const char *perspective;
    size_t max_results;
} search_request_t;

typedef struct {
    const char *url;
    const char *title;
    const char *snippet;
    int provider_rank;
    long long published_at;
} search_result_t;

typedef int (*search_result_sink_fn)(
    void *ctx,
    const search_result_t *result
);

typedef int (*search_fn)(
    search_provider_t *provider,
    const search_request_t *request,
    search_result_sink_fn sink,
    void *sink_ctx
);

typedef void (*search_destroy_fn)(
    search_provider_t *provider
);

struct search_provider {
    const char *name;
    search_fn search;
    search_destroy_fn destroy;
    void *ctx;
};

The provider returns results through a sink rather than forcing the entire result set into one giant allocation.

The agent remains provider-agnostic.

---

15. Stub provider

M0 includes:

stub

as its only provider.

Input:

WASI component model

produces deterministic fixture results.

Example:

1  https://example.test/wasi
2  https://example.test/components
3  https://research.test/wasi-components
4  https://docs.test/wasi

The exact fixture corpus belongs in:

tests/fixtures/

and must not depend on the public Internet.

This makes M0 reproducible offline.

---

16. Provider provenance

Every result records:

provider
provider_rank

not merely a global rank.

Example:

provider = stub
provider_rank = 2

M1 will retain this for each actual search provider.

A URL appearing at rank 2 from two providers is therefore two provider observations, not one anonymous ranking event.

---

17. Ranking model

M0 implements the first deterministic ranking model:

rank_score =
      0.60 lexical_fit
    + 0.20 phrase_fit
    + 0.10 authority
    + 0.10 novelty

Each component is normalized:

0.0 ≤ component ≤ 1.0

Therefore:

0.0 ≤ rank_score ≤ 1.0

No raw additive score is allowed to exceed the interval.

---

18. Component definitions

lexical_fit

Fraction of weighted query terms found in the result title/snippet.

matched weighted terms
───────────────────────
all weighted terms

phrase_fit

Top candidate bigram/phrase occurrence.

1.0 = exact phrase match
0.0 = no phrase match

authority

M0:

memory source authority

or:

0.0

when no persistent memory record exists.

Authority is never inferred from an unexplained constant.

novelty

M0 penalizes repeated URLs/results inside the same query session.

Deep near-duplicate analysis is deferred to M6.

---

19. Diversity is not another relevance component

Domain/scenario diversity must not be hidden inside the score.

The ranking system first computes:

rank_score

Then the selector applies diversity constraints.

For example:

candidate ranking:

A  .94
B  .93
C  .92
D  .91
E  .90

selection:
A
B
C
...
subject to host/source saturation policy

This prevents a single host from dominating merely because it contains many matching pages.

Full scenario diversity arrives when "source_scenario" is introduced.

---

20. Persistent memory schema — M0

"memory.db" contains:

CREATE TABLE meta (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE domain (
    id INTEGER PRIMARY KEY,
    host TEXT NOT NULL UNIQUE,
    first_seen INTEGER NOT NULL,
    last_seen INTEGER NOT NULL
);

CREATE TABLE source (
    id INTEGER PRIMARY KEY,
    domain_id INTEGER NOT NULL,

    primary_url TEXT,
    title TEXT,

    origin TEXT NOT NULL DEFAULT 'unknown'
        CHECK (origin IN ('human', 'ai', 'mixed', 'unknown')),

    authority REAL NOT NULL DEFAULT 0.0
        CHECK (authority >= 0.0 AND authority <= 1.0),

    authority_source TEXT NOT NULL DEFAULT 'computed'
        CHECK (authority_source IN ('user', 'imported', 'computed')),

    preferred INTEGER NOT NULL DEFAULT 0
        CHECK (preferred IN (0,1)),

    blocked INTEGER NOT NULL DEFAULT 0
        CHECK (blocked IN (0,1)),

    recrawl INTEGER NOT NULL DEFAULT 0
        CHECK (recrawl IN (0,1)),

    created_at INTEGER NOT NULL,
    last_seen INTEGER NOT NULL,

    FOREIGN KEY (domain_id) REFERENCES domain(id)
);

CREATE TABLE link (
    id INTEGER PRIMARY KEY,
    source_id INTEGER NOT NULL,

    canonical_url TEXT NOT NULL UNIQUE,

    first_seen INTEGER NOT NULL,
    last_seen INTEGER NOT NULL,

    FOREIGN KEY (source_id) REFERENCES source(id)
);

CREATE TABLE source_policy (
    source_id INTEGER PRIMARY KEY,

    use_for_search INTEGER NOT NULL DEFAULT 1
        CHECK (use_for_search IN (0,1)),

    use_for_crawl INTEGER NOT NULL DEFAULT 1
        CHECK (use_for_crawl IN (0,1)),

    use_for_recrawl INTEGER NOT NULL DEFAULT 0
        CHECK (use_for_recrawl IN (0,1)),

    user_weight REAL NOT NULL DEFAULT 0.0,

    FOREIGN KEY (source_id) REFERENCES source(id)
);

M0 creates this structure but performs no automatic writes.

---

21. Session schema — M0

The active session database contains only what M0 actually needs:

CREATE TABLE turn (
    id INTEGER PRIMARY KEY,
    seq INTEGER NOT NULL UNIQUE,
    role TEXT NOT NULL
        CHECK (role IN ('user', 'system')),
    content TEXT NOT NULL,
    created_at INTEGER NOT NULL
);

CREATE TABLE query (
    id INTEGER PRIMARY KEY,
    turn_id INTEGER NOT NULL,

    perspective TEXT NOT NULL,
    query_text TEXT NOT NULL,

    status TEXT NOT NULL DEFAULT 'pending'
        CHECK (status IN ('pending', 'running', 'complete', 'failed')),

    FOREIGN KEY (turn_id) REFERENCES turn(id)
);

CREATE TABLE search_result (
    id INTEGER PRIMARY KEY,

    query_id INTEGER NOT NULL,

    provider TEXT NOT NULL,
    provider_rank INTEGER,

    memory_link_id INTEGER,

    canonical_url TEXT NOT NULL,

    title TEXT,
    snippet TEXT,

    published_at INTEGER,

    rank_score REAL
        CHECK (
            rank_score IS NULL
            OR (rank_score >= 0.0 AND rank_score <= 1.0)
        ),

    accepted INTEGER NOT NULL DEFAULT 0
        CHECK (accepted IN (0,1)),

    FOREIGN KEY (query_id) REFERENCES query(id)
);

"memory_link_id" is intentionally not a foreign key.

It is resolved against:

mem.link

by:

canonical_url

when the persistent database is attached.

---

22. Database initialization

Startup:

PRAGMA foreign_keys = ON;
PRAGMA busy_timeout = 2500;

ATTACH DATABASE 'memory.db' AS mem;

The session tables remain in "main".

Persistent tables live in:

mem.*

The invariant is:

main.search_result.memory_link_id

means:

«ID observed in "mem.link" at resolution time.»

It does not mean SQLite is enforcing referential integrity across schemas.

Persistent writes, when later introduced, use their own transaction:

BEGIN IMMEDIATE;

-- resolve/insert domain
-- resolve/insert source
-- resolve/insert link
-- update policy

COMMIT;

No session processing shares that transaction.

---

23. Memory lookup

The canonical lookup is:

SELECT
    l.id,
    l.source_id
FROM mem.link AS l
WHERE l.canonical_url = ?;

The application may then load:

source
domain
source_policy

using ordinary intra-database foreign keys.

This makes canonical URL the stable cross-boundary identity.

---

24. No page/passage tables in M0

The following are deliberately deferred:

page
passage
phrase
phrase_hit
evidence

They arrive in M2/M3.

This is the main scope correction.

M0 proves:

input → query → search result → ranking

before introducing page analysis.

---

25. M0 state machine

The agent state machine is:

IDLE
  │
  ▼
PARSE
  │
  ▼
SESSION_RECORD
  │
  ▼
CONTEXT
  │
  ▼
PLAN
  │
  ▼
SEARCH_DISPATCH
  │
  ▼
SEARCH_COLLECT
  │
  ▼
RANK
  │
  ▼
RESPOND
  │
  ▼
IDLE

Failure transitions:

any state
   │
   ├── malformed request → ERROR
   ├── provider failure   → ERROR/PARTIAL
   ├── budget exhausted   → COMPLETE
   └── SIGINT              → CANCELLED

---

26. Future INVESTIGATE path

The state machine reserves:

RANK
  ↓
SELECT
  ↓
FETCH
  ↓
EXTRACT
  ↓
PASSAGE
  ↓
EVIDENCE
  ↓
GATE
  ↓
RESPOND

M0 never enters these states.

---

27. Future RESEARCH path

Reserved for M4:

GATE
  ↓
EVIDENCE_GAPS
  ↓
DERIVE_QUERIES
  ↓
PLAN

Termination will be:

new_unique_passages < K
AND
new_independent_roots == 0

or a hard budget condition.

---

28. Cancellation semantics

SIGINT must not be treated as an ordinary provider error.

SIGINT
  ↓
cancel flag
  ↓
stop dispatch
  ↓
stop provider
  ↓
discard session
  ↓
close database
  ↓
exit

Because M0 does not promote persistent memory, there is no persistent rollback operation to perform.

Later M5 promotion remains separately transactional.

---

29. Agent C interface

Minimal core interface:

#ifndef MSEARCH_AGENT_H
#define MSEARCH_AGENT_H

#include <stddef.h>

typedef struct agent agent_t;

typedef struct {
    const char *ptr;
    size_t len;
} ms_slice_t;

typedef enum {
    MS_MODE_RANK,
    MS_MODE_INVESTIGATE,
    MS_MODE_RESEARCH
} ms_mode_t;

typedef struct {
    const char *request_id;
    ms_mode_t mode;
    ms_slice_t input_text;

    size_t max_queries;
    size_t max_results_per_query;

    int use_memory;
    int recrawl_memory;
    int model_enabled;
} agent_request_t;

typedef struct {
    const char *type;
    const char *payload_json;
} agent_event_t;

typedef int (*agent_event_fn)(
    void *ctx,
    const agent_event_t *event
);

int agent_run(
    agent_t *agent,
    const agent_request_t *request,
    agent_event_fn emit,
    void *emit_ctx
);

void agent_cancel(agent_t *agent);

#endif

The callback is the common output mechanism for:

CLI
HTTP/SSE
swarm caller
test harness

---

30. Search interface

#ifndef MSEARCH_SEARCH_PROVIDER_H
#define MSEARCH_SEARCH_PROVIDER_H

#include <stddef.h>

typedef struct {
    const char *text;
    const char *perspective;
    size_t max_results;
} search_request_t;

typedef struct {
    const char *url;
    const char *title;
    const char *snippet;

    int provider_rank;
    long long published_at;
} search_result_t;

typedef int (*search_sink_fn)(
    void *ctx,
    const search_result_t *result
);

typedef struct search_provider search_provider_t;

typedef int (*search_execute_fn)(
    search_provider_t *provider,
    const search_request_t *request,
    search_sink_fn sink,
    void *sink_ctx
);

typedef void (*search_close_fn)(
    search_provider_t *provider
);

struct search_provider {
    const char *name;
    search_execute_fn execute;
    search_close_fn close;
    void *ctx;
};

#endif

This stays deliberately unaware of:

HTTP
AI
CLI

---

31. Database interface

#ifndef MSEARCH_DB_H
#define MSEARCH_DB_H

#include <stddef.h>
#include <stdint.h>

typedef struct ms_db ms_db_t;

int db_session_open(ms_db_t **db);
int db_memory_open_ro(ms_db_t **db, const char *path);

void db_close(ms_db_t *db);

int db_begin(ms_db_t *db);
int db_commit(ms_db_t *db);
int db_rollback(ms_db_t *db);

int db_insert_turn(
    ms_db_t *db,
    int seq,
    const char *role,
    const char *content,
    int64_t *turn_id
);

int db_insert_query(
    ms_db_t *db,
    int64_t turn_id,
    const char *perspective,
    const char *query_text,
    int64_t *query_id
);

int db_insert_search_result(
    ms_db_t *db,
    int64_t query_id,
    const char *provider,
    int provider_rank,
    const char *canonical_url,
    const char *title,
    const char *snippet,
    double rank_score,
    int64_t *result_id
);

int db_lookup_link(
    ms_db_t *memory_db,
    const char *canonical_url,
    int64_t *link_id
);

#endif

The API does not expose SQL to the rest of the application.

---

32. Query interface

#ifndef MSEARCH_QUERY_H
#define MSEARCH_QUERY_H

#include <stddef.h>

typedef struct {
    char *text;
    char *perspective;
} query_plan_item_t;

typedef struct {
    query_plan_item_t *items;
    size_t count;
} query_plan_t;

int query_plan_build(
    const char *input,
    size_t input_len,
    size_t max_queries,
    query_plan_t *out
);

void query_plan_free(query_plan_t *plan);

#endif

M0's planner is deterministic.

Same input:

same normalized terms
same ordering
same generated queries

---

33. Ranking interface

#ifndef MSEARCH_RANK_H
#define MSEARCH_RANK_H

typedef struct {
    double lexical_fit;
    double phrase_fit;
    double authority;
    double novelty;
    double rank_score;
} rank_breakdown_t;

int rank_result(
    const char *query_text,
    const char *title,
    const char *snippet,
    double authority,
    rank_breakdown_t *out
);

#endif

The score breakdown is therefore part of the implementation contract.

Example:

lexical_fit = 0.91
phrase_fit  = 0.72
authority   = 0.40
novelty     = 1.00

rank_score  = 0.823

The user can inspect why a result ranked where it did.

---

34. Protocol interface

#ifndef MSEARCH_PROTOCOL_H
#define MSEARCH_PROTOCOL_H

#include <stddef.h>

typedef struct {
    const char *request_id;
    const char *mode;
    const char *text;

    size_t max_queries;
    size_t max_results_per_query;

    int use_memory;
    int recrawl_memory;
    int model_enabled;
} protocol_request_t;

int protocol_decode_request(
    const char *json,
    size_t len,
    protocol_request_t *out
);

void protocol_free_request(protocol_request_t *request);

int protocol_emit_event(
    const char *request_id,
    unsigned long sequence,
    const char *event,
    const char *payload_json
);

#endif

---

35. NDJSON event schema

Every emitted event:

{
  "protocol": "msearch/0.1",
  "type": "event",
  "request_id": "000001",
  "seq": 1,
  "event": "started",
  "data": {}
}

Events:

started
query_planned
search_started
search_completed
result_ranked
completed
error
cancelled

M0 does not emit:

page_fetched
page_extracted
evidence_updated
research_pass

yet.

---

36. "query_planned" event

{
  "protocol": "msearch/0.1",
  "type": "event",
  "request_id": "000001",
  "seq": 2,
  "event": "query_planned",
  "data": {
    "perspective": "technical",
    "query": "WASI component model implementation"
  }
}

This makes query planning inspectable before network search exists.

---

37. Final "completed" event

Rank mode:

{
  "protocol": "msearch/0.1",
  "type": "event",
  "request_id": "000001",
  "seq": 12,
  "event": "completed",
  "status": "ranked",
  "data": {
    "mode": "rank",
    "queries": 4,
    "results": 12,
    "sources": 8,
    "answer": null
  }
}

For M0, "answer" remains null because ranking mode is a web-map operation, not an evidence-backed synthesis.

---

38. Error object

Errors use:

{
  "component": "search",
  "code": "provider_unavailable",
  "message": "Search provider unavailable",
  "retryable": true
}

A final failure may look like:

{
  "protocol": "msearch/0.1",
  "type": "event",
  "request_id": "000001",
  "seq": 4,
  "event": "error",
  "status": "search_failed",
  "errors": [
    {
      "component": "search",
      "code": "provider_unavailable",
      "message": "Search provider unavailable",
      "retryable": true
    }
  ]
}

No free-form error text is the sole machine-readable signal.

---

39. Status vocabulary

Frozen protocol values:

running
ranked
answered
insufficient_evidence
conflicting_evidence
search_failed
fetch_failed
budget_exhausted
capability_unavailable
cancelled
internal_error

M0 uses primarily:

ranked
search_failed
capability_unavailable
cancelled
internal_error

---

40. M0 execution sequence

A complete rank request:

1. read CLI line
2. construct JSON request
3. validate protocol
4. create turn
5. build context from current session
6. build deterministic query plan
7. emit query_planned events
8. invoke stub provider per query
9. store returned results
10. canonicalize URLs
11. resolve optional persistent-memory metadata
12. calculate rank breakdown
13. apply result selection
14. emit ranked result events
15. emit completed event
16. return to CLI

No step is allowed to call an AI model.

---

41. Persistent memory use in M0

Persistent memory is read-only.

It may influence:

authority
preferred source
blocked source
user weight

but the user cannot modify memory in M0.

The first memory-writing milestone is M5.

This gives us a clean invariant:

M0/M1/M2/etc. research
        ↓
reads persistent memory

M5 promotion operation
        ↓
writes persistent memory

---

42. Canonical URL rule for M0

The M0 normalizer is intentionally conservative:

scheme → lowercase
host → lowercase
remove fragment
remove default HTTP/HTTPS port
normalize obvious dot segments
remove known tracking parameters
sort remaining query parameters

Do not perform aggressive URL equivalence.

False merging is worse than leaving two URLs separate.

Actual parsing should use libcurl's URL facilities rather than a custom parser.

---

43. M0 testing contract

M0 must be fully testable without Internet access.

Protocol tests

valid request
missing protocol
missing text
bad mode
bad numeric budget
unknown malformed JSON
truncated JSON

Query tests

same input → same query set
empty input → error
repeated terms → stable normalization
phrase extraction → stable ordering
budget → maximum number of queries

Ranking tests

Golden cases:

high lexical / low authority
low lexical / high authority
exact phrase
no phrase
duplicate URL
memory-preferred source
blocked source

Database tests

session isolation
turn ordering
query relation
result relation
persistent lookup
missing memory link
transaction rollback

Runtime tests

stub provider success
stub provider failure
provider partial results
budget exhaustion
SIGINT cancellation
deterministic replay

---

44. Golden fixtures

Every provider result used in tests should be recordable as a fixture.

Example:

tests/fixtures/provider/basic.json
tests/fixtures/provider/duplicate.json
tests/fixtures/provider/empty.json
tests/fixtures/provider/error.json

The agent consumes the fixture through the same provider interface as a real provider.

Therefore:

stub provider
       ↓
same search_result structures
       ↓
same ranking code
       ↓
same protocol

This is important because otherwise the M0 test path and M1 network path can diverge.

---

45. M0 acceptance criteria

M0 is complete only when:

$ make

builds the executable without the network.

And:

$ make test

passes.

Then:

$ msearch
> What is the WASI component model?

must show:

planned queries
stub provider results
rank scores
source URLs
completion status

A second turn:

> Who is developing it?

must have access to the first turn inside the active session.

After:

Ctrl-D

or process exit:

session state = gone

while:

memory.db

remains unchanged.

That is the complete M0 proof.

---

46. M1 boundary

M0 ends here:

CLI
 ↓
query planner
 ↓
STUB PROVIDER
 ↓
ranker
 ↓
NDJSON

M1 replaces:

STUB PROVIDER

with:

REAL SEARCH PROVIDER

without changing:

CLI
agent API
query model
SQLite session model
ranking API
NDJSON protocol

That is the first architectural test.

If M1 requires redesigning the agent core, M0 was designed incorrectly.

---

47. M2 boundary

M2 adds:

fetch.c
extract.c
libcurl
libxml2
page
passage

The pipeline becomes:

SEARCH
 ↓
RANK
 ↓
FETCH
 ↓
EXTRACT
 ↓
PASSAGES

No Research loop yet.

---

48. M3 boundary

M3 adds:

phrase_hit
evidence
evidence_score
support gate

Now the runtime can honestly say:

insufficient_evidence

instead of merely returning relevant pages.

---

49. M4 boundary

M4 adds:

RESEARCH

with:

evidence gaps
derived queries
bounded iterations
termination

Only at this point does the three-mode target become fully implemented.

---

50. M5–M7 boundary

M5
persistent memory mutation
/remember
/forget
/prefer
/recrawl

M6
SimHash
duplicate_of
derivative_of
cites
independent roots

M7
task-scoped AI provider
query expansion
extraction
synthesis

The AI provider remains above the deterministic evidence engine.

---

51. The frozen M0 architectural equation

                    msearch
                       │
       ┌───────────────┼────────────────┐
       ▼               ▼                ▼
    protocol         agent             db
       │               │                │
       ▼               ▼                ▼
      CLI            query            SQLite
                      plan
                       │
                       ▼
                    search
                       │
                       ▼
                     rank
                       │
                       ▼
                   response

Dependencies:

C11/POSIX
   │
   ├── SQLite
   ├── vendored jsmn
   └── libcurl      [active M1]

Optional future capabilities:

libxml2             [M2]
SimHash             [M6]
AI provider         [M7]
HTTP UI             [M8]

No other component is foundational.

---

52. What is deliberately absent

M0 does not contain:

LLM
embeddings
vector database
RAG framework
agent framework
browser
JavaScript runtime
FTS5
OpenSearch
crawler
research loop
knowledge graph
claim graph
near-duplicate engine
HTTP server

This is intentional.

The first executable proves the relational search spine before the system grows capabilities.

---

53. Final M0 invariant

The entire first implementation can be reduced to:

USER TEXT
   ↓
STRUCTURED REQUEST
   ↓
SESSION TURN
   ↓
QUERY PLAN
   ↓
MULTIPLE SEARCH REQUESTS
   ↓
RESULTS
   ↓
DETERMINISTIC RELEVANCE
   ↓
STRUCTURED RESPONSE

The core product is already:

Research State

even though M0's state only contains:

turns
queries
search results
rank explanations

Later milestones add richer research state without changing its identity.

M0 is therefore frozen at the protocol, state-machine, database-boundary, and C-interface level.