/* The page of the online ranking, which the main menu leads to (home.c). */
#ifndef MEGPOID_RANKS_H
#define MEGPOID_RANKS_H

#include <stdint.h>

/* From any thread. */
void ranks_open(void);
int  ranks_is_open(void);
/* The game's thread, once in every frame: what the player asked for there. */
void ranks_frame(void);

/* Main thread, as in lobby.h. */
void ranks_step(uint32_t held);
void ranks_mouse(float x, float y, int pressed);
void ranks_wheel(float up);
void ranks_draw(int w, int h);

#endif
