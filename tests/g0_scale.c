#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sqlite3.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static long peak_rss_kb(void) {
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;    /* Linux/Termux: kilobytes */
}

static long file_bytes(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (long)st.st_size;
}

/* Vocabulary mixing plain words and technical identifiers so the
   tokenizer is actually exercised. */
static const char *VOCAB[] = {
    "wasi", "component", "model", "webassembly", "wasm", "interface",
    "system", "module", "instance", "resource", "type", "function",
    "runtime", "sandbox", "capability", "specification", "design",
    "implementation", "abstract", "concrete", "binding", "virtual",
    "memory", "engine", "compile", "target", "native", "byte", "code",
    "operate", "process", "thread", "asynchronous", "synchronous",
    "protocol", "network", "socket", "stream", "buffer", "pointer",
    "reference", "dependency", "package", "version", "release",
    "stable", "unstable", "preview", "draft", "final", "approved",
    "proposal", "feature", "behavior", "semantic", "syntax",
    "performance", "security", "isolation", "protection", "boundary",
    "wrapper", "adapter", "bridge", "framework", "library", "toolchain",
    "compiler", "linker", "loader", "symbol", "section", "segment",
    "offset", "address", "register", "instruction", "operation",
    "control", "flow", "branch", "loop", "recursion", "iteration",
    "component-model", "component_model", "wasi.preview1", "wasm32-wasi"
};
#define NVOCAB ((int)(sizeof VOCAB / sizeof VOCAB[0]))

static uint64_t rng_state = 0x123456789abcdef0ULL;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 32);
}

static char *make_passage(int target_words) {
    size_t cap = 32 + (size_t)target_words * 32;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    size_t off = 0;
    int words = 0;
    while (words < target_words && off + 32 < cap) {
        const char *w = VOCAB[rng() % NVOCAB];
        size_t wl = strlen(w);
        if (off + wl + 3 >= cap) break;
        if (words > 0) buf[off++] = ' ';
        memcpy(buf + off, w, wl);
        off += wl;
        words++;
        if ((rng() % 12) == 0) buf[off++] = '.';
    }
    buf[off] = 0;
    return buf;
}

static int create_schema(sqlite3 *db) {
    /* Matches M2 spec §16 with the corrected tokenchars (no dot). */
    const char *sql =
        "CREATE TABLE passage ("
        "  id INTEGER PRIMARY KEY,"
        "  page_id INTEGER NOT NULL,"
        "  ordinal INTEGER NOT NULL,"
        "  text TEXT NOT NULL,"
        "  text_hash TEXT NOT NULL"
        ");"
        "CREATE VIRTUAL TABLE passage_fts USING fts5("
        "  text,"
        "  content='',"
        "  contentless_delete=1,"
        "  tokenize = 'unicode61 tokenchars ''_-'''"
        ");";
    char *err = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "schema: %s\n", err ? err : "?");
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

static int insert_passages(sqlite3 *db, int count, int words_per,
                           int64_t *out_ms, int *inserted) {
    sqlite3_stmt *ins_p = NULL, *ins_f = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO passage(page_id,ordinal,text,text_hash) VALUES(1,?,?,?)",
        -1, &ins_p, NULL) != SQLITE_OK) return -1;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO passage_fts(rowid,text) VALUES(?,?)",
        -1, &ins_f, NULL) != SQLITE_OK) {
        sqlite3_finalize(ins_p); return -1;
    }
    sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    int64_t t0 = now_ms();
    int n = 0;
    for (int i = 0; i < count; i++) {
        char *text = make_passage(words_per);
        if (!text) break;
        sqlite3_bind_int(ins_p, 1, i + 1);
        sqlite3_bind_text(ins_p, 2, text, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins_p, 3, "h", -1, SQLITE_STATIC);
        if (sqlite3_step(ins_p) != SQLITE_DONE) { free(text); break; }
        int64_t pid = sqlite3_last_insert_rowid(db);
        sqlite3_reset(ins_p);

        sqlite3_bind_int64(ins_f, 1, pid);
        sqlite3_bind_text(ins_f, 2, text, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(ins_f) != SQLITE_DONE) { free(text); break; }
        sqlite3_reset(ins_f);

        free(text);
        n++;
    }
    *out_ms = now_ms() - t0;
    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    sqlite3_finalize(ins_p);
    sqlite3_finalize(ins_f);
    if (inserted) *inserted = n;
    return 0;
}

static int64_t measure_query(sqlite3 *db, const char *match, int k, int iters) {
    sqlite3_stmt *st = NULL;
    const char *sql =
        "SELECT rowid FROM passage_fts WHERE passage_fts MATCH ? "
        "ORDER BY bm25(passage_fts) ASC, rowid ASC LIMIT ?";
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
        fprintf(stderr, "prepare(%s): %s\n", match, sqlite3_errmsg(db));
        return -1;
    }
    int64_t worst = 0;
    for (int i = 0; i < iters; i++) {
        sqlite3_bind_text(st, 1, match, -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 2, k);
        int64_t t0 = now_ms();
        while (sqlite3_step(st) == SQLITE_ROW) { }
        int64_t dt = now_ms() - t0;
        if (dt > worst) worst = dt;
        sqlite3_reset(st);
    }
    sqlite3_finalize(st);
    return worst;
}

/* Returns -1 if dbstat is unavailable. */
static long table_bytes(sqlite3 *db, const char *name) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "SELECT COALESCE(SUM(pgsize),0) FROM dbstat "
        "WHERE name=? OR name LIKE ? || '_%'",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, name, -1, SQLITE_STATIC);
    long v = -1;
    if (sqlite3_step(st) == SQLITE_ROW)
        v = (long)sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return v;
}

static long sum_text_bytes(sqlite3 *db) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "SELECT COALESCE(SUM(LENGTH(text)),0) FROM passage",
        -1, &st, NULL) != SQLITE_OK) return -1;
    long v = -1;
    if (sqlite3_step(st) == SQLITE_ROW)
        v = (long)sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return v;
}

static void run_size(int n) {
    printf("--- %d passages ---\n", n);
    fflush(stdout);

    char dbpath[128];
    snprintf(dbpath, sizeof dbpath, "g0_scale_%d.db", n);
    unlink(dbpath);

    sqlite3 *db = NULL;
    if (sqlite3_open(dbpath, &db) != SQLITE_OK) {
        fprintf(stderr, "open: %s\n", sqlite3_errmsg(db));
        if (db) sqlite3_close(db);
        return;
    }
    sqlite3_exec(db, "PRAGMA journal_mode=DELETE",  NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA synchronous=NORMAL",   NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA temp_store=MEMORY",    NULL, NULL, NULL);

    if (create_schema(db) != 0) { sqlite3_close(db); unlink(dbpath); return; }

    int64_t ins_ms = 0;
    int inserted = 0;
    if (insert_passages(db, n, 150, &ins_ms, &inserted) != 0 || inserted == 0) {
        fprintf(stderr, "insert failed\n");
        sqlite3_close(db); unlink(dbpath); return;
    }

    sqlite3_exec(db, "ANALYZE", NULL, NULL, NULL);

    long total_bytes   = file_bytes(dbpath);
    long fts_bytes     = table_bytes(db, "passage_fts");
    long passage_bytes = table_bytes(db, "passage");
    long text_bytes    = sum_text_bytes(db);

    int64_t t_single = measure_query(db, "wasi",                     100, 20);
    int64_t t_and    = measure_query(db, "wasi AND component",       100, 20);
    int64_t t_phrase = measure_query(db, "\"component model\"",      100, 20);
    int64_t t_heavy  = measure_query(db,
        "wasi AND component AND model AND system AND interface "
        "AND \"component model\" AND \"system interface\" AND module",
        100, 20);

    long rss_kb = peak_rss_kb();

    printf("=== msearch M2-G0.2 synthetic scale ===\n");
    printf("passages:          %d\n", inserted);
    printf("avg words/passage: 150\n");
    printf("insert total:      %lld ms\n", (long long)ins_ms);
    printf("insert avg:        %.2f ms/passage\n",
           inserted > 0 ? (double)ins_ms / inserted : 0.0);
    printf("db bytes:          %ld\n", total_bytes);
    printf("passage bytes:     %ld\n", passage_bytes);
    printf("fts bytes:         %ld\n", fts_bytes);
    printf("corpus text bytes: %ld\n", text_bytes);
    if (text_bytes > 0 && fts_bytes >= 0)
        printf("fts/text ratio:    %.2f\n", (double)fts_bytes / text_bytes);
    printf("single-term:       %lld ms\n", (long long)t_single);
    printf("two-term AND:      %lld ms\n", (long long)t_and);
    printf("phrase:            %lld ms\n", (long long)t_phrase);
    printf("heavy 8-clause:    %lld ms\n", (long long)t_heavy);
    printf("peak RSS:          %ld KB\n", rss_kb);
    printf("\n");
    fflush(stdout);

    sqlite3_close(db);
    unlink(dbpath);
}

int main(void) {
    run_size(1000);
    run_size(10000);
    run_size(100000);
    return 0;
}