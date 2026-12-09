# CLI Visualization

msearch renders results in the terminal (no GUI, no native deps), using the same
visual grammar data scientists expect.

## Charts
- **Sparklines** (Unicode `▁▂▃▄▅▆▇█`) — trends and distributions (e.g. passages per page).
- **Bar charts** — top hosts/sources by frequency.
- **Tables** — ranked results with score breakdown.
- **Gauge/heatmap** — evidence sufficiency (passages/groups/scenarios vs gate).

## Commands
```sh
msearch stats     # corpus overview with bar + sparkline
msearch viz       # (planned) render the last result set
msearch graph     # near-duplicate cluster count
```

## Export for external visualization
- `msearch export graph corpus.graphml` → load in Gephi / yEd / Observable.
- `msearch export md report.md` → Markdown report (tables + citations).
- `msearch export json` → feed Vega-Lite / Observable / custom dashboards.

## Design
- Pure C UTF-8 rendering; degrades to plain ASCII on non-UTF8 terminals.
- Deterministic: same data → same chart.
- No telemetry; all local.
## Web Discovery, Crawling, and Local Corpus

msearch is a local-first crawler and search engine. It does not automatically discover the entire web from a natural-language question. Crawlers require seed URLs (and submissions, sitemaps, DNS/domain data, feeds, or inbound links) to begin traversal; coverage grows by following links from already-fetched pages. msearch therefore needs seeds or an optional external discovery provider (SearXNG/Brave) to obtain starting URLs.

msearch stores acquired pages and passages in a local SQLite corpus. Crawling and seeding consume device storage, so limit crawl depth, page counts, and scope on low-storage edge devices.

Large search engines differ: they maintain massive indexed databanks and serve results from those indexes. Users query their databanks; they do not crawl or fetch the web themselves. msearch instead keeps a smaller, inspectable corpus under user control.
