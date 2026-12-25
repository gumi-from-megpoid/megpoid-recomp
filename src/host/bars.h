/* The notes of the other players in a versus song, each one's lanes under the next. The game draws the player's own;
 * these are drawn by the renderer, over the game's picture. In the PSP's pixels. */
#ifndef MEGPOID_BARS_H
#define MEGPOID_BARS_H

#include "gpu.h"
#include "match.h"

/* Where the lanes are: the player's own come last, as large as there is room for. */
typedef struct { float apart, middle, top, height; } bars_block;            /* between two lanes; and all of a player's */
typedef struct { int lanes, players; bars_block own, other[MATCH_PLAYERS - 1]; } bars_place;
void bars_lay_out(int lanes, int players, bars_place *out);

/* On the game's thread. `rhythm` is stage_rhythm(). Gives back how many notes there are. */
int  bars_begin(unsigned rhythm, const bars_place *place, const int player[MATCH_PLAYERS - 1]);
/* Once in a frame: where the song is, and what became of the player's own notes up to now: `next` is the first one
 * still to come. NULL-terminated by its count, as bars_begin gave it. */
const uint8_t *bars_step(unsigned rhythm, int *next);
void bars_heard(int player, int from, const uint8_t packed[MATCH_NOTES / 2]);
void bars_gone(int player);
void bars_end(void);

/* On the main thread: the pictures of the notes for a window of this size, when they have to be made anew. */
void bars_draw(int w, int h);
/* On the renderer's: what to draw over the game's picture, which is at `at` of the window and seen at `when`. */
int  bars_overs(gpu_over *out, int room, const double at[4], int w, int h, double when);

#endif
