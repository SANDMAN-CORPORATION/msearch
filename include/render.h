#ifndef MSEARCH_RENDER_H
#define MSEARCH_RENDER_H
#include <stddef.h>

/* Render a sparkline (Unicode bars) into out (NUL-terminated). */
void sparkline(const double *vals, int n, char *out, size_t outsz);

/* Render a horizontal bar: "label ████ 42". */
void bar_chart(const char *label, double val, double max, int width, char *out, size_t outsz);

#endif