/* The game's screens are XAML pages, kept as trees. They are changed here as the game loads them. */
#ifndef MEGPOID_PAGE_H
#define MEGPOID_PAGE_H

#include "bimv.h"

/* Takes out what has no use here (the installing of game data, downloads), adds the settings to the main menu
 * and lines for a third and a fourth player, and gives the buttons' hints in the top bar room for English. Nonzero if anything was changed. */
int page_edit(bimv *root);

/* Called by the game's code before it reads a tree: (its data). See tools/fix_generated.py. Always 0. */
int page_on_load(void);

#endif
