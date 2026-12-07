#include "json.h"
#include "jsmn.h"
#include <stdlib.h>
#include <string.h>

int json_span(const jsmntok_t *t, int n, int idx) {
    if (idx < 0 || idx >= n) return 0;
    if (t[idx].type == JSMN_OBJECT) {
        int i = idx + 1;
        for (int m = 0; m < t[idx].size && i < n; m++) {
            int ks = json_span(t, n, i); if (ks == 0) ks = 1; i += ks;
            int vs = json_span(t, n, i); if (vs == 0) vs = 1; i += vs;
        }
        return i - idx;
    }
    if (t[idx].type == JSMN_ARRAY) {
        int i = idx + 1;
        for (int m = 0; m < t[idx].size && i < n; m++) {
            int es = json_span(t, n, i); if (es == 0) es = 1; i += es;
        }
        return i - idx;
    }
    return 1;
}

/* jget: top-level key lookup, raw undecoded value. */
int jget(const char *js, size_t len, const char *key, char *out, size_t cap) {
    out[0] = 0;
    jsmn_parser pr;
    jsmn_init(&pr);
    int n = jsmn_parse(&pr, js, len, NULL, 0);
    if (n <= 0) return 0;
    jsmntok_t *toks = calloc((size_t)n, sizeof *toks);
    if (!toks) return 0;
    jsmn_init(&pr);
    if (jsmn_parse(&pr, js, len, toks, (unsigned int)n) <= 0) { free(toks); return 0; }
    int found = 0;
    if (toks[0].type == JSMN_OBJECT) {
        int i = 1;
        int members = toks[0].size;
        size_t klen = strlen(key);
        for (int m = 0; m < members && i + 1 < n; m++) {
            jsmntok_t *k = &toks[i], *v = &toks[i + 1];
            int advance = 1 + json_span(toks, n, i + 1);
            if (k->type == JSMN_STRING && (size_t)(k->end - k->start) == klen &&
                strncmp(js + k->start, key, klen) == 0) {
                if (v->type == JSMN_STRING || v->type == JSMN_PRIMITIVE) {
                    size_t vl = (size_t)(v->end - v->start);
                    if (vl >= cap) vl = cap - 1;
                    memcpy(out, js + v->start, vl);
                    out[vl] = 0;
                    found = 1;
                }
                break;
            }
            i += advance;
        }
    }
    free(toks);
    return found;
}

/* UTF-8 encode a codepoint. Returns bytes written (1-4) or 0 on invalid. */
static int utf8_encode(unsigned int cp, char *dst) {
    if (cp < 0x80) { dst[0] = (char)cp; return 1; }
    if (cp < 0x800) { dst[0] = (char)(0xC0 | (cp >> 6)); dst[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { dst[0] = (char)(0xE0 | (cp >> 12)); dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); dst[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    if (cp < 0x110000) { dst[0] = (char)(0xF0 | (cp >> 18)); dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); dst[3] = (char)(0x80 | (cp & 0x3F)); return 4; }
    return 0;
}

int json_decode_string(const char *src, size_t len, char *dst, size_t dstcap) {
    /* src points at the opening quote? We expect raw bytes BETWEEN quotes.
       Accept either: if first char is '"', skip it. */
    size_t i = 0;
    if (len > 0 && src[0] == '"') { src++; if (len) len--; }
    size_t o = 0;
    while (i < len) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"') break; /* end of string */
        if (c == '\\') {
            if (i + 1 >= len) return 0;
            char e = src[i + 1];
            switch (e) {
                case '"': case '\\': case '/':
                    if (o + 1 >= dstcap) return 0;
                    dst[o++] = e; i += 2; break;
                case 'b': if (o + 1 >= dstcap) return 0; dst[o++] = '\b'; i += 2; break;
                case 'f': if (o + 1 >= dstcap) return 0; dst[o++] = '\f'; i += 2; break;
                case 'n': if (o + 1 >= dstcap) return 0; dst[o++] = '\n'; i += 2; break;
                case 'r': if (o + 1 >= dstcap) return 0; dst[o++] = '\r'; i += 2; break;
                case 't': if (o + 1 >= dstcap) return 0; dst[o++] = '\t'; i += 2; break;
                case 'u': {
                    if (i + 5 >= len) return 0; /* need \uXXXX */
                    /* Actually need i+6 <= len (5 chars after backslash: uXXXX) */
                    if (i + 6 > len) return 0;
                    unsigned int cp = 0;
                    for (int k = 0; k < 4; k++) {
                        char ch = src[i + 2 + k];
                        int v = -1;
                        if (ch >= '0' && ch <= '9') v = ch - '0';
                        else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
                        else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
                        if (v < 0) return 0;
                        cp = (cp << 4) | (unsigned int)v;
                    }
                    /* surrogate pairs */
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (i + 12 > len) return 0;
                        if (src[i + 6] != '\\' || src[i + 7] != 'u') return 0;
                        unsigned int cp2 = 0;
                        for (int k = 0; k < 4; k++) {
                            char ch = src[i + 8 + k];
                            int v = -1;
                            if (ch >= '0' && ch <= '9') v = ch - '0';
                            else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
                            else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
                            if (v < 0) return 0;
                            cp2 = (cp2 << 4) | (unsigned int)v;
                        }
                        if (cp2 < 0xDC00 || cp2 > 0xDFFF) return 0;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (cp2 - 0xDC00);
                        i += 12;
                    } else {
                        i += 6;
                    }
                    int wb = utf8_encode(cp, dst + o);
                    if (wb == 0) return 0;
                    if (o + (size_t)wb >= dstcap) return 0;
                    o += (size_t)wb;
                    break;
                }
                default: return 0;
            }
        } else {
            if (c < 0x20) return 0; /* unescaped control char invalid */
            if (o + 1 >= dstcap) return 0;
            dst[o++] = (char)c;
            i++;
        }
    }
    if (o >= dstcap) return 0;
    dst[o] = 0;
    return 1;
}
