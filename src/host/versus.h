/* Playing against each other, over link.h: every player has notes of their own of the same song, and the highest
 * score wins. The players of a room vote for each song, and the room and its scores go on until they leave. */
#ifndef MEGPOID_VERSUS_H
#define MEGPOID_VERSUS_H

#include "match.h"

#include <stddef.h>

/* The game's thread: the main menu's button for playing online, and once in every frame. */
void versus_begin(void);
void versus_frame(void);
/* What the player is called: name.h, or else the nickname in the game. */
void versus_own_name(char *out, size_t size);

/* ---- what lobby.c shows of it, on the main thread ---- */

typedef enum { VERSUS_OFF, VERSUS_LOBBY, VERSUS_COMING, VERSUS_SONG, VERSUS_RESULT, VERSUS_GOING } versus_screen;
enum { VERSUS_NAME = 48, VERSUS_TITLE = 128 };
typedef struct {
    versus_screen screen;
    int me;
    unsigned there, ready;                              /* a bit for each player: in the room; done loading, or with the song */
    char name[MATCH_PLAYERS][VERSUS_NAME];
    match_vote vote[MATCH_PLAYERS];
    match_table table;
    match_vote now;                                     /* the song that comes, is played or was */
    int tie;                                            /* chance chose it */
    unsigned playing;                                   /* who plays it */
    uint32_t score[MATCH_PLAYERS];                      /* in it: as far as it has come, or in the end */
    int combo[MATCH_PLAYERS];
    int over;                                           /* the scores are final */
} versus_view;
/* Counts every change of it; and what it is now. */
unsigned versus_changes(void);
void versus_see(versus_view *v);
/* The songs that all players have, in the game's order. NULL past the last one. */
typedef struct { uint32_t key; int number; char title[VERSUS_TITLE], artist[VERSUS_TITLE]; } versus_song;
const versus_song *versus_song_at(int i);
const versus_song *versus_song_of(uint32_t key);
int  versus_songs(void);

/* What the player does. Song 0 takes the vote back. */
void versus_vote(match_vote v);
void versus_start(void);                                /* the host: without those who have not voted */
void versus_next(void);                                 /* from the result to the next song */
void versus_ask_leave(void);

#endif
