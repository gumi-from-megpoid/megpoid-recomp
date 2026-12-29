#ifndef MEGPOID_GFX3DS_H
#define MEGPOID_GFX3DS_H
#include <stdint.h>
typedef struct { uint32_t frames, prims, vertices, converted, dropped, textures, ring; } gfx_counts;
extern gfx_counts gfx_count;
void gfx_shown(void);       /* main.c: once a picture */
void gfx_rest(int64_t ns);  /* until the next refresh, but no longer than this */
void gfx_wake(void);        /* ends that */
int gfx_fineness(void);     /* 0 to 2 */
float gfx_chip_ms(void);    /* the graphics chip's time for the last picture */
extern int gfx_fixed;
extern int gfx_aspect;      /* 0: PSP (30:17), 1: 4:3 */
extern float gfx_slider;
const void *gfx_shot(uint32_t *bytes);
#endif
