/* Flat artwork made large with sharp edges, as if it had been drawn with outlines. */
#ifndef MEGPOID_ENLARGE_H
#define MEGPOID_ENLARGE_H

#include <stdint.h>

/* `px`, w by h of 0xAABBGGRR, `k` times as large, for the caller to free. NULL without memory. */
uint32_t *enlarge(const uint32_t *px, int w, int h, int k);

#endif
