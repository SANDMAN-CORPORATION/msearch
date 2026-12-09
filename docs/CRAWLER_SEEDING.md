# Crawler Seeding and Web Discovery

A web crawler does not discover the entire web from nothing. Even large search engines begin from seed URLs, sitemaps, submissions, DNS/domain data, feeds, and previously crawled links. Manual seeding is not a weakness of this project alone; it is a fundamental property of crawl-based systems.

## Why seeding exists

- The web has no central index of all hosts.
- A crawler can only fetch what it can name.
- Links are discovered by parsing already-fetched pages.
- Therefore, at least one starting URL is required to begin traversal.

## How large engines grow coverage

- Seed lists and historical crawls.
- Webmaster submissions and sitemaps.
- DNS/zone and domain registration data.
- RSS/Atom feeds and syndication.
- Inbound links from already indexed pages.
- Partnerships, feeds, and APIs.

## What this means for msearch

msearch is a local-first crawler and search engine, not a global search engine. It can:

- crawl explicit URLs and follow same-host links
- store and search acquired content locally
- use optional third-party discovery (SearXNG/Brave) to obtain starting URLs

## msearch storage implications

msearch builds and keeps a local corpus, so crawling and seeding consume device storage. On low-storage edge devices, limit crawl depth, page counts, and scope to avoid filling storage.

## How large search engines differ

Large search engines maintain their own massive indexed databanks. Users query those indexes and receive results; they do not crawl or fetch the web themselves. msearch instead keeps a smaller local corpus under user control.
