#include "jsmn.h"

static jsmntok_t *alloc_tok(jsmn_parser *p, jsmntok_t *t, size_t n) {
    if (p->toknext >= n) return NULL;
    jsmntok_t *tok = &t[p->toknext++];
    tok->start = tok->end = -1; tok->size = 0;
    return tok;
}
static void fill(jsmntok_t *t, jsmntype_t ty, int s, int e) {
    t->type = ty; t->start = s; t->end = e; t->size = 0;
}

void jsmn_init(jsmn_parser *p) { p->pos = 0; p->toknext = 0; p->toksuper = -1; }

static int parse_prim(jsmn_parser *p, const char *js, size_t len,
                      jsmntok_t *toks, size_t n) {
    int start = p->pos;
    for (; p->pos < len && js[p->pos]; p->pos++) {
        char c = js[p->pos];
        if (c=='\t'||c=='\r'||c=='\n'||c==' '||c==','||c==']'||c=='}'||c==':')
            goto found;
        if ((unsigned char)c < 32 || (unsigned char)c >= 127) {
            p->pos = start; return JSMN_ERROR_INVAL;
        }
    }
found:
    if (!toks) { p->pos = start; return 0; }
    {
        jsmntok_t *tok = alloc_tok(p, toks, n);
        if (!tok) { p->pos = start; return JSMN_ERROR_NOMEM; }
        fill(tok, JSMN_PRIMITIVE, start, p->pos);
    }
    p->pos--;   /* outer loop ++ lands back on the delimiter */
    return 0;
}

static int parse_str(jsmn_parser *p, const char *js, size_t len,
                     jsmntok_t *toks, size_t n) {
    int start = p->pos;
    p->pos++;
    for (; p->pos < len && js[p->pos]; p->pos++) {
        char c = js[p->pos];
        if (c == '\"') {
            if (toks) {
                jsmntok_t *tok = alloc_tok(p, toks, n);
                if (!tok) { p->pos = start; return JSMN_ERROR_NOMEM; }
                fill(tok, JSMN_STRING, start+1, p->pos);
            }
            /* p->pos is on the closing quote; the outer loop's ++
               will advance past it.  Do NOT decrement here. */
            return 0;
        }
        if (c == '\\' && p->pos + 1 < len) {
            p->pos++;
            char e = js[p->pos];
            if (e=='\"'||e=='/'||e=='\\'||e=='b'||e=='f'||e=='r'||e=='n'||e=='t')
                continue;
            if (e == 'u') {
                p->pos++;
                for (int i = 0; i < 4 && p->pos < len; i++, p->pos++)
                    if (!((js[p->pos]>='0'&&js[p->pos]<='9') ||
                          (js[p->pos]>='a'&&js[p->pos]<='f') ||
                          (js[p->pos]>='A'&&js[p->pos]<='F'))) {
                        p->pos = start; return JSMN_ERROR_INVAL;
                    }
                p->pos--;   /* outer loop ++ lands on char after last hex */
                continue;
            }
            p->pos = start; return JSMN_ERROR_INVAL;
        }
    }
    p->pos = start;
    return JSMN_ERROR_PART;
}

int jsmn_parse(jsmn_parser *p, const char *js, size_t len,
               jsmntok_t *toks, unsigned int n) {
    int count = (int)p->toknext;
    for (; p->pos < len && js[p->pos]; p->pos++) {
        char c = js[p->pos];
        switch (c) {
        case '{': case '[': {
            count++;
            if (!toks) break;
            {
                jsmntok_t *tok = alloc_tok(p, toks, n);
                if (!tok) return JSMN_ERROR_NOMEM;
                if (p->toksuper != -1) toks[p->toksuper].size++;
                tok->type  = (c=='{' ? JSMN_OBJECT : JSMN_ARRAY);
                tok->start = p->pos;
                p->toksuper = p->toknext - 1;
            }
            break;
        }
        case '}': case ']': {
            if (!toks) break;
            jsmntype_t ty = (c=='}' ? JSMN_OBJECT : JSMN_ARRAY);
            int i;
            for (i = p->toknext - 1; i >= 0; i--) {
                if (toks[i].start != -1 && toks[i].end == -1) {
                    if (toks[i].type != ty) return JSMN_ERROR_INVAL;
                    toks[i].end = p->pos + 1;
                    p->toksuper = -1;
                    break;
                }
            }
            if (i == -1) return JSMN_ERROR_INVAL;
            for (; i >= 0; i--)
                if (toks[i].start != -1 && toks[i].end == -1) {
                    p->toksuper = i; break;
                }
            break;
        }
        case '\"': {
            int r = parse_str(p, js, len, toks, n);
            if (r < 0) return r;
            count++;
            if (toks && p->toksuper != -1) toks[p->toksuper].size++;
            break;
        }
        case '\t': case '\r': case '\n': case ' ': break;
        case ':': p->toksuper = p->toknext - 1; break;
        case ',': {
            if (toks && p->toksuper != -1 &&
                toks[p->toksuper].type != JSMN_ARRAY &&
                toks[p->toksuper].type != JSMN_OBJECT) {
                for (int i = p->toknext - 1; i >= 0; i--)
                    if ((toks[i].type == JSMN_ARRAY ||
                         toks[i].type == JSMN_OBJECT) &&
                        toks[i].start != -1 && toks[i].end == -1) {
                        p->toksuper = i; break;
                    }
            }
            break;
        }
        default: {
            int r = parse_prim(p, js, len, toks, n);
            if (r < 0) return r;
            count++;
            if (toks && p->toksuper != -1) toks[p->toksuper].size++;
            break;
        }
        }
    }
    if (toks) for (int i = p->toknext - 1; i >= 0; i--)
        if (toks[i].start != -1 && toks[i].end == -1) return JSMN_ERROR_PART;
    return count;
}