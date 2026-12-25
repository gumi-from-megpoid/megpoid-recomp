/* The game in English, switched while it runs: its text (src/host/text.c, called by the program itself: console/to_ee.py)
 * and the pictures with writing on them (console/tools/pictures.c). */
#ifndef MEGPOID_ENGLISH_H
#define MEGPOID_ENGLISH_H
#include <stdint.h>

extern int rt_english;                      /* or else Japanese */
void english_frame(void);                   /* by the thread that draws, once a picture: prints again what is there, if the language is another */
/* The English for a picture of the game's of so many bytes, for free(), or NULL. It is as long as that at least. */
void *english_picture(const void *px, uint32_t bytes);

/* What tells pictures apart: `most` words of it, or a few more. */
static inline uint32_t mix(uint32_t h, uint32_t v) { h = (h ^ v) * 0x9E3779B1u; return h ^ h >> 15; }
static inline uint32_t look(const uint32_t *p, uint32_t bytes, uint32_t most) {
    const uint32_t n = bytes / 4, step = n > most ? n / most | 1 : 1;
    uint32_t h = n;
    for (uint32_t i = 0; i < n; i += step) h = mix(h, p[i]);
    return h;
}
#endif
