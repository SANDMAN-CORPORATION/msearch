#include "search_provider.h"
#include <string.h>
#include <strings.h>

int search_host_matches(const char *pattern, const char *host) {
    if (!pattern || !host) return 0;
    size_t pl = strlen(pattern);
    size_t hl = strlen(host);
    if (pl == 0 || hl < pl) return 0;
    if (strncasecmp(host + hl - pl, pattern, pl) != 0) return 0;
    if (hl == pl) return 1;
    return host[hl - pl - 1] == '.';
}

int search_host_allowed(const char *host,
                        const char * const *include_hosts,
                        size_t include_count,
                        const char * const *exclude_hosts,
                        size_t exclude_count) {
    const char *h = host ? host : "";
    for (size_t i = 0; i < exclude_count; i++)
        if (search_host_matches(exclude_hosts[i], h)) return 0;
    if (include_count == 0) return 1;
    for (size_t i = 0; i < include_count; i++)
        if (search_host_matches(include_hosts[i], h)) return 1;
    return 0;
}