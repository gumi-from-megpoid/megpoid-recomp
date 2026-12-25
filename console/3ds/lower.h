/* The 3DS's lower screen: what it shows and what a touch there does. It follows the game by looking at its memory
 * (lower_look.c) and presses the game's buttons for the player; the game itself knows nothing of it. */
#ifndef MEGPOID_LOWER_H
#define MEGPOID_LOWER_H
#include "lower_draw.h"
#include <stdint.h>

enum { B_SELECT = 1, B_START = 8, B_UP = 0x10, B_RIGHT = 0x20, B_DOWN = 0x40, B_LEFT = 0x80, B_L = 0x100, B_R = 0x200,
       B_TRIANGLE = 0x1000, B_CIRCLE = 0x2000, B_CROSS = 0x4000, B_SQUARE = 0x8000,
       B_LANGUAGE = 0x40000000 };     /* none of the game's: the other language, please */

typedef enum { L_IDLE, L_PAGE, L_HOME, L_LIST, L_READY, L_LOADING, L_PLAYING, L_RESULT } lower_place;
typedef struct {
    lower_place place;
    int page;                       /* the number in its file's name */
    int items, item;                /* of a menu: how many, and where the cursor is */
    int songs, row;                 /* of the list of songs, which goes round */
    uint32_t mine;                  /* which rows of it the player has a song in, a bit each */
    int song;                       /* its number, 0 if there is none to be had */
    int level;                      /* 0 to 3 */
    int stars[4], open[4];
    char title[64], artist[64], tempo[16];         /* in Japanese */
    int best, best_combo, plays, cleared;          /* on this level */
    int owned, done;                /* songs that the player has, and has cleared */
    int score, combo, life, part;   /* life of 100, and how much of the song is over of 256 */
    int count[5];                   /* how the notes were hit, the best first */
    int failed, fresh;              /* the song was lost; it is a new best score */
} lower_state;

void lower_look(lower_state *s);    /* once a picture, on the game's thread */

typedef struct { lower_state s; int english; int down; uint32_t held; } lower_view;    /* the thing that is touched, or -1, and the buttons */
/* Every frame: the touch, if there is one, and the player's own buttons. Gives the buttons to press as well; `v` is what to show. */
uint32_t lower_touch(const lower_state *s, int touched, int x, int y, uint32_t held, lower_view *v);
/* Draws what has changed since the last call, and gives the part of the canvas that did (w 0: nothing). */
area lower_draw(const lower_view *v);
#endif
