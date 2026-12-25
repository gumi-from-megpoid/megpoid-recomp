/* Subtitles: what GUMI says, recognised by the sound that is played, and what the opening movie shows. */
#ifndef MEGPOID_CAPTION_H
#define MEGPOID_CAPTION_H

#include <stdint.h>

/* Learns the voices from the disc folder, on a thread of its own, and reads the player's
 * <data dir>/lyrics/OPENING.srt if there is one. */
void caption_start(const char *disc);
/* sceSasSetVoice is about to be called. */
int  caption_on_voice(void);
/* The game has put a picture of a movie on the screen. */
void caption_on_movie(void);
/* What to show now, in the language of the game. NULL if nothing. It stays. */
const char *caption_now(void);

#endif
