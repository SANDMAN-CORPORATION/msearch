#define _GNU_SOURCE
#include "extract.h"
#include "jsmn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>

int extract_classify(const char *media_type);

/* Portable case-insensitive substring search (ci_strstr is not portable). */
static char *ci_strstr(const char *hay, const char *needle) {
    if (!*needle) return (char *)hay;
    for (; *hay; hay++) {
        size_t i = 0;
        while (hay[i] && needle[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return (char *)hay;
    }
    return NULL;
}

/* ---------- entity decoding ---------- */
static const char *named_entity(const char *name, size_t len) {
    struct { const char *n; const char *v; } tab[] = {
        {"amp","&"},{"lt","<"},{"gt",">"},{"quot","\""},{"apos","'"},{"nbsp"," "},
        {"mdash","-"},{"ndash","-"},{"hellip","..."},{"copy","(c)"},{"reg","(r)"},
        {"trade","(tm)"},{"middot","."},{"bull","*"},{"lsquo","'"},{"rsquo","'"},
        {"ldquo","\""},{"rdquo","\""},{"laquo","\""},{"raquo","\""},{"times","x"},
        {"divide","/"},{"plusmn","+/-"},{"deg","deg"},{"half","1/2"},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (strlen(tab[i].n) == len && strncmp(tab[i].n, name, len) == 0) return tab[i].v;
    return NULL;
}

static void decode_entities(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < outsz; ) {
        if (in[i] != '&') { out[j++] = in[i++]; continue; }
        /* find ';' within a reasonable window */
        size_t semi = i + 1;
        while (in[semi] && in[semi] != ';' && semi - i < 12) semi++;
        if (in[semi] != ';') { out[j++] = in[i++]; continue; }
        const char *ent = in + i + 1;
        size_t elen = semi - i - 1;
        const char *rep = NULL;
        char num[8];
        if (elen == 0) { out[j++] = in[i++]; continue; }
        if (ent[0] == '#') {
            unsigned long cp = 0;
            if (ent[1] == 'x' || ent[1] == 'X') cp = strtoul(ent + 2, NULL, 16);
            else cp = strtoul(ent + 1, NULL, 10);
            size_t n = 0;
            if (cp < 0x80) {
                num[n++] = (char)cp;
            } else if (cp < 0x800) {
                num[n++] = (char)(0xC0 | (cp >> 6));
                num[n++] = (char)(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                num[n++] = (char)(0xE0 | (cp >> 12));
                num[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                num[n++] = (char)(0x80 | (cp & 0x3F));
            } else if (cp < 0x200000) {
                num[n++] = (char)(0xF0 | (cp >> 18));
                num[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                num[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                num[n++] = (char)(0x80 | (cp & 0x3F));
            } else {
                num[n++] = '?';
            }
            num[n] = 0;
            rep = num;
        } else {
            rep = named_entity(ent, elen);
        }
        if (rep) {
            for (size_t k = 0; rep[k] && j + 1 < outsz; k++) out[j++] = rep[k];
            i = semi + 1;
        } else {
            /* unknown named entity preserved verbatim */
            for (size_t k = i; k <= semi && j + 1 < outsz; k++) out[j++] = in[k];
            i = semi + 1;
        }
    }
    out[j] = 0;
}

/* ---------- whitespace normalization ---------- */
static void normalize_ws(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    int space = 0;
    for (size_t i = 0; in[i] && j + 1 < outsz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            space = 1; continue;
        }
        if (space && j > 0) out[j++] = ' ';
        space = 0;
        out[j++] = (char)c;
    }
    out[j] = 0;
}

/* ---------- FNV-1a text hash ---------- */
static const char *text_hash(const char *s, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    snprintf(out, 17, "%016llx", h);
    return out;
}

/* ---------- passage collection ---------- */
typedef struct { char **v; size_t n, cap; } plist_t;

static void plist_push(plist_t *l, const char *s) {
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 16;
        char **p = realloc(l->v, nc * sizeof *p);
        if (!p) return;
        l->v = p; l->cap = nc;
    }
    l->v[l->n++] = strdup(s);
}

static int is_block_tag(const char *name, size_t len) {
    static const char *tags[] = {"p","li","h1","h2","h3","h4","h5","h6","blockquote",
        "pre","article","section","br","div","tr","td","ul","ol","table"};
    for (size_t i = 0; i < sizeof tags / sizeof tags[0]; i++)
        if (strlen(tags[i]) == len && strncmp(tags[i], name, len) == 0) return 1;
    return 0;
}

static int is_skip_tag(const char *name, size_t len) {
    static const char *tags[] = {"script","style","noscript","template"};
    for (size_t i = 0; i < sizeof tags / sizeof tags[0]; i++)
        if (strlen(tags[i]) == len && strncmp(tags[i], name, len) == 0) return 1;
    return 0;
}

static void add_candidate(plist_t *l, const char *raw) {
    char dec[4096]; decode_entities(raw, dec, sizeof dec);
    char norm[4096]; normalize_ws(dec, norm, sizeof norm);
    size_t len = strlen(norm);
    if (len < 20) return;
    /* split >2000 into 2000-char chunks */
    if (len <= 2000) { plist_push(l, norm); return; }
    for (size_t off = 0; off < len; off += 2000) {
        char chunk[2001];
        size_t n = len - off < 2000 ? len - off : 2000;
        memcpy(chunk, norm + off, n); chunk[n] = 0;
        plist_push(l, chunk);
    }
}

static void extract_title(const char *body, char *out, size_t outsz) {
    out[0] = 0;
    const char *p = body;
    while ((p = ci_strstr(p, "<title")) != NULL) {
        const char *gt = strchr(p, '>');
        if (!gt) return;
        const char *end = ci_strstr(gt + 1, "</title>");
        if (!end) return;
        char raw[1024];
        size_t n = (size_t)(end - (gt + 1));
        if (n >= sizeof raw) n = sizeof raw - 1;
        memcpy(raw, gt + 1, n); raw[n] = 0;
        char dec[2048]; decode_entities(raw, dec, sizeof dec);
        char norm[2048]; normalize_ws(dec, norm, sizeof norm);
        if (norm[0]) { snprintf(out, outsz, "%s", norm); return; }
        p = end + 8;
    }
}

static void strip_ignored(char *s) {
    /* remove comments and script/style/noscript/template blocks in place */
    char *w = s;
    char *p = s;
    while (*p) {
        if (p[0] == '<' && p[1] == '!') { /* comment or doctype */
            char *e = strstr(p, ">");
            if (!e) break;
            p = e + 1; continue;
        }
        if (p[0] == '<') {
            char name[16]; size_t nl = 0;
            char *q = p + 1;
            while (*q && isalpha((unsigned char)*q) && nl < sizeof name - 1) name[nl++] = *q++;
            name[nl] = 0;
            for (char *x = name; *x; x++) *x = (char)tolower((unsigned char)*x);
            if (is_skip_tag(name, nl)) {
                char close[24]; snprintf(close, sizeof close, "</%s", name);
                char *e = ci_strstr(q, close);
                if (!e) break;
                e = strchr(e, '>');
                p = e ? e + 1 : q;
                continue;
            }
        }
        *w++ = *p++;
    }
    *w = 0;
}

static void html_passages(const char *body, plist_t *l) {
    char *buf = strdup(body);
    if (!buf) return;
    strip_ignored(buf);
    char cur[8192]; size_t cl = 0; cur[0] = 0;
    char *p = buf;
    while (*p) {
        if (*p == '<') {
            char name[16]; size_t nl = 0;
            char *q = p + 1;
            if (*q == '/') q++;
            while (*q && isalpha((unsigned char)*q) && nl < sizeof name - 1) name[nl++] = *q++;
            name[nl] = 0;
            for (char *x = name; *x; x++) *x = (char)tolower((unsigned char)*x);
            if (is_block_tag(name, nl)) {
                if (cl > 0) { cur[cl] = 0; add_candidate(l, cur); cl = 0; cur[0] = 0; }
            }
            char *e = strchr(p, '>');
            p = e ? e + 1 : p + 1;
            continue;
        }
        if (cl + 1 < sizeof cur) cur[cl++] = *p;
        p++;
    }
    if (cl > 0) { cur[cl] = 0; add_candidate(l, cur); }
    free(buf);
}

/* ---------- JSON extraction (jsmn) ---------- */
static void json_passages(const char *body, plist_t *l) {
    jsmn_parser pr;
    jsmn_init(&pr);
    size_t n = jsmn_parse(&pr, body, strlen(body), NULL, 0);
    if (n <= 0) return;
    jsmntok_t *toks = calloc((size_t)n, sizeof *toks);
    if (!toks) return;
    jsmn_init(&pr);
    if (jsmn_parse(&pr, body, strlen(body), toks, (unsigned int)n) <= 0) { free(toks); return; }
    for (int i = 0; i < (int)n; i++) {
        if (toks[i].type != JSMN_STRING) continue;
        char tmp[4096];
        size_t len = (size_t)(toks[i].end - toks[i].start);
        if (len >= sizeof tmp) len = sizeof tmp - 1;
        memcpy(tmp, body + toks[i].start, len); tmp[len] = 0;
        add_candidate(l, tmp);
    }
    free(toks);
}

/* ---------- dedup + finalize ---------- */
static void dedup(plist_t *l) {
    char seen[256][17]; size_t ns = 0;
    size_t w = 0;
    for (size_t i = 0; i < l->n; i++) {
        char h[17]; text_hash(l->v[i], h);
        int dup = 0;
        for (size_t s = 0; s < ns; s++) if (strcmp(seen[s], h) == 0) { dup = 1; break; }
        if (dup) { free(l->v[i]); continue; }
        if (ns < 256) snprintf(seen[ns++], 17, "%s", h);
        l->v[w++] = l->v[i];
    }
    l->n = w;
}

/* ---------- XML extraction (reuse tag-based passage collection) ---------- */
static void xml_passages(const char *body, plist_t *l) {
    /* XML has no <p>/<li>; collect text nodes between tags. */
    char *buf = strdup(body);
    if (!buf) return;
    char cur[8192]; size_t cl = 0; cur[0] = 0;
    char *p = buf;
    while (*p) {
        if (*p == '<') {
            if (cl > 0) { cur[cl] = 0; add_candidate(l, cur); cl = 0; cur[0] = 0; }
            char *e = strchr(p, '>');
            p = e ? e + 1 : p + 1;
            continue;
        }
        if (cl + 1 < sizeof cur) cur[cl++] = *p;
        p++;
    }
    if (cl > 0) { cur[cl] = 0; add_candidate(l, cur); }
    free(buf);
}

/* ---------- CSV/TSV extraction (each row -> one passage) ---------- */
static void csv_passages(const char *body, plist_t *l) {
    char *buf = strdup(body);
    if (!buf) return;
    char *save = NULL;
    for (char *row = strtok_r(buf, "\r\n", &save); row; row = strtok_r(NULL, "\r\n", &save)) {
        /* join columns with ", " */
        char joined[8192]; size_t jl = 0; joined[0] = 0;
        char *rs = NULL;
        for (char *col = strtok_r(row, ",", &rs); col; col = strtok_r(NULL, ",", &rs)) {
            char dec[2048]; decode_entities(col, dec, sizeof dec);
            char norm[2048]; normalize_ws(dec, norm, sizeof norm);
            int w = snprintf(joined + jl, sizeof joined - jl, "%s%s", jl ? ", " : "", norm);
            if (w > 0) jl += (size_t)w;
            if (jl >= sizeof joined - 1) break;
        }
        add_candidate(l, joined);
    }
    free(buf);
}

/* ---------- plain text extraction (paragraph per blank-line block) ---------- */
static void text_passages(const char *body, plist_t *l) {
    char *buf = strdup(body);
    if (!buf) return;
    char cur[8192]; size_t cl = 0; cur[0] = 0;
    for (char *p = buf; ; p++) {
        if (*p == '\n' || *p == '\0') {
            if (cl > 0) { cur[cl] = 0; add_candidate(l, cur); cl = 0; cur[0] = 0; }
            if (*p == '\0') break;
        } else if (cl + 1 < sizeof cur) cur[cl++] = *p;
    }
    free(buf);
}

/* ---------- capability-based dispatch ---------- */
int extract_content_ex(const char *media_type,
                       const unsigned char *body, size_t len,
                       extract_result_t *out,
                       int *parse_status, const char **parse_note) {
    memset(out, 0, sizeof *out);
    if (parse_status) *parse_status = 0;
    if (parse_note) *parse_note = "";

    char *buf = malloc(len + 1);
    if (!buf) { if (parse_status) *parse_status = 3; return -1; }
    memcpy(buf, body, len); buf[len] = 0;

    plist_t l = {0};
    int kind = extract_classify(media_type);
    switch (kind) {
        case 0: { /* html */
            char title[1024]; extract_title(buf, title, sizeof title);
            if (title[0]) out->title = strdup(title);
            html_passages(buf, &l);
            break;
        }
        case 1: json_passages(buf, &l); break;   /* json */
        case 3: xml_passages(buf, &l); break;     /* xml */
        case 4: csv_passages(buf, &l); break;     /* csv/tsv */
        case 5: text_passages(buf, &l); break;    /* text */
        case 6: /* pdf: no built-in extractor; keep raw, mark unsupported */
            if (parse_status) *parse_status = 1;
            if (parse_note) *parse_note = "pdf extraction unavailable";
            break;
        case 7: /* binary */
            if (parse_status) *parse_status = 2;
            if (parse_note) *parse_note = "binary content";
            break;
        default: /* other */
            if (parse_status) *parse_status = 1;
            if (parse_note) *parse_note = "unsupported content type";
            break;
    }
    free(buf);

    dedup(&l);
    out->passages = l.v;
    out->passage_count = l.n;
    return 0;
}

int extract_content(const char *media_type, const unsigned char *body, size_t len,
                    extract_result_t *out) {
    return extract_content_ex(media_type, body, len, out, NULL, NULL);
}

void extract_result_free(extract_result_t *r) {
    if (!r) return;
    free(r->title);
    for (size_t i = 0; i < r->passage_count; i++) free(r->passages[i]);
    free(r->passages);
    memset(r, 0, sizeof *r);
}