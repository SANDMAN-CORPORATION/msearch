#include "render.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CK(c) do { if(!(c)){printf("FAIL %d %s\n",__LINE__,#c);fails++;} } while(0)

int main(void) {
    double v[] = {1, 3, 2, 5, 4, 8, 7};
    char sp[128];
    sparkline(v, 7, sp, sizeof sp);
    CK(strlen(sp) > 0);

    char bar[256];
    bar_chart("example.com", 5, 10, 20, bar, sizeof bar);
    CK(strstr(bar, "example.com") != NULL);

    printf(fails ? "test_chart: %d failures\n" : "test_chart: ok\n", fails);
    return fails ? 1 : 0;
}