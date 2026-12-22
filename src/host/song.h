/* Songs: the game's list of them, and the making of new ones from a mod's folder. See README.md. */
#ifndef MEGPOID_SONG_H
#define MEGPOID_SONG_H

#include "archive.h"
#include "bimv.h"

/* Where the game keeps them. */
#define SONG_LIST  "MIGUSTRUCTCREATE/MUSICCONTENTS.BIM"
#define SONG_OWNED "MIGUSTRUCTCREATE/HAVEMUSIC.BIM"
#define SONG_FIRST_NEW 101          /* the game's own are 1 to 30 */

/* Reads <folder>/song.ini and puts the song into the archives and the list. Pictures drawn for it go to
 * <pictures>/<hash>_<bytes>.png in full size. Returns its number, or 0 with a line on stderr. */
int song_build(const char *folder, archive *data, archive *sound, bimv *list, const char *pictures);

/* Reads the titles of the list, for song_title. */
void song_titles(archive *data);
/* The numbers in the list, from i = 0 on; 0 past the end. */
int  song_number(int i);
/* A song's title and artist by its number, in UTF-8. 0 if there is none. */
int  song_title(int number, char *title, char *artist, int size);

/* The chunk that stands in a song's AT3 file for sound kept in another file. */
#define SONG_SOUND "MGPD"
typedef struct { double start, seconds; char path[1024]; } song_sound;

#endif
