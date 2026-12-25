/* The first start: without a saved game there is nothing to choose between "Load Game" and "New Game", so a new game
 * begins by itself; and once in the main menu, a few questions are asked, once. On the game's thread. */
#ifndef MEGPOID_WELCOME_H
#define MEGPOID_WELCOME_H

#include "bimv.h"

/* The page to choose on comes up without its buttons, see page_load.c. */
void welcome_new_game(void);
void welcome_frame(void);
/* Whether it is asking, or about to. */
int  welcome_busy(void);

/* What it takes from others. Here and not in their headers: those name what a player's recompiled code was made with
 * (kit/headers.txt), which would have to be made again. */
int  save_there(void);                  /* save.c: whether there is a saved game */
int  page_hide_start(bimv *root);       /* page.c: leaves the background of the page to choose on. 0 for any other page */
int  stage_new_game(int frames);        /* stage.c: what "New Game" does, that many frames after its page came. 0 if not yet */
int  stage_tutorial(void);              /* from the main menu. 0 if it cannot now */

#endif
