/* The pages of the versus play: the vote for a song, the scores of all songs, the result, and the names and scores
 * beside the lanes during a song. See versus.h. Main thread. */
#ifndef MEGPOID_LOBBY_H
#define MEGPOID_LOBBY_H

#include <stdint.h>

/* Whether a page of it is over the game, which gets no buttons then. */
int  lobby_is_open(void);
/* What is held (SceCtrlData), with every look at the buttons; ~0 if that is for others. */
void lobby_step(uint32_t held);
void lobby_mouse(float x, float y, int pressed);
void lobby_wheel(float up);
void lobby_draw(int w, int h);

#endif
