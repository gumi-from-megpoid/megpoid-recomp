/* What the player sees and does to play with others: the code of a room, telling it, entering one. The
 * game itself lists rooms and shows who is in one. On the game's thread, and none of it waits. */
#ifndef MEGPOID_ROOM_H
#define MEGPOID_ROOM_H

void room_opened(void);                 /* the player's own room */
void room_close(void);
void room_left(const char *name);       /* somebody has, as the game writes names */
void room_ask(void);                    /* where to look for rooms, */
int  room_asked(void);                  /* and whether that is known and the looking has begun */
/* The same for the versus play, where the player can go back from the question; and whether that was done, once. */
void room_ask_for_versus(void);
int  room_backed(void);
int  room_by_code(void);                /* whether one certain room is looked for */
/* Once in a frame. `lobby` while the player's own room waits for others. */
void room_step(int lobby);

#endif
