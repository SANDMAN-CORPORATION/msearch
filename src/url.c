#include "url.h"
#include <curl/curl.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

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