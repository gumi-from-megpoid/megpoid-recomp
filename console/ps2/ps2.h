#ifndef MEGPOID_PS2_H
#define MEGPOID_PS2_H
#include <stdint.h>
typedef struct { uint32_t frames, prims, vertices, converted, dropped, spilled, textures, ring, cut; } gfx_counts;
extern gfx_counts gfx_count;
extern uint64_t gfx_waited;             /* us, for the picture before */
extern volatile uint32_t rt_due;
extern int gfx_wide;                    /* before gfx_init: the screen is 16:9 */
void gfx_set_wide(int wide);            /* live toggle between 4:3 (0) and 16:9 (1) */
void gfx_idle(void);                    /* until the graphics chip has done all it was told */
void gfx_language(void);                /* rt_english has changed */
void gfx_shown(void);                   /* main.c: after every picture */
void gfx_shot(void (*give)(const void *, uint32_t));
#define VU_BONES ((uint32_t)((const uint8_t *)VU_bones - (const uint8_t *)VU_code) / 8)
extern uint32_t VU_code[], VU_bones[];
#endif
