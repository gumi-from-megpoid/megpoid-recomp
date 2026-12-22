/* What the player is doing, for whoever shows it to others. */
#ifndef MEGPOID_STATE_H
#define MEGPOID_STATE_H

typedef struct {
    int playing;               /* a song of the rhythm game, its music running or paused */
    int song, difficulty;      /* the number in S001; 0 easy to 3 challenge */
    double at, length;         /* seconds of the music */
    int score, combo;
} game_state;

/* From any thread. */
game_state state_read(void);

/* The game's code calls this on entry to the routine that loads a song. */
int  state_on_song(void);
/* From the music decoder: a piece of music was opened, is `at` seconds in, was closed. */
void state_music_open(int id, double length);
void state_music_at(int id, double at);
void state_music_close(int id);

#endif
