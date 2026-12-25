/* HTTPS by what each system has for it, so that its certificates and proxies are used and nothing has to be shipped. */
#ifndef MEGPOID_HTTP_H
#define MEGPOID_HTTP_H

#include <stddef.h>

enum { HTTP_MOST = 256 * 1024 };        /* of an answer; the rest is left out */

/* Asks and waits for the answer, for 15 seconds at most in each step: not for the main thread or the game's.
 * `bearer` and `body` may be NULL. Gives back the status, or 0 if there was no answer; `answer` ends in a 0. */
int http_ask(const char *method, const char *url, const char *bearer, const char *body, char *answer, size_t size);

#endif
