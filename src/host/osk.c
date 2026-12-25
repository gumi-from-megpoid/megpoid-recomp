/* See osk.h. */
#include "osk.h"
#include "osk_ask.h"
#include "input.h"
#include "text.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST OSK_MOST
#define LOOK_US 10000

/* ---- the game's side -------------------------------------------------------
 *
 * The game asks for a nickname, a comment and so on by one object, which holds sceUtility's parameters
 * and a function to give the text to. It names neither what is asked for nor the text there is now. The
 * function tells which it is. */
#define PARAM         0x24u     /* in that object */
#define TAKE          0x1D0u
#define COMMON_RESULT 0x1Cu     /* in the parameters */
#define CANCELLED     1u

#define GAME      0x08C916A0u   /* where the game keeps the address of its data. In that: */
#define PLAYERS   0x1D90u       /* a list, as in unlock.c, whose first is the player */
#define PLAYLISTS 0x1DF0u
#define PLAYLIST  0xD4u         /* the ID of the one chosen */
#define ID        0x08u         /* in a record */

typedef struct { const char *en, *ja; } both;
typedef struct {
    uint32_t take, list, text;  /* that function; the list, and where in a record the text is */
    int needed;                 /* the game stores an empty one as it is, and then shows nothing */
    both name;
} target;
static const target TARGETS[] = {
    { 0x0888F22Cu, PLAYERS, 0x88, 1, { "Nickname", "ニックネーム" } },
    { 0x0888D66Cu, PLAYERS, 0x84, 0, { "Comment", "コメント" } },
    { 0x0888DEB4u, PLAYERS, 0x84, 0, { "Comment", "コメント" } },
    { 0x0888FA74u, PLAYERS, 0xFC, 0, { "Room name", "ルーム名" } },
    { 0x089568DCu, PLAYLISTS, 0x10, 1, { "Playlist name", "プレイリスト名" } },
};

static const target *target_of(uint32_t param) {
    const uint32_t take = psp_mem_ptr(param - PARAM + TAKE, 4) ? psp_read32(param - PARAM + TAKE) : 0;
    for (size_t i = 0; i < sizeof TARGETS / sizeof *TARGETS; i++) if (TARGETS[i].take == take) return &TARGETS[i];
    return NULL;
}

/* The text the game has now. */
static void text_now(const target *t, int limit, uint16_t *out) {
    const uint32_t game = psp_read32(GAME);
    if (!game || !psp_mem_ptr(game, 0x2000)) return;
    const uint32_t id = t->list == PLAYLISTS ? psp_read32(game + PLAYLIST) : 0;
    const uint32_t from = psp_read32(game + t->list), to = psp_read32(game + t->list + 4);
    if (!from || to <= from || !psp_mem_ptr(from, to - from)) return;
    for (uint32_t at = from; at < to; at += 4) {
        const uint32_t record = psp_read32(at);
        if (!record || !psp_mem_ptr(record, 0x100) || psp_read32(record + ID) != id) continue;
        const uint32_t string = psp_read32(record + t->text);        /* its beginning and end */
        if (!string || !psp_mem_ptr(string, 8)) return;
        const uint32_t s = psp_read32(string), end = psp_read32(string + 4);
        char sjis[MOST * 2 + 1];
        if (!s || end <= s || end - s >= sizeof sjis || !psp_mem_ptr(s, end - s)) return;
        memcpy(sjis, psp_mem_ptr(s, end - s), end - s);
        sjis[end - s] = 0;
        if (strcmp(sjis, " ")) osk_from_game(sjis, limit, out);      /* the game's way to keep nothing */
        return;
    }
}

/* ---- asking: from the game's thread to the main one ------------------------ */

enum { NOTHING, ASKED, ANSWERED };
static struct {
    int state, entered;
    osk_question q;
} g_ask;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_backed_out;        /* the game's side alone */

static int state_now(void) {
    pthread_mutex_lock(&g_lock);
    const int s = g_ask.state;
    pthread_mutex_unlock(&g_lock);
    return s;
}

static int ask(const uint16_t *description, const uint16_t *initial, int limit, uint16_t *out) {
    const target *t = target_of(psp_arg(0));
    uint16_t now[MOST + 1] = { 0 };
    (void)description;          /* always empty */
    if (limit > MOST) limit = MOST;
    if (*initial) { int n = 0; while (n < MOST && initial[n]) n++; osk_fit(initial, n, limit, now); }
    else if (t) text_now(t, limit, now);

    pthread_mutex_lock(&g_lock);
    g_ask.q.limit = limit;
    g_ask.q.needed = t && t->needed;
    const both name = t ? t->name : (both){ "Text", "テキスト" };
    snprintf(g_ask.q.name, sizeof g_ask.q.name, "%s", text_english() ? name.en : name.ja);
    *g_ask.q.hint = 0;
    memcpy(g_ask.q.text, now, sizeof now);
    g_ask.state = ASKED;
    pthread_mutex_unlock(&g_lock);
    /* The game's other threads, its music among them, go on meanwhile. */
    while (state_now() != ANSWERED) psp_threadman_sleep_us(LOOK_US);
    pthread_mutex_lock(&g_lock);
    const int entered = g_ask.entered;
    if (entered) memcpy(out, g_ask.q.text, ((size_t)limit + 1) * sizeof *out);
    g_ask.state = NOTHING;
    pthread_mutex_unlock(&g_lock);
    g_backed_out = !entered;
    return entered;
}

static void prompt(const char *title, const char *hint, const char *now, int limit, int needed) {
    pthread_mutex_lock(&g_lock);
    if (g_ask.state != ASKED) {
        g_ask.q.limit = limit < MOST ? limit : MOST;
        g_ask.q.needed = needed;
        g_ask.entered = 0;
        snprintf(g_ask.q.name, sizeof g_ask.q.name, "%s", title);
        snprintf(g_ask.q.hint, sizeof g_ask.q.hint, "%s", hint);
        memset(g_ask.q.text, 0, sizeof g_ask.q.text);
        osk_from_utf8(now, g_ask.q.limit, g_ask.q.text);
        g_ask.state = ASKED;
    }
    pthread_mutex_unlock(&g_lock);
}

static int prompted(char *out, int size, int all) {
    int r = -1, n = 0;
    pthread_mutex_lock(&g_lock);
    if (g_ask.state == NOTHING) r = 0;
    else if (g_ask.state == ANSWERED) {
        r = g_ask.entered;
        if (r) for (const uint16_t *s = g_ask.q.text; *s && n < size - 4; s++) if (all || *s < 0x80) n += str_put(*s, out + n);
        g_ask.state = NOTHING;
    }
    out[n] = 0;
    pthread_mutex_unlock(&g_lock);
    return r;
}

void osk_prompt(const char *title, const char *hint, int limit) { prompt(title, hint, "", limit, 1); }
int  osk_prompted(char *out, int size) { return prompted(out, size, 0); }
void osk_prompt_text(const char *title, const char *hint, const char *now, int limit) { prompt(title, hint, now, limit, 0); }
int  osk_prompted_text(char *out, int size) { return prompted(out, size, 1); }

/* The game goes by the result all dialogs have in common, and takes the text if that is 0, even an
 * empty one. psprecomp writes 0 there for a keyboard whichever way it was closed. */
int osk_on_poll(void) {
    if (g_backed_out) psp_write32(psp_cpu.r[4] - 0x20 + PARAM + COMMON_RESULT, CANCELLED);
    g_backed_out = 0;
    return 0;
}

/* ---- for the prompt: on the main thread ------------------------------------- */

int osk_is_open(void) { return state_now() == ASKED; }

void osk_question_now(osk_question *q) {
    pthread_mutex_lock(&g_lock);
    *q = g_ask.q;
    pthread_mutex_unlock(&g_lock);
}

int osk_blank(const uint16_t *s) { while (*s == ' ' || *s == 0x3000) s++; return !*s; }

void osk_answer(const uint16_t *s) {
    pthread_mutex_lock(&g_lock);
    g_ask.entered = s != NULL;
    if (s) {
        int n = 0;
        if (!osk_blank(s)) for (; n < MOST && s[n]; n++) g_ask.q.text[n] = s[n];
        g_ask.q.text[n] = 0;
    }
    g_ask.state = ANSWERED;
    pthread_mutex_unlock(&g_lock);
    input_let_go();             /* the key that closed it is not the game's */
}

int osk_from_utf8(const char *s, int limit, uint16_t *out) {
    uint16_t in[1024];
    int n = 0;
    for (uint32_t c; n < 1024 && (c = str_letter(&s)); ) if (c < 0x10000) in[n++] = (uint16_t)c;
    return osk_fit(in, n, limit, out);
}

void osk_start(void) { psp_utility_set_osk_handler(ask); }
