/* Lists whose rows are pictures, as the song list. */
#ifndef MEGPOID_LIST_H
#define MEGPOID_LIST_H

/* Hooks, see tools/fix_generated.py. */
int list_on_load(void);         /* a page has new pictures to load */
int list_on_picture(void);      /* a picture is given another file */
int list_on_page(void);         /* a page moves on by a frame */

#endif
