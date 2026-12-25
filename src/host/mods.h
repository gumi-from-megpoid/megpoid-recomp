/* What players add to the game: folders in <data dir>/mods. See README.md. */
#ifndef MEGPOID_MODS_H
#define MEGPOID_MODS_H

#include <stdint.h>

typedef struct { char folder[128], name[128], about[256]; int on, files, songs, pictures; } mod_info;

/* After the settings, before the game starts. Gives the disc folder the game is to use: `disc`, or one
 * with what the mods change. */
const char *mods_start(const char *disc);

/* For the settings menu, on the main thread. */
int  mods_count(void);
const mod_info *mods_info(int i);
void mods_enable(int i, int on);
/* Whether a mod with files or songs was switched since the game started: they need a restart. */
int  mods_need_restart(void);
const char *mods_folder(void);
/* Whether a mod has put other notes in one of the game's own songs: its scores are not to be compared then. */
int  mods_changed_chart(int song);

/* From any thread: the picture file in place of the texture at `data`, for the caller to free, or NULL. */
char *mods_texture(uint32_t data, uint32_t bytes);
/* If the player wants the game's textures saved: writes one to <data dir>/textures/<key>.png. */
void mods_dump(uint32_t data, uint32_t bytes, const uint32_t *px, int w, int h);
/* Called by the game's code when it reads the songs of a saved game, with where they are: puts those of
 * mods in and takes out those that are gone. Always 0: the game's own version runs after it. */
int mods_on_load(void);
/* Changes with the set of pictures. */
unsigned mods_changes(void);

#endif
