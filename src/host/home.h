/* The main menu's buttons that the game did not have: "Settings", and "Online Play", which was its co-op.
 * On the game's thread. */
#ifndef MEGPOID_HOME_H
#define MEGPOID_HOME_H

/* The game's own co-op, from a main menu that is hidden. */
void home_coop(void);
void home_frame(void);

/* The game calls this when an item of the main menu is chosen, see tools/fix_generated.py. */
int  home_on_select(void);

#endif
