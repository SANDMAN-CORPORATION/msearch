#include "collections.h"
#include "db.h"
#include <stdlib.h>
#include <string.h>

static long long coll_id(sqlite3 *h, const char *name) {
    sqlite3_stmt *st = NULL;
    long long id = 0;
    if (sqlite3_prepare_v2(h, "SELECT id FROM collection WHERE name=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return id;
}

int collection_current(sqlite3 *h, char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = 0;
    if (h && meta_get(h, "active_collection", out, cap) == 0 && out[0]) return 0;
    const char *env = getenv("MSEARCH_COLLECTION");
    if (env && env[0]) { snprintf(out, cap, "%s", env); return 0; }
    snprintf(out, cap, "default");
    return 0;
}

int collection_create(sqlite3 *h, const char *name) {
    if (!h || !name || !name[0]) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "INSERT OR IGNORE INTO collection(name,created_at) "
        "VALUES(?, CAST(strftime('%s','now') AS INTEGER))", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (sqlite3_changes(h) == 0) return 0; /* already existed */
    return (int)sqlite3_last_insert_rowid(h);
}

int collection_use(sqlite3 *h, const char *name) {
    if (!h || !name || !name[0]) return -1;
    if (coll_id(h, name) == 0) return -1;
    return meta_set(h, "active_collection", name);
}

int collection_label(sqlite3 *h, long long page_id, const char *name) {
    if (!h || page_id <= 0 || !name || !name[0]) return -1;
    long long cid = coll_id(h, name);
    if (cid == 0) {
        if (collection_create(h, name) <= 0) return -1;
        cid = coll_id(h, name);
    }
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "INSERT OR IGNORE INTO page_collection(page_id,collection_id) VALUES(?,?)",
        -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, page_id);
    sqlite3_bind_int64(st, 2, cid);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(h) > 0 ? 1 : 0;
}

int collection_unlabel(sqlite3 *h, long long page_id, const char *name) {
    if (!h || page_id <= 0 || !name) return -1;
    long long cid = coll_id(h, name);
    if (cid == 0) return 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "DELETE FROM page_collection WHERE page_id=? AND collection_id=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, page_id);
    sqlite3_bind_int64(st, 2, cid);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(h) > 0 ? 1 : 0;
}

int collection_rename(sqlite3 *h, const char *old_name, const char *new_name) {
    if (!h || !old_name || !new_name || !new_name[0]) return -1;
    if (coll_id(h, old_name) == 0) return -1;
    if (coll_id(h, new_name) != 0) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "UPDATE collection SET name=? WHERE name=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, new_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, old_name, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    char cur[256];
    if (meta_get(h, "active_collection", cur, sizeof cur) == 0 && strcmp(cur, old_name) == 0)
        meta_set(h, "active_collection", new_name);
    return 0;
}

int collection_delete(sqlite3 *h, const char *name) {
    if (!h || !name) return -1;
    long long cid = coll_id(h, name);
    if (cid == 0) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "DELETE FROM page_collection WHERE collection_id=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, cid);
    sqlite3_step(st);
    sqlite3_finalize(st);
    if (sqlite3_prepare_v2(h, "DELETE FROM collection WHERE id=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, cid);
    sqlite3_step(st);
    sqlite3_finalize(st);
    char cur[256];
    if (meta_get(h, "active_collection", cur, sizeof cur) == 0 && strcmp(cur, name) == 0)
        meta_set(h, "active_collection", "default");
    return 0;
}

int collections_list(sqlite3 *h, FILE *out) {
    if (!h || !out) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT c.name, (SELECT COUNT(*) FROM page_collection pc WHERE pc.collection_id=c.id) "
        "FROM collection c ORDER BY c.name", -1, &st, NULL) != SQLITE_OK)
        return -1;
    char cur[256]; collection_current(h, cur, sizeof cur);
    fprintf(out, "COLLECTION      PAGES   ACTIVE\n");
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(st, 0);
        int pages = sqlite3_column_int(st, 1);
        fprintf(out, "%-15s %-7d %s\n", name, pages, strcmp(name, cur) == 0 ? "✓" : "");
    }
    sqlite3_finalize(st);
    return 0;
}

int collection_stats(sqlite3 *h, const char *name, FILE *out) {
    if (!h || !out || !name) return -1;
    sqlite3_stmt *st = NULL;
    const char *q =
        "SELECT (SELECT COUNT(*) FROM page_collection pc JOIN collection c ON c.id=pc.collection_id "
        "          WHERE c.name=?), "
        "       (SELECT COUNT(DISTINCT d.host) FROM page_collection pc "
        "          JOIN collection c ON c.id=pc.collection_id "
        "          JOIN page p ON p.id=pc.page_id JOIN link l ON l.id=p.link_id "
        "          JOIN source s ON s.id=l.source_id JOIN domain d ON d.id=s.domain_id "
        "          WHERE c.name=?), "
        "       (SELECT COUNT(*) FROM page_collection pc JOIN collection c ON c.id=pc.collection_id "
        "          JOIN passage pg ON pg.page_id=pc.page_id WHERE c.name=?), "
        "       (SELECT COALESCE(SUM(p.bytes),0) FROM page_collection pc "
        "          JOIN collection c ON c.id=pc.collection_id JOIN page p ON p.id=pc.page_id "
        "          WHERE c.name=?)";
    if (sqlite3_prepare_v2(h, q, -1, &st, NULL) != SQLITE_OK) return -1;
    for (int i = 1; i <= 4; i++) sqlite3_bind_text(st, i, name, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) {
        long long pages = sqlite3_column_int64(st, 0);
        long long hosts = sqlite3_column_int64(st, 1);
        long long passages = sqlite3_column_int64(st, 2);
        long long bytes = sqlite3_column_int64(st, 3);
        fprintf(out, "collection: %s\n", name);
        fprintf(out, "  pages     %lld\n", pages);
        fprintf(out, "  hosts     %lld\n", hosts);
        fprintf(out, "  passages  %lld\n", passages);
        fprintf(out, "  bytes     %lld\n", bytes);
    }
    sqlite3_finalize(st);
    return 0;
}