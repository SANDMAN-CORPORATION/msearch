#include "url.h"
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#ifdef HAVE_LIBPSL
#include <libpsl.h>
#endif

static const char *TRACKING[] = {
    "utm_source","utm_medium","utm_campaign","utm_term","utm_content",
    "gclid","fbclid","mc_cid","mc_eid",
    NULL
};

static int is_tracking(const char *key, size_t klen) {
    for (int i = 0; TRACKING[i]; i++) {
        size_t l = strlen(TRACKING[i]);
        if (l == klen && strncasecmp(key, TRACKING[i], l) == 0) return 1;
    }
    return 0;
}

static void ascii_lower(char *s) {
    for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32;
}

/* Returns 0 on success, -1 on any failure. Never partially writes out. */
int url_canonicalize(const char *in, char *out, size_t outsz) {
    if (!in || !out || outsz == 0) return -1;
    CURLU *h = curl_url();
    if (!h) return -1;
    int rc = -1;

    if (curl_url_set(h, CURLUPART_URL, in, 0) != CURLUE_OK) goto done;

    /* Scheme: must be http or https; force lowercase explicitly so we do
       not depend on libcurl version behaviour. */
    char *scheme = NULL;
    if (curl_url_get(h, CURLUPART_SCHEME, &scheme, 0) != CURLUE_OK) goto done;
    ascii_lower(scheme);
    if (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0) {
        curl_free(scheme); goto done;
    }
    curl_url_set(h, CURLUPART_SCHEME, scheme, 0);
    curl_free(scheme);

    /* Host: force lowercase explicitly. */
    char *host = NULL;
    if (curl_url_get(h, CURLUPART_HOST, &host, 0) == CURLUE_OK && host) {
        ascii_lower(host);
        curl_url_set(h, CURLUPART_HOST, host, 0);
        curl_free(host);
    }

    /* Fragment: unconditional removal. */
    curl_url_set(h, CURLUPART_FRAGMENT, NULL, 0);

    /* Query: strip known tracking parameters. */
    char *q = NULL;
    if (curl_url_get(h, CURLUPART_QUERY, &q, 0) == CURLUE_OK && q && q[0]) {
        size_t qlen = strlen(q);
        char *buf = malloc(qlen + 1);
        if (buf) {
            size_t bl = 0; int first = 1;
            const char *p = q;
            while (*p) {
                const char *amp = strchr(p, '&');
                size_t seg = amp ? (size_t)(amp - p) : strlen(p);
                const char *eq = memchr(p, '=', seg);
                size_t klen = eq ? (size_t)(eq - p) : seg;
                if (!is_tracking(p, klen)) {
                    if (!first) buf[bl++] = '&';
                    memcpy(buf + bl, p, seg);
                    bl += seg;
                    first = 0;
                }
                if (!amp) break;
                p = amp + 1;
            }
            buf[bl] = 0;
            if (bl == 0) curl_url_set(h, CURLUPART_QUERY, NULL, 0);
            else         curl_url_set(h, CURLUPART_QUERY, buf, 0);
            free(buf);
        }
        curl_free(q);
    }

    char *full = NULL;
    if (curl_url_get(h, CURLUPART_URL, &full, CURLU_NO_DEFAULT_PORT) != CURLUE_OK)
        goto done;
    size_t fl = strlen(full);
    if (fl >= outsz) { curl_free(full); goto done; }
    memcpy(out, full, fl + 1);
    curl_free(full);
    rc = 0;

done:
    curl_url_cleanup(h);
    return rc;
}

/* ---------- registrable domain (eTLD+1) ---------- */

static const char *MULTI_SUFFIX[] = {
    "co.uk","org.uk","ac.uk","gov.uk","com.au","net.au","org.au","co.jp","co.nz",
    "co.za","com.br","com.cn","com.mx","co.in","co.kr","com.sg","com.hk", NULL
};

static const char *last_dot_before(const char *start, const char *p) {
    for (const char *q = p - 1; q >= start; q--) if (*q == '.') return q;
    return NULL;
}

void url_registrable_domain(const char *host, char *out, size_t outsz) {
    if (!host || !out || outsz == 0) return;
#ifdef HAVE_LIBPSL
    const char *d = psl_registrable_domain(psl_builtin(), host);
    if (d && d[0]) { snprintf(out, outsz, "%s", d); return; }
#endif
    /* Fallback: fail closed (return full host) unless a registrable domain is
       confidently identified. */
    const char *dot1 = strrchr(host, '.');
    if (!dot1) { snprintf(out, outsz, "%s", host); return; }
    const char *last_label = dot1 + 1;
    const char *prev_dot = last_dot_before(host, dot1);
    const char *suffix_start = last_label;
    if (prev_dot) {
        size_t two_len = strlen(prev_dot + 1);
        for (int i = 0; MULTI_SUFFIX[i]; i++) {
            size_t sl = strlen(MULTI_SUFFIX[i]);
            if (sl == two_len && strcasecmp(prev_dot + 1, MULTI_SUFFIX[i]) == 0) {
                suffix_start = prev_dot + 1;   /* include the multi-label suffix */
                break;
            }
        }
    }
    const char *d1 = last_dot_before(host, suffix_start);
    if (!d1) { snprintf(out, outsz, "%s", host); return; }   /* not enough labels */
    const char *d2 = last_dot_before(host, d1);
    const char *reg = d2 ? d2 + 1 : host;
    snprintf(out, outsz, "%s", reg);
}

/* ---------- relative reference resolution (RFC 3986 §5.2) ---------- */

static void normalize_path(const char *path, char *out, size_t outsz) {
    char tmp[2048];
    snprintf(tmp, sizeof tmp, "%s", path);
    int absolute = (tmp[0] == '/');
    char *segs[256]; int nseg = 0;
    char *save = NULL;
    for (char *tok = strtok_r(tmp, "/", &save); tok; tok = strtok_r(NULL, "/", &save)) {
        if (strcmp(tok, ".") == 0) continue;
        if (strcmp(tok, "..") == 0) { if (nseg > 0) nseg--; continue; }
        if (nseg < 256) segs[nseg++] = tok;
    }
    size_t o = 0; out[0] = 0;
    if (absolute && o + 1 < outsz) out[o++] = '/';
    for (int i = 0; i < nseg; i++) {
        size_t l = strlen(segs[i]);
        if (o + l + 2 >= outsz) break;
        memcpy(out + o, segs[i], l); o += l;
        if (i + 1 < nseg) out[o++] = '/';
    }
    out[o] = 0;
    if (o == 0) snprintf(out, outsz, absolute ? "/" : "");
}

int url_resolve(const char *base, const char *rel, char *out, size_t outsz) {
    if (!base || !rel || !out || outsz == 0) return -1;

    /* Absolute reference (has a scheme). */
    if (strstr(rel, "://")) return url_canonicalize(rel, out, outsz);

    const char *se = strstr(base, "://");
    if (!se) return -1;
    char scheme[16] = {0};
    size_t sl = (size_t)(se - base);
    if (sl >= sizeof scheme) sl = sizeof scheme - 1;
    memcpy(scheme, base, sl); scheme[sl] = 0;

    /* Network-path reference: //host/path */
    if (rel[0] == '/' && rel[1] == '/') {
        char full[2048];
        snprintf(full, sizeof full, "%s:%s", scheme, rel);
        return url_canonicalize(full, out, outsz);
    }

    const char *auth_start = se + 3;
    const char *path_start = strchr(auth_start, '/');
    char authority[1024] = {0};
    if (path_start) {
        size_t al = (size_t)(path_start - auth_start);
        if (al >= sizeof authority) al = sizeof authority - 1;
        memcpy(authority, auth_start, al); authority[al] = 0;
    } else {
        snprintf(authority, sizeof authority, "%s", auth_start);
    }
    char basepath[2048] = "/";
    if (path_start) snprintf(basepath, sizeof basepath, "%s", path_start);

    /* Strip query/fragment from the reference for path merging. */
    char relp[2048];
    snprintf(relp, sizeof relp, "%s", rel);
    char *cut = strpbrk(relp, "?#");
    if (cut) *cut = 0;

    char merged[4096];
    if (relp[0] == '/') {
        snprintf(merged, sizeof merged, "%s", relp);
    } else if (relp[0] == 0) {
        char bp[2048];
        snprintf(bp, sizeof bp, "%s", basepath);
        char *qq = strpbrk(bp, "?#");
        if (qq) *qq = 0;
        snprintf(merged, sizeof merged, "%s", bp);
    } else {
        char dir[2048];
        snprintf(dir, sizeof dir, "%s", basepath);
        char *slash = strrchr(dir, '/');
        if (slash) slash[1] = 0; else snprintf(dir, sizeof dir, "/");
        snprintf(merged, sizeof merged, "%s%s", dir, relp);
    }

    char norm[2048];
    normalize_path(merged, norm, sizeof norm);

    char full[4096];
    snprintf(full, sizeof full, "%s://%s%s", scheme, authority, norm);
    /* Preserve the reference query (canonicalize strips tracking params). */
    const char *rq = strchr(rel, '?');
    if (rq) {
        char qbuf[1024];
        const char *amp = strchr(rq, '#');
        size_t ql = amp ? (size_t)(amp - rq) : strlen(rq);
        if (ql >= sizeof qbuf) ql = sizeof qbuf - 1;
        memcpy(qbuf, rq, ql); qbuf[ql] = 0;
        size_t fl = strlen(full);
        if (fl + ql < sizeof full) memcpy(full + fl, qbuf, ql + 1);
    }
    return url_canonicalize(full, out, outsz);
}