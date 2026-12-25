/* The words of the songs. The game has a small picture of each line; here are the lines themselves, as the
 * song's own file has them, in Latin letters, or in English if the player has a file with that. */
#ifndef MEGPOID_LYRIC_H
#define MEGPOID_LYRIC_H

#include <stdint.h>

/* Reads every song's lines from the disc folder, on a thread of its own, and the player's files in
 * <data dir>/lyrics, which it makes where there are none. */
void lyric_start(const char *disc);
/* The line whose picture has this hash (see text.h) and size, as SET_LYRICS says, in UTF-8. NULL if it is
 * no picture of a line. It stays. */
const char *lyric_find(uint64_t key, uint32_t bytes);
/* How many songs have English words, and how many have words at all. */
void lyric_count(int *english, int *all);

#endif
