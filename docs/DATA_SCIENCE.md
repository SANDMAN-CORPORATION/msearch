# Data Science with msearch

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
msearch query "wasi"       # deterministic FTS over passages + sources
msearch graph              # near-duplicate clusters (SimHash, hamming<=3)
msearch export graph corpus.graphml  # real crawl graph (src->dst edges)
```

## Visualization

Terminal-native charts (sparklines, bars, tables) render results without a GUI. Export
GraphML for node-link diagrams, or Markdown for reports. See `VISUALIZATION.md`.

## Why SQLite + files
SQLite is the state store (what was crawled); Parquet/CSV/JSON are the analysis formats
(what was collected). This is the standard data-science split — query state in SQLite,
analyze the dataset in DuckDB/pandas.