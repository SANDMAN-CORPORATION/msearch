# Data Science with Meta Seer

msearch builds a persistent local corpus (`~/.msearch/memory.db`) that is also a
dataset for analysis and visualization.

## Export formats (on the fly)

```sh
msearch export json  corpus.json    # full records (agents/data)
msearch export csv   corpus.csv     # spreadsheets / pandas
msearch export md    report.md      # human + AI readable report
msearch export graph corpus.graphml # Gephi / yEd / Observable
msearch export bib   refs.bib       # BibTeX citations
# Parquet: use DuckDB (below)
```

All formats come from the same corpus (links + pages + passages).

## DuckDB / Parquet

```sh
duckdb -c "INSTALL sqlite; ATTACH '~/.msearch/memory.db' (TYPE sqlite);
  COPY (SELECT * FROM passage) TO 'corpus.parquet' (FORMAT parquet);"
```
Then query with DuckDB/pandas/Polars, or point a BI tool at the parquet.

## Local deterministic queries

```sh
msearch stats              # overview: counts, top hosts (bar), passages/page (sparkline)
msearch profile            # dataset profile: content-type, host concentration,
                           #   crawl timeline, near-duplicate clusters, top terms
msearch query "wasi"       # deterministic FTS over passages + sources
msearch graph              # near-duplicate clusters (SimHash, hamming<=3)
msearch export graph corpus.graphml  # real crawl graph (src->dst edges)
```

## Collections (datasets)

Collections are named, many-to-many labels over pages. Scope analysis to one:

```sh
msearch collections new research
msearch collections use research
msearch stats research          # per-collection overview
msearch profile research        # per-collection profile
msearch export csv research.csv research
```

## Bulk ingest & connectors (build a corpus)

```sh
msearch ingest wiki "WASI"                    # Wikipedia article
msearch ingest cc "example.com/*" --limit 50  # Common Crawl (needs zlib)
msearch ds arxiv "wasi" --max 20              # arXiv metadata
msearch ds data.gov "climate" --max 20        # data.gov (CKAN) metadata
msearch ds oai <base-url> --set <set>         # OAI-PMH records
msearch ds github <owner/repo>                # GitHub raw file
```

All feed the same corpus and tag provenance in `source_registry.via`, so you can
filter/segment by source in DuckDB/pandas.

## Visualization

Terminal-native charts (sparklines, bars, tables) render results without a GUI. Export
GraphML for node-link diagrams, or Markdown for reports. See `VISUALIZATION.md`.

## Why SQLite + files
SQLite is the state store (what was crawled); Parquet/CSV/JSON are the analysis formats
(what was collected). This is the standard data-science split — query state in SQLite,
analyze the dataset in DuckDB/pandas.
## Web Discovery, Crawling, and Local Corpus

msearch is a local-first crawler and search engine. It does not automatically discover the entire web from a natural-language question. Crawlers require seed URLs (and submissions, sitemaps, DNS/domain data, feeds, or inbound links) to begin traversal; coverage grows by following links from already-fetched pages. msearch therefore needs seeds or an optional external discovery provider (SearXNG/Brave) to obtain starting URLs.

msearch stores acquired pages and passages in a local SQLite corpus. Crawling and seeding consume device storage, so limit crawl depth, page counts, and scope on low-storage edge devices.

Large search engines differ: they maintain massive indexed databanks and serve results from those indexes. Users query their databanks; they do not crawl or fetch the web themselves. msearch instead keeps a smaller, inspectable corpus under user control.
