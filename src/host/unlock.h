/* "Unlock everything": the game's lists of what the player has, filled in while the setting is on. The
 * saved game never learns of it. The functions are called by the game's code, as tools/fix_generated.py
 * arranges, and are 0 always: the game's own version runs after them. */
#ifndef MEGPOID_UNLOCK_H
#define MEGPOID_UNLOCK_H

int unlock_on_frame(void);
int unlock_on_load(void);     /* a new or saved game is about to fill the lists */
int unlock_on_save(void);     /* they are about to be written */
int unlock_on_saved(void);    /* they have been */

#endif
