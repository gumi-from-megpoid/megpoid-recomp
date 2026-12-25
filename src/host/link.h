/* Playing together over the internet: one player's copy is the host, up to three join it.
 *
 * What the players share is a table of small records, each written by one of them. A packet has every
 * record the other side has not confirmed yet, in its newest form, and the whole table fits into one:
 * a packet that is lost is made up for by the next and nothing ever waits for an old one. The guests
 * talk to the host, who passes on what the others need, so only the host has to be reachable. */
#ifndef MEGPOID_LINK_H
#define MEGPOID_LINK_H

#include <stdint.h>

enum { LINK_PLAYERS = 4, LINK_ABOUT = 128, LINK_CODE = 32 };

/* Records 0 to 7 are the host's; then every player has 6. */
enum { LINK_SHARED = 8, LINK_OWN = 6, LINK_RECORDS = LINK_SHARED + LINK_PLAYERS * LINK_OWN, LINK_RECORD = 104 };
#define LINK_OF(player, which) (LINK_SHARED + (player) * LINK_OWN + (which))

typedef enum {
    LINK_OFF,
    LINK_HOST,
    LINK_LOOKING,      /* for rooms, */
    LINK_JOINING,      /* and going into one */
    LINK_GUEST,
    LINK_REFUSED,      /* the room is full, or its song has begun */
    LINK_LOST,         /* the host has gone, or cannot be reached any more */
} link_state;

typedef struct {
    uint32_t id;
    int players, open;
    uint8_t about[LINK_ABOUT];          /* as given to link_host */
} link_room;

/* All of these from any thread; none waits for the network. */

/* Opens a room. 0 if it could not. */
int  link_host(const void *about, int size);
void link_open(int open);               /* whether others may come in */
/* Looks for rooms on the same network, and for the one with this code if it is not "". */
int  link_look(const char *code);
int  link_rooms(link_room *out, int most);
void link_join(uint32_t id);
void link_leave(void);
void link_bye(void);                    /* the program ends: tells the others, no more */

link_state link_now(void);
int  link_me(void);                     /* -1 if in no room; the host is 0 */
unsigned link_there(void);              /* a bit for every player */
void link_put(int record, const void *data, int size);
void link_flush(void);                  /* what was put goes now, in one packet */
/* One that somebody else changed, once. 0 if there is none; the size otherwise. */
int  link_take(int *record, void *data);
double link_time(void);                 /* the host's clock, in milliseconds */
int  link_quality(int player);          /* of the way there: 0 to 100 */
int  link_ping(int player);             /* and back, in milliseconds */

/* The code of the room, as the player tells it to others: "" until it is known. */
void link_code(char out[LINK_CODE]);
int  link_code_ok(const char *code);
/* Where neither side's router lets the other in, a guest has a code of their own for the host to
 * enter, so that both open the way at the same time. */
void link_reply(char out[LINK_CODE]);
int  link_reach(const char *reply);     /* 0 if it is no such code */

#endif
