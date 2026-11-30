#ifndef MSEARCH_NET_H
#define MSEARCH_NET_H

/* Returns 1 if online, 0 if offline. Cached for a few seconds. */
int net_online(void);

/* Force a re-probe on next call. */
void net_reset(void);

#endif