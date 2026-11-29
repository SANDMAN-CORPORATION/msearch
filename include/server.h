#ifndef MSEARCH_SERVER_H
#define MSEARCH_SERVER_H

/* Local HTTP server (M8). Returns process exit code. */
int http_serve(const char *mem_path, int port, volatile int *cancel);

#endif