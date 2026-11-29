# 8. Fetch, Extraction, and Security Specification

## 8.1 Acquisition boundary

M2 supports explicit manual URL acquisition through `msearch add URL`. It does not implement general crawling or link discovery. Robots.txt consultation and link extraction are deferred until discovery exists.

## 8.2 URL validation

Before fetching:
- accept only `http` and `https`;
- reject URL userinfo (`user:password@host`);
- canonicalize URL and strip fragments;
- reject malformed host/port forms;
- reject unsupported schemes;
- check the destination address policy before connecting.

A duplicate canonical entry URL is a successful no-op. M2 does not refetch, compare, or replace an existing page.

## 8.3 SSRF policy

M2 MUST reject destinations resolving to:
- RFC1918 IPv4 private ranges;
- IPv4 loopback;
- IPv4 link-local, including `169.254.0.0/16`;
- IPv6 loopback;
- IPv6 link-local;
- IPv6 unique-local addresses.

DNS validation is strict: inspect all resolved addresses and refuse the hostname if any resolved address is blocked. Pin the connection to the first acceptable address using libcurl `CURLOPT_RESOLVE`, while retaining the original hostname for HTTP Host and TLS SNI semantics.

On redirect:
- re-resolve and revalidate the destination;
- reject a different host in M2;
- require the same scheme;
- permit HTTP→HTTP and HTTPS→HTTPS only;
- reject HTTP→HTTPS and HTTPS→HTTP in this milestone.

The redirect limit is bounded. DNS rebinding and connection-time address verification remain explicit hardening work for a later security milestone; they must not be represented as solved by the initial DNS check.

## 8.4 Transport defaults

- User-Agent: `msearch/0.1`.
- Compression: request gzip/deflate and Brotli where supported; libcurl performs decompression.
- Byte cap applies to decompressed response body, not compressed wire bytes.
- Default timeout: 15,000 ms.
- Default maximum body: 4 MiB.
- Environment overrides:
  - `MSEARCH_FETCH_TIMEOUT_MS`
  - `MSEARCH_FETCH_MAX_BYTES`
- One URL per invocation; each fetch receives its own budget. M2 has no multi-URL aggregate budget.
- SIGINT aborts the transfer and causes transaction rollback.
- The fetcher MUST not execute scripts or render browser content.

## 8.5 Content-type handling

Normalize the response Content-Type to the media type without parameters. Store NULL if the header is absent or unparseable.

- HTML (`text/html` and supported XHTML): parse document and extract passages.
- JSON / JSON-LD: recursively extract all string-valued values and apply passage normalization/length rules.
- Other types (PDF, image, video, arbitrary binary, unsupported media): store page metadata and zero passages. M2 does not parse these formats.

The page row is valid even when no passage can be extracted.

## 8.6 HTML extraction

### Passage source elements

Use block-level content elements:
- `<p>`;
- `<li>`;
- `<h1>` through `<h6>`;
- `<blockquote>`;
- `<pre>`;
- `<article>`;
- `<section>`.

Inline elements contribute their text to the containing passage. For example, a link inside a paragraph contributes its visible anchor text to that paragraph.

### Exclusions and head handling

- No `<script>`, `<style>`, `<noscript>`, or `<template>` content contributes to passages.
- HTML comments are ignored.
- From `<head>`, only the first `<title>` is extracted, into `page.title`.
- `<meta>`, `<link>`, `<base>`, and all other head elements contribute neither passages nor page fields in M2.
- Meta description is discarded.
- The title is entity-decoded and normalized using the same routine as passage text.
- An empty or whitespace-only title becomes NULL.

### Entity decoding

Decode before normalization:
- the five predefined XML entities;
- decimal and hexadecimal numeric character references;
- the common named entities required by the specification, including `nbsp`, `mdash`, `ndash`, `hellip`, `copy`, `reg`, `trade`, `middot`, `bull`, typographic quotes, guillemets, multiplication/division, plus-minus, degree, and half.

Unknown named entities are preserved verbatim rather than stripped.

### Normalization and passage bounds

- Collapse repeated whitespace and normalize line breaks.
- Apply the same whitespace normalization to `<pre>`; preserving code indentation is a known M2 limitation.
- Discard normalized candidates shorter than 20 characters.
- Split candidates longer than 2,000 characters, preferring block/paragraph boundaries, then whitespace; if necessary, hard-split at exactly 2,000 characters, even mid-word.
- Deduplicate identical normalized passage text within a page by `text_hash`, retaining the first occurrence.
- Assign ordinals after deduplication, contiguously from 1 in document order.
- Empty blocks are discarded before insertion.
- There is no per-page passage-count cap in M2.

### Encoding

M2 assumes UTF-8 but does not transcode or replace invalid byte sequences. Non-UTF-8 bytes pass through as-is; the extractor must not crash. This is a known limitation to be measured during corpus inspection.

## 8.7 Content hashes

Use FNV-1a 64-bit, rendered as a fixed-width hexadecimal string, for `page.content_hash` and `passage.text_hash`. These hashes are lightweight change/dedup hints, not cryptographic integrity proofs. `page.content_hash` is not unique. A collision in `passage.text_hash` could theoretically collapse distinct passages on the same page.

## 8.8 Native result fields

For a native passage result:
- `url` = canonicalized `page.final_url`;
- `title` = `page.title`;
- `snippet` = matched passage text, truncated to 400 characters;
- `origin` = `native`;
- `provider` = `native`;
- include `page_id` and `passage_id`.

The entry URL remains represented by the link record. Redirects to a shared final URL may result in separate page rows for distinct entry URLs; M2 does not deduplicate by final URL.

## 8.9 Source creation

A domain is one normalized host. A source is one host plus its first path segment. A link is one canonical URL. `source.primary_url` is set to the canonical URL of the first link that creates the source and is not changed by later links.

## 8.10 Acquisition transaction and error policy

The acquisition transaction covers required domain/source/link/page/passage/FTS writes. Any fetch, extraction, or database failure before commit rolls back database writes. Cancellation exits non-zero with a specific cancellation message.

If the corpus file exists but cannot be opened read-write or fails integrity checks, acquisition exits non-zero and MUST NOT create a replacement database. A missing corpus may be initialized only through the explicit bootstrap path, not as a silent corruption recovery.
