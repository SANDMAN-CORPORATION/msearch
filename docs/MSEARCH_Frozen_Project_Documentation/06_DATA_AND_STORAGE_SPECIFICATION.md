# 6. Data and Storage Specification

## 6.1 Database roles

MSEARCH uses two logical databases:

- **Corpus database:** persistent, user-owned web knowledge.
- **Session database:** temporary state for one active process/session.

Normal research uses one SQLite connection with an in-memory `main` database and the persistent corpus attached as `mem` in read-only mode. This avoids two independently owned connections while preserving the write boundary.

The acquisition command uses a separate read-write connection with the corpus database as its main database. It does not attach the corpus read-only.

## 6.2 Corpus lifecycle

1. Locate the configured corpus database.
2. If it does not exist, initialize the schema through an explicit bootstrap path.
3. Reopen it read-only for a normal research session.
4. Validate `schema_version` and `corpus_schema_version`.
5. Refuse unknown future schema versions.
6. Require explicit migration for older versions.
7. If the file exists but is corrupt/unreadable, do not recreate it. Report `memory_unavailable`/corpus-unavailable state and continue only where safe.
8. Close the attachment at session shutdown; destroy the in-memory session database.

Suggested default location: `~/.msearch/memory.db`. The path is configurable.

## 6.3 Versioning

Two version values are distinct:
- `schema_version`: metadata/protocol-facing corpus schema generation where applicable;
- `corpus_schema_version`: DDL/data-layout version of the persistent corpus.

Any additive or destructive corpus DDL increments `corpus_schema_version`. A migration function performs explicit, ordered migration steps. Older schemas may be migrated only through a known migration path. Unknown newer versions are refused.

The NDJSON protocol version is independent of either database schema version.

## 6.4 Persistent tables

The initial persistent model includes:

- `meta`
- `domain`
- `source`
- `link`
- `source_policy`
- `page` (introduced with acquisition/indexing)
- `passage`
- `passage_fts` (FTS5 virtual table)

M4 adds scenario/evidence/claim structures. M6 adds typed relation structures.

### Base metadata and source tables

```sql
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
  domain_id INTEGER NOT NULL REFERENCES domain(id),
  path_key TEXT NOT NULL,
  primary_url TEXT,
  title TEXT,
  origin TEXT NOT NULL DEFAULT 'unknown'
    CHECK (origin IN ('human','ai','mixed','unknown')),
  authority REAL NOT NULL DEFAULT 0.0,
  authority_source TEXT NOT NULL DEFAULT 'computed'
    CHECK (authority_source IN ('user','imported','computed')),
  preferred INTEGER NOT NULL DEFAULT 0,
  blocked INTEGER NOT NULL DEFAULT 0,
  recrawl INTEGER NOT NULL DEFAULT 0,
  created_at INTEGER NOT NULL,
  first_seen INTEGER NOT NULL,
  last_seen INTEGER NOT NULL,
  UNIQUE(domain_id, path_key)
);

CREATE TABLE link (
  id INTEGER PRIMARY KEY,
  source_id INTEGER NOT NULL REFERENCES source(id),
  canonical_url TEXT NOT NULL UNIQUE,
  first_seen INTEGER NOT NULL,
  last_seen INTEGER NOT NULL
);

CREATE TABLE source_policy (
  source_id INTEGER PRIMARY KEY REFERENCES source(id),
  use_for_search INTEGER NOT NULL DEFAULT 1,
  use_for_crawl INTEGER NOT NULL DEFAULT 1,
  use_for_recrawl INTEGER NOT NULL DEFAULT 0,
  user_weight REAL NOT NULL DEFAULT 1.0
);
```

M2 source grouping heuristic:
- one domain per normalized host;
- one source per `(host, first_path_segment)`;
- root URLs map to path `/`;
- `/docs`, `/docs/`, and `/docs/index.html` map to source path `/docs`;
- the first canonical URL that creates a source becomes `source.primary_url`;
- later links do not change `primary_url`;
- on first creation, `first_seen = last_seen = created_at = now`;
- M2 does not update `last_seen` on later links because it does not update existing rows.

The host is the initial policy key. Full registrable-domain/public-suffix handling is deferred.

## 6.5 Page and passage schema

The following DDL is the canonical M2 logical schema. Implementations may add indexes, but must preserve the field semantics and constraints.

```sql
CREATE TABLE page (
  id INTEGER PRIMARY KEY,
  link_id INTEGER NOT NULL UNIQUE REFERENCES link(id),
  final_url TEXT NOT NULL,
  title TEXT,
  status_code INTEGER NOT NULL,
  content_type TEXT,
  bytes INTEGER NOT NULL,
  content_hash TEXT NOT NULL,
  discovered_via TEXT NOT NULL DEFAULT 'manual'
    CHECK (discovered_via IN ('manual','discovered','declared','provider')),
  fetched_at INTEGER NOT NULL
);

CREATE TABLE passage (
  id INTEGER PRIMARY KEY,
  page_id INTEGER NOT NULL REFERENCES page(id) ON DELETE CASCADE,
  ordinal INTEGER NOT NULL CHECK (ordinal >= 1),
  text TEXT NOT NULL CHECK (length(text) BETWEEN 20 AND 2000),
  text_hash TEXT NOT NULL,
  UNIQUE(page_id, ordinal),
  UNIQUE(page_id, text_hash)
);
```

Semantics:
- `page.link_id` identifies the canonical entry URL.
- `page.final_url` is the canonicalized URL that actually served the content after redirects; it is not unique in M2.
- `page.title` is the first `<title>` value after entity decoding and normalization; empty/missing title is NULL.
- `content_type` stores only normalized media type, without parameters; NULL if missing or unparseable.
- `bytes` is raw HTTP body length before extraction.
- `content_hash` is a 64-bit FNV-1a hexadecimal change-detection hint, not a uniqueness guarantee.
- `discovered_via` describes the first acquisition path. M2 rows default to `manual`; a refetch does not occur in M2, so the first value is preserved.
- `text_hash` is also FNV-1a 64-bit hexadecimal. A collision within one page could theoretically cause a passage to be dropped by the uniqueness constraint; this is accepted as a documented low-probability limitation of the initial lightweight hash.

## 6.6 FTS5 index

The FTS5 virtual table is stored in the persistent corpus database as `passage_fts`. In a normal research session it is read through the read-only `mem` attachment. Acquisition opens the corpus read-write as its main database.

Canonical tokenizer configuration. The token-character set is exactly underscore, hyphen, and period (`_-.`), with no spaces:

```sql
CREATE VIRTUAL TABLE passage_fts USING fts5(
  text,
  content='',
  contentless_delete=1,
  tokenize = 'unicode61 tokenchars ''_-.'''
);
```

If the installed SQLite is older than 3.43.0 or does not support `contentless_delete=1`, use `content=''` without that option. Since M2 refuses duplicate URLs and does not refetch/replace pages, it does not need to delete FTS rows. A future refresh milestone must verify deletion semantics before enabling replacement.

Insert passage text explicitly:

```sql
INSERT INTO passage_fts(rowid, text) VALUES (?, ?);
```

The FTS index contains the inverted index only; the passage table remains the authoritative text store. Pages with zero passages are stored but are not indexed.

A library-level corpus rebuild function is required. No rebuild CLI command is required in M2. A test-only `db_corpus_integrity_check()` runs the FTS5 integrity-check command and returns success/failure.

## 6.7 Session schema

The initial session database includes:

```sql
CREATE TABLE turn (
  id INTEGER PRIMARY KEY,
  seq INTEGER NOT NULL UNIQUE,
  role TEXT NOT NULL CHECK (role IN ('user','system')),
  content TEXT NOT NULL,
  created_at INTEGER NOT NULL
);

CREATE TABLE query (
  id INTEGER PRIMARY KEY,
  turn_id INTEGER NOT NULL REFERENCES turn(id),
  perspective TEXT NOT NULL,
  query_text TEXT NOT NULL,
  status TEXT NOT NULL
    CHECK (status IN ('pending','running','complete','failed'))
);

CREATE TABLE search_result (
  id INTEGER PRIMARY KEY,
  query_id INTEGER NOT NULL REFERENCES query(id),
  provider TEXT NOT NULL,
  origin TEXT NOT NULL,
  provider_rank INTEGER,
  memory_link_id INTEGER,
  page_id INTEGER,
  passage_id INTEGER,
  canonical_url TEXT,
  title TEXT,
  snippet TEXT,
  published_at INTEGER,
  lexical_fit REAL,
  phrase_fit REAL,
  authority REAL,
  novelty REAL,
  rank_score REAL,
  accepted INTEGER NOT NULL DEFAULT 0
);
```

`memory_link_id`, `page_id`, and `passage_id` refer to persistent corpus records but are not cross-database foreign keys. Canonical URL and opaque IDs are resolved by application logic. Session rows remain interpretable even if the corpus later changes.

## 6.8 M4 and later structures

M4 introduces:
- `scenario`;
- `source_scenario`;
- `phrase`;
- `phrase_hit`;
- `evidence`;
- `claim`;
- `claim_passage`.

A claim is operationally defined as a cluster of passages containing the same normalized assertion sentence fingerprint. The claim and passage membership are stored explicitly; phrase tables are not overloaded to represent claims.

M6 introduces typed relation tables/records for relationships such as duplicate, derivative, citation, and independent-root relationships. Deep near-duplicate detection and relation inference are deferred until that milestone.

## 6.9 Write policy

- Normal research: corpus read-only.
- `msearch add`: explicit corpus write transaction.
- Later promotion/policy/forget commands: explicit user-initiated transactions, normally `BEGIN IMMEDIATE` followed by `COMMIT` or `ROLLBACK`.
- Session state: writable and disposable.
- No implicit promotion of conversation text or model output into the corpus.
