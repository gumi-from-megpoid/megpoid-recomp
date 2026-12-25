/* What the game shows. psprecomp's own reading looks at the game's buffer whenever the window
 * asks, and by then the game may already be drawing the next frame there. */
#ifndef MEGPOID_SCREEN_H
#define MEGPOID_SCREEN_H

#include <stdint.h>

#define SCREEN_W 480
#define SCREEN_H 272
#define REFRESH_HZ 59.94

/* `gpu`: frames go to the Metal renderer, and are not copied here. */
/* Which renderer it is, for screen_save, if that is wanted before screen_register. */
void screen_uses(int gpu);
void screen_register(int gpu);
int screen_read(uint32_t *out);          /* 0xAABBGGRR; -1 when the screen is off */
int screen_save(const char *path);       /* as a PPM */
uint64_t screen_flips(void);
uint64_t screen_refreshes(void);         /* that the game waited for */

#endif
