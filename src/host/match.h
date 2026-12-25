/* The rules of the versus play: whose song is played, who has won, and what is kept from song to song. */
#ifndef MEGPOID_MATCH_H
#define MEGPOID_MATCH_H

#include <stdint.h>

enum { MATCH_PLAYERS = 4, MATCH_SONGS = 192 };

/* Songs go by a key that is the same in every copy: the game's own by their numbers, others by their names. */
uint32_t match_key(int number, const char *title);

typedef struct { uint32_t song; int32_t level; } match_vote;        /* song 0: none yet; level 1 easy to 4 expert */
/* The song most of the players in `there` want, and the difficulty most of those want it at. Where several have the same
 * number of votes, `random` decides. 0 if nobody has voted. */
int  match_choose(const match_vote vote[MATCH_PLAYERS], unsigned there, uint32_t random, match_vote *out);

/* A bit for each of those in `played` with the highest score: more than one if they are level, none if nobody has scored. */
unsigned match_winners(const uint32_t score[MATCH_PLAYERS], unsigned played);
/* 1 for the highest, and the same number for the same score. */
int  match_rank(const uint32_t score[MATCH_PLAYERS], unsigned there, int player);

/* Each player's highest score of every song that was played. */
typedef struct { uint32_t song, best[MATCH_PLAYERS]; uint8_t level[MATCH_PLAYERS]; } match_song;
typedef struct {
    uint32_t total[MATCH_PLAYERS];
    uint16_t wins[MATCH_PLAYERS], rounds;
    int songs;
    match_song song[MATCH_SONGS];
} match_table;
void match_add(match_table *t, match_vote played, const uint32_t score[MATCH_PLAYERS], unsigned who);
void match_forget(match_table *t, int player);          /* somebody else has their place */
void match_put(match_table *t, const match_song *s);    /* as another copy has it */

/* What became of the notes, two in a byte: 0 not yet, 1 to 5 the game's judgements from brilliant to miss, and 8 more
 * while one is held. A copy sends the last MATCH_NOTES of them, up to the newest; those before are done with. */
enum { MATCH_NOTES = 128 };
void match_pack(const uint8_t *notes, int from, uint8_t out[MATCH_NOTES / 2], int count);
int  match_note(const uint8_t packed[MATCH_NOTES / 2], int from, int note);       /* 1 for one before, 0 for one after */

#endif
