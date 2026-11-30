#ifndef MSEARCH_WORKER_H
#define MSEARCH_WORKER_H

/* Drain one URL from the queue (pop + crawl). Returns 1 if it did work, 0 if empty. */
int worker_run_once(void);

/* Drain the whole queue. Returns count processed. */
int worker_loop(void);

/* 1 if a worker lock is held by a live pid. */
int worker_alive(void);

#endif