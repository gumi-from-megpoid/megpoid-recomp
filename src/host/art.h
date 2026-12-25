/* Pictures drawn for this program in place of the PSP's small ones: text, labels, button pictures,
 * shapes, and those of mods. */
#ifndef MEGPOID_ART_H
#define MEGPOID_ART_H

#include <stdint.h>

/* A texture the game draws with. */
typedef struct {
    uint32_t data;            /* where it is in the game's memory */
    uint32_t bytes;
    const uint32_t *px;       /* as it reads, 0xAABBGGRR */
    int w, h;
    const uint32_t *colours;  /* 256 of them, if it is made of indices, else NULL */
} art_source;

typedef struct art_job art_job;

/* On the GE's thread: whether there is something better. NULL if not. Copies what it needs. */
art_job *art_find(const art_source *s);
/* How many of the game's pixels wide it will be: more than the texture for a line of a song that is longer
 * now. It keeps its left end. */
int art_width(const art_job *job);
/* On any thread: makes it, 0xAABBGGRR, and frees the job. The caller frees the picture. */
uint32_t *art_make(art_job *job, int *w, int *h);
/* 1: the picture should be ready before the frame is shown, 2: it has to be, as the game's says something
 * else, or the same in letters too small. */
int art_urgent(const art_job *job);
/* Changes whenever every texture should be asked about again: another language or controller. */
unsigned art_generation(void);

/* How wide a line of text of the game's (Shift-JIS) is in the letters drawn here, with capitals `cap` high. */
float art_text_width(const char *sjis, int bytes, int cap);

/* How many times the PSP's size the game is shown at. */
void art_scale(float times);
int  art_scaled(void);
/* A picture file of any common kind, 0xAABBGGRR, for the caller to free. NULL if it cannot be read. */
uint32_t *art_file(const char *path, int *w, int *h);
/* Writes a PNG file. 0 if it worked. */
int art_save(const char *path, const uint32_t *px, int w, int h);

#endif
