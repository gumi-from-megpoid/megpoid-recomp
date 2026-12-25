/* The online ranking: the best scores of the player go to a server (server/), if they want that, and the rankings of
 * everybody come from there. Whatever could not be sent yet is kept in <data dir>/scores.tsv. */
#ifndef MEGPOID_SCORES_H
#define MEGPOID_SCORES_H

#include "dialog.h"

#include <stdint.h>

/* After the settings. */
void scores_start(void);
/* The game's thread: the song's scene has got to its result, with the rhythm game's object; and once in every frame. */
void scores_on_result(unsigned rhythm);
void scores_frame(void);

/* ---- from any thread ---- */

/* Its address, without a slash at the end; "" if there is none. */
enum { SCORES_URL = 200 };
void scores_server(char out[SCORES_URL]);
/* Asks the player for another one; and once in a while after that, 1 when it is answered. */
void scores_ask_server(void);
int  scores_asked_server(void);
/* Sends what is waiting, and the player's name if it has changed. */
void scores_send(void);
/* Takes the player and all their scores off the server. */
void scores_forget(void);
/* The question whether to: 0 if there is no server or it is answered already. And the answer. */
int  scores_question(dialog *d);
void scores_answered(int yes);
int  scores_waiting(void);          /* how many are to be sent */

/* A chart's ranking. */
enum { TOP_ROWS = 50, TOP_NAME = 72 };
typedef enum { TOP_NOTHING, TOP_LOADING, TOP_THERE, TOP_FAILED } top_state;
typedef struct { int rank, score, combo, grade, mine; char name[TOP_NAME]; } top_row;
typedef struct { uint32_t song; int level; top_state state; int players, rank, score, rows; top_row row[TOP_ROWS]; } top_list;     /* rank 0: the player is not in it */
/* Asks for one; `again` even if it has just been. The one before it is forgotten. */
void scores_want(uint32_t song, int level, int again);
void scores_top(top_list *out);
unsigned scores_changes(void);

/* ---- lines of text, for tests ---- */

typedef struct { uint32_t song; int level, score, combo, count[5], grade, fresh; char title[128]; } score;
int  score_write(const score *s, char *out, int size);              /* with a line's end; gives back the length */
int  score_read(const char *line, score *out);                      /* 0 if it is none */
int  top_read(const char *text, top_list *out);
/* Keeps the better one of each chart. Gives back 1 if `s` went in. */
int  score_keep(score *list, int *n, int room, const score *s);

#endif
