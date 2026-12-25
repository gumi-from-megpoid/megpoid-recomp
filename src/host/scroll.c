/* A step in the song list lets the rows slide by one, which takes a tenth of a second. The game steps whenever a
 * button says so, also in the middle of that: the rows then leave out the rest of their way. With a button held they
 * always did: the game counts the frames to the next repeat down to 0, and takes both the frame that gets there and
 * the one that finds it there for a repeat, so each came twice, and every other row was jumped over in one frame.
 * The PSP showed no rows while they moved, so nobody could see it.
 *
 * Here the game is given one press at a time, and the next one when the rows have arrived. What is pressed meanwhile
 * waits, and the rows move faster for it. */
#include "scroll.h"
#include "stage.h"
#include "../port/port.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define GAME   0x08C916A0u      /* where the game keeps the address of its data */
#define CHOSEN 0x10             /* in it: which song of the list */

enum { UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80, L = 0x100, R = 0x200 };
#define ROWS  (UP | DOWN)
#define OURS  (UP | DOWN | LEFT | RIGHT | L | R)

#define SLIDE  0.1f             /* seconds that the rows are on their way */
#define FIRST  0.5              /* until a held button counts again: as the game has it */
#define AGAIN  0.1              /* and from then on, for those that move no rows */
#define FAST   1.0              /* after so much more the rows move twice as fast: as many songs in a second as the game's */
#define LONGEST 0.034f          /* of a slide in one frame, unless the frame itself took longer */
#define ANSWER 4                /* frames in which a press has its effect, or none */
#define MOST   4                /* presses that wait */

static struct {
    uint32_t was;               /* the player's buttons */
    uint32_t held;              /* the one of them that counts */
    double since, due;          /* it is held, and counts again */
    uint32_t next[MOST];
    int waiting;
    int answer;                 /* frames left for the game to do something with the last press */
    uint32_t gave_rows;         /* the last press, if it was one that lets the rows slide */
    int gave;                   /* the frame before had a press: this one has none, or it would be the same */
    uint32_t page;              /* the one with the rows */
    int32_t chosen;
    float left;                 /* of the slide */
    int rested;                 /* frames since then */
} g;

static atomic_int g_moving;
int scroll_moving(void) { return atomic_load(&g_moving); }

static int32_t chosen(void) {
    const uint32_t game = psp_read32(GAME);
    return game ? (int32_t)psp_read32(game + CHOSEN) : -1;
}

static float speed(double now) {
    if (g.waiting) return (float)(1 + g.waiting);
    return g.held & ROWS && now - g.since > FIRST + FAST ? 2 : 1;
}

static uint32_t newest(uint32_t buttons) { return buttons & (~buttons + 1); }

static uint32_t on_read(uint32_t buttons) {
    if (stage_where() != AT_LIST || stage_now() != STAGE_IDLE) { memset(&g, 0, sizeof g); g.was = buttons; atomic_store(&g_moving, 0); return buttons; }
    const double now = now_seconds();
    const uint32_t ours = buttons & OURS, fresh = ours & ~g.was;
    g.was = ours;
    for (uint32_t left = fresh; left; left &= left - 1) {
        if (g.waiting < MOST) g.next[g.waiting++] = newest(left);
        g.held = newest(left);
        g.since = now;
        g.due = now + FIRST;
    }
    if (g.held && !(ours & g.held)) {
        g.held = newest(ours);
        g.since = now;
        g.due = now + FIRST;
    }
    if (g.answer) g.answer--;
    const uint32_t others = buttons & ~(uint32_t)OURS;
    if (g.gave || g.answer) { g.gave = 0; return others; }
    if (g.left > 0) { g.rested = 0; return others; }
    /* The way back is another movement of the game's: this one still holds the rows for a frame. */
    const uint32_t wanted = g.waiting ? g.next[0] : g.held;
    if (!g.rested++ && g.gave_rows && wanted != g.gave_rows) return others;
    uint32_t give = 0;
    if (g.waiting) {
        give = g.next[0];
        memmove(g.next, g.next + 1, (size_t)--g.waiting * sizeof *g.next);
    } else if (g.held && now >= g.due) {
        give = g.held;
        if (!(give & ROWS)) g.due = fmax(g.due + AGAIN, now);
    }
    if (give) { g.gave = 1; g.gave_rows = give & ROWS; g.answer = give & ROWS ? ANSWER : 0; }
    return others | give;
}

void scroll_on_rows(uint32_t page) { if (stage_where() == AT_LIST) g.page = page; }

float scroll_on_page(uint32_t page, float seconds) {
    if (page != g.page || stage_where() != AT_LIST) return seconds;
    float frame = fminf(seconds * speed(now_seconds()), fmaxf(seconds, LONGEST));
    const int32_t now = chosen();
    if (now != g.chosen) {
        g.chosen = now;
        g.left = SLIDE;
        g.answer = 0;
    }
    if (g.left > 0) {
        /* A slide has to end in a frame of its own: ended by the frame of the next step, it would still place the rows in
         * that one, which are other songs by then. So no small rest is left for it. */
        if (g.left < frame * 1.5f) frame = g.left + 0.0005f;
        g.left = fmaxf(0, g.left - frame);
    }
    atomic_store(&g_moving, g.gave_rows && g.left > 0);
    return frame;
}

void scroll_open(void) { psp_ctrl_set_filter(on_read); }
