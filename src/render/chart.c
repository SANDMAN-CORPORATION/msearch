#include "render.h"
#include <stdio.h>
#include <string.h>

static const char *BLOCKS = "▁▂▃▄▅▆▇█"; /* 8 levels */

void sparkline(const double *vals, int n, char *out, size_t outsz) {
    size_t j = 0;
    if (n <= 0) { out[0] = 0; return; }
    double mn = vals[0], mx = vals[0];
    for (int i = 1; i < n; i++) { if (vals[i] < mn) mn = vals[i]; if (vals[i] > mx) mx = vals[i]; }
    double range = mx - mn;
    for (int i = 0; i < n && j + 5 < outsz; i++) {
        int lvl = range > 0 ? (int)((vals[i] - mn) / range * 7.0) : 0;
        if (lvl < 0) lvl = 0; if (lvl > 7) lvl = 7;
        /* BLOCKS is UTF-8 (3 bytes each) */
        out[j++] = (char)0xE2; out[j++] = (char)0x96; out[j++] = (char)0x80 + lvl;
    }
    out[j] = 0;
}

void bar_chart(const char *label, double val, double max, int width, char *out, size_t outsz) {
    int filled = max > 0 ? (int)(val / max * width) : 0;
    if (filled < 0) filled = 0; if (filled > width) filled = width;
    size_t j = 0;
    j += (size_t)snprintf(out + j, outsz - j, "%-20s ", label);
    for (int i = 0; i < filled && j + 4 < outsz; i++) { out[j++]=(char)0xE2; out[j++]=(char)0x96; out[j++]=(char)0x88; }
    snprintf(out + j, outsz - j, " %.0f", val);
}