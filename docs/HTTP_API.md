# Meta Seer HTTP API

msearch exposes a local HTTP server that speaks the same NDJSON protocol as the CLI.

## Start

```sh
msearch serve 8765
# listening on http://127.0.0.1:8765
```

## Request

```
GET /search?q=<url-encoded query>&mode=<rank|investigate|research>
```

- `q` (required): the question. `+` → space, `%XX` decoded.
- `mode` (optional): `rank` (default), `investigate`, or `research`.

## Response

`Content-Type: application/x-ndjson` — one JSON object per line:

```json
{"protocol":"msearch/0.1","type":"event","event":"started","data":{}}
{"protocol":"msearch/0.1","type":"event","event":"query_planned","data":{"perspective":"query","query":"wasi component model"}}
{"protocol":"msearch/0.1","type":"event","event":"search_started","data":{}}
{"protocol":"msearch/0.1","type":"event","event":"result_ranked","data":{"url":"...","title":"...","rank_score":0.82}}
{"protocol":"msearch/0.1","type":"event","event":"completed","data":{"status":"ranked","mode":"rank","queries":1,"results":12,"sources":8}}
```

A single real query is planned per request (the legacy
base/definition/implementation/research perspectives were removed).

### Event types

| Event | Meaning |
|---|---|
| `started` | Request accepted. |
| `query_planned` | A planned perspective + query. |
| `search_started` / `search_completed` | Provider dispatch per query. |
| `result_ranked` | A ranked result with score breakdown. |
| `page_fetched` / `page_extracted` | (investigate) a page fetched/extracted. |
| `evidence_updated` | (investigate/research) evidence counts + sufficiency. |
| `claim_scored` | (research) claim clusters + gate result. |
| `completed` | Terminal status (`ranked`/`answered`/`insufficient_evidence`/`search_failed`/`budget_exhausted`/`cancelled`). |
| `error` | A provider/retrieval error. |

## Crawl control

```
POST /crawl
Content-Type: application/json

{"url":"https://example.com","depth":4,"max_pages":500,"scope":"host"}
```

Enqueues a seed into the persistent frontier and returns immediately (`202 Accepted`).
`scope` is `host` (default) or `domain` (eTLD+1). The crawl runs in a background worker;
poll status below.

```
GET /crawl/status
```

```json
{"pending":12,"active":1,"done":340,"failed":3,"skipped":8}
```

## Scrape + registry

```
POST /scrape
Content-Type: application/json

{"query":"wasi","intensity":2}
```

Relevance-gates the `source_registry` against `query` (intensity 0..4 preset) and promotes
matching sources to the frontier, then scrapes in the background (`202 Accepted`,
`{"ok":true,"promoted":N}`).

```
GET /registry/status
```

```json
{"total":120,"scraped":80,"pending":40}
```

## Examples

```sh
curl "http://127.0.0.1:8765/search?q=wasi"
curl "http://127.0.0.1:8765/search?q=wasi&mode=investigate"
curl -X POST "http://127.0.0.1:8765/crawl" -d '{"url":"https://example.com","depth":3}'
curl "http://127.0.0.1:8765/crawl/status"
curl -X POST "http://127.0.0.1:8765/scrape" -d '{"query":"wasi","intensity":2}'
curl "http://127.0.0.1:8765/registry/status"
```

## Notes

- The server binds to loopback only (127.0.0.1).
- One request at a time (single-threaded).
- SIGINT stops the server.