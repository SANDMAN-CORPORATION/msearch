#include "tips.h"
#include <stdio.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    tips_stats_t st = { 10, 3, 100, 4096, 2 };
    CK(tips_for("add", &st) != NULL, "add tip");
    CK(tips_for("crawl", &st) != NULL, "crawl tip");
    CK(tips_for("search", &st) != NULL, "search tip");
    CK(tips_for("export", &st) != NULL, "export tip");
    CK(tips_for("collections", &st) != NULL, "collections tip");
    CK(tips_for("empty", &st) != NULL, "empty tip");
    CK(tips_for("bogus", &st) == NULL, "bogus -> NULL");
    CK(tips_emit(stdout, "add", &st, 1) == 0, "suppressed emit");
    CK(tips_lesson("collect", stdout) == 0, "lesson collect");
    CK(tips_lesson("bogus", stdout) == 1, "lesson bogus");
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_tips: ok\n");
    return 0;
}