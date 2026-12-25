/* What the player is called when playing with others, in VS and in co-op: a name chosen here, or else the nickname in
 * the game. */
#ifndef MEGPOID_NAME_H
#define MEGPOID_NAME_H

enum { NAME_SIZE = 64, NAME_SJIS = 18 };        /* bytes with the 0: as UTF-8, and as the game has it, which is the limit */

/* The chosen one, "" if there is none. From any thread. */
void name_chosen(char out[NAME_SIZE]);
/* The same in Shift-JIS. 0 if there is none. */
int  name_for_game(char out[NAME_SJIS]);
/* Asks the player for one: the prompt of osk.h opens. */
void name_ask(void);
void name_ask_first(void);                      /* with what it is for */
/* Once in a while after that, by whoever asked: 1 when it is answered, and what was entered is kept. */
int  name_asked(void);

/* As much of a name as fits, without spaces around it. */
void name_fit(const char *name, char out[NAME_SIZE]);

#endif
