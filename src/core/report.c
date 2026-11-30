#include "report.h"
#include "ms_compat.h"
#include <stdio.h>
#include <time.h>

int report_write(const char *session_id, int queries, int sources,
                 const char *dataset, const char *highlights) {
    char dir[] = ".devx/reports";
    mkdir(dir, 0700);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.md", dir, session_id ? session_id : "session");
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    time_t t = time(NULL);
    char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%d %H:%M", localtime(&t));
    fprintf(f, "# msearch session report — %s\n\n", session_id ? session_id : "session");
    fprintf(f, "Generated: %s\n\n", ts);
    fprintf(f, "- Queries: %d\n", queries);
    fprintf(f, "- Sources: %d\n", sources);
    fprintf(f, "- Dataset: %s\n\n", dataset ? dataset : "(default)");
    if (highlights && highlights[0]) fprintf(f, "## Highlights\n\n%s\n", highlights);
    else fprintf(f, "_No highlights._\n");
    fclose(f);
    return 0;
}