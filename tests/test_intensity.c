#include "intensity.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    CHECK(intensity_parse("low") == 0);
    CHECK(intensity_parse("medium") == 2);
    CHECK(intensity_parse("high") == 4);
    CHECK(intensity_parse("1") == 0);
    CHECK(intensity_parse("3") == 2);
    CHECK(intensity_parse("5") == 4);
    CHECK(intensity_parse(NULL) == 2);

    intensity_preset_t lo = intensity_preset(0);
    CHECK(lo.max_queries == 1 && lo.max_results == 5 && lo.sources == 3);
    CHECK(lo.depth == 1 && lo.max_pages == 50 && lo.threshold > 0.5);

    intensity_preset_t md = intensity_preset(2);
    CHECK(md.max_queries == 4 && md.max_results == 10 && md.sources == 8);
    CHECK(md.depth == 3 && md.max_pages == 200);

    intensity_preset_t hi = intensity_preset(4);
    CHECK(hi.max_queries == 6 && hi.max_results == 20 && hi.sources == 20);
    CHECK(hi.depth == 5 && hi.max_pages == 1000 && hi.threshold < 0.25);

    printf(fails ? "test_intensity: %d failures\n" : "test_intensity: ok\n", fails);
    return fails ? 1 : 0;
}