/* Android has this of C11 since version 10 only; included before everything in psprecomp. */
#ifndef MEGPOID_COMPAT_ANDROID_H
#define MEGPOID_COMPAT_ANDROID_H
#include <time.h>
#if __ANDROID_API__ < 29
#ifndef TIME_UTC
#define TIME_UTC 1
#endif
static inline int timespec_get(struct timespec *t, int base) { return base == TIME_UTC && !clock_gettime(CLOCK_REALTIME, t) ? base : 0; }
#endif
#endif
