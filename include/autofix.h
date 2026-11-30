#ifndef MSEARCH_AUTOFIX_H
#define MSEARCH_AUTOFIX_H
#include "errors.h"

/* Offer a fix for the error; run it after confirmation (or assume_yes). Returns 1 if a fix ran. */
int ms_autofix(const ms_error_t *e, int assume_yes);

#endif