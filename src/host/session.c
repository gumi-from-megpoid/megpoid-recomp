#include "session.h"
#include "link.h"
#include "menu.h"
#include "name.h"
#include "room.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* ---- the game's side ------------------------------------------------------- */

/* What the pages look at: whether something is going on, and how the last thing ended. */
#define ROOM_NOW 0x08CDFA40u
enum {
    ON_JOINED = 0x148, ON_LEFT = 0x150, ON_CLOSED = 0x158,      /* each a routine and what it is given */
    OPEN = 0x168, BUSY = 0x169, PHASE = 0x16C, FLAGS = 0x170, STATE = 0x174, FOUND = 0x178, WANTED = 0x2A0,
};
enum { IS_OPEN = 1, IS_READY = 2, HAS_ROOM = 4, HAS_FOUND = 8, HAS_JOINED = 0x10, HAS_LOST = 0x20 };    /* FLAGS */
enum {                                                          /* STATE */
    OPENING = 1, OPENED, CLOSING, CLOSED, CREATING, CREATED, FINDING, HAVE_FOUND, JOINING = 10, JOINED, LEAVING, LEFT,
    NOT_CREATED = (int)0x80000003, NOT_JOINED = (int)0x80000004,
};

/* What they share. The arrays by player were here too, for two of them; now they are at TABLES. */
#define SHARED 0x08CDFDF0u
enum { GOT_ROOM = 0, GOT_MEMBERS = 1, SLOT_NOW = 4, MEMBERS = 8, MEMBER = 0xC, ROOM_IS = 0x14, COMMAND = 0x7C, LIFE = 0x88, RESULT = 0x8C, ON_NEWS = 0x1EC };
static const struct { uint16_t at, size; } COMMON[] = { { MEMBERS, 0xC }, { ROOM_IS, 0x68 }, { COMMAND, 0xC }, { LIFE, 4 }, { RESULT, 0x28 } };
#define COMMONS (int)(sizeof COMMON / sizeof *COMMON)

/* In the memory the PSP's system had for itself, of which nothing is left here. */
#define TABLES 0x08300000u
enum { USER, STATUS, LIVE, SCORE, HERE, KINDS };
enum { USER_SIZE = 100, STATUS_SIZE = 8, LIVE_SIZE = 8, SCORE_SIZE = 0x28 };
static const uint16_t SIZE[KINDS] = { USER_SIZE, STATUS_SIZE, LIVE_SIZE, SCORE_SIZE, 4 };
static const uint16_t AT[KINDS] = { 0, 0x200, 0x240, 0x280, 0x340 };
#define BLEND (TABLES + 0x380)
#define NAMES (TABLES + 0x400)          /* what the rooms found are called, 64 bytes each */
enum { NEWS_MEMBERS = 1, NEWS_ROOM, NEWS_COMMAND, NEWS_LIFE, NEWS_RESULT, NEWS_USER, NEWS_STATUS, NEWS_LIVE, NEWS_SCORE };

#define ALLOC      0x08AEF6C0u          /* the game's own, */
#define ALLOC_TEXT 0x08AEF75Cu
#define ROOM_MAKE  0x08A35964u          /* and a room that was found */
enum { ROOM_SIZE = 0x128, ROOM_NEXT = 0, ROOM_BEFORE = 4, ROOM_KIND = 8, ROOM_ID = 0xC, ROOM_NAME = 0x10, ROOM_SONG = 0x118, ROOM_LEVEL = 0x11C, ROOM_HOST = 0x120 };

#define HERE_KEY 0xFFFFFFFDu            /* of session_on_get: the player is on the page where all wait */

/* The song's scene. */
enum { SCENE_TOGETHER = 0x8A, SCENE_AT = 0x9C };
enum { NET_SHOWN = 0x154, NET_LIFE = 0x164, NET_OTHER = 0x16C, NET_PANEL = 0x1A0 };      /* its part for the others */
#define SONG_NEWS  0x089A12E4u         /* where it hears of them */
#define PANEL_LINE 0x089A07E8u
#define PANEL_LIFE 0x089A0870u

/* Everything below runs on the game's threads, one at a time. */
static struct {
    int me;                             /* stays when the room is gone: the song goes on alone */
    int in;                             /* in a room */
    unsigned there;                     /* as the game knows it */
    int live[LINK_PLAYERS], scored[LINK_PLAYERS], live_next;
    double since;
    int found_once;
    int row;                            /* session_on_row at work */
    int met;
} g = { .me = -1 };
static _Atomic int g_players;

int session_players(void) { return atomic_load(&g_players); }

static uint32_t table(int kind, uint32_t player) { return TABLES + AT[kind] + (player < LINK_PLAYERS ? player : 0) * SIZE[kind]; }
static uint32_t mine(void) { return g.me >= 0 ? (uint32_t)g.me : 0; }
static int others(void) { return __builtin_popcount(g.there & ~(1u << mine())); }
/* The song's part for the others, while one is on. */
static uint32_t song(void) { return psp_read32(SHARED + ON_NEWS) == SONG_NEWS ? psp_read32(SHARED + ON_NEWS + 4) : 0; }
static int gives(uint32_t v) { psp_cpu.r[2] = v; return 1; }
static uint32_t arg(int i) { return psp_cpu.r[4 + i]; }

static uint32_t call(uint32_t to, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const psp_cpu_state was = psp_cpu;
    psp_cpu.r[4] = a; psp_cpu.r[5] = b; psp_cpu.r[6] = c; psp_cpu.r[7] = d;
    psp_call_from_host(to);
    const uint32_t v = psp_cpu.r[2];
    psp_cpu = was;
    return v;
}

static void now_is(int state, int busy) {
    psp_write32(ROOM_NOW + STATE, (uint32_t)state);
    psp_write8(ROOM_NOW + BUSY, (uint8_t)busy);
    g.since = link_time();
}
static uint32_t flags(uint32_t on, uint32_t off) {
    const uint32_t f = (psp_read32(ROOM_NOW + FLAGS) | on) & ~off;
    psp_write32(ROOM_NOW + FLAGS, f);
    return f;
}
static void tell(int which, uint32_t v) {
    const uint32_t to = psp_read32(ROOM_NOW + (uint32_t)which);
    if (to) call(to, v, psp_read32(ROOM_NOW + (uint32_t)which + 4), 0, 0);
}
static void news(int kind, int player, int id) {
    const uint32_t to = psp_read32(SHARED + ON_NEWS);
    if (to) call(to, (uint32_t)kind, (uint32_t)player, (uint32_t)id, psp_read32(SHARED + ON_NEWS + 4));
}

static void put(int kind, uint32_t player) {
    if ((int)player == g.me) link_put(LINK_OF(g.me, kind), psp_mem_ptr(table(kind, player), SIZE[kind]), SIZE[kind]);
}

/* ---- the room -------------------------------------------------------------- */

typedef struct { char name[60], host[60]; uint32_t song, level; } about;
_Static_assert(sizeof(about) <= LINK_ABOUT, "a room does not fit");

static void text_of(uint32_t from, char *out, int size) {
    int n = 0;
    while (from && n < size - 1 && psp_read8(from + (uint32_t)n)) { out[n] = (char)psp_read8(from + (uint32_t)n); n++; }
    out[n] = 0;
}

static void forget(void) {
    memset(psp_mem_ptr(TABLES, 0x380), 0, 0x380);
    memset(g.live, 0, sizeof g.live);
    memset(g.scored, 0, sizeof g.scored);
}

static void gone(void) {
    link_leave();
    g.in = 0;
    g.there = 0;
    atomic_store(&g_players, 0);
}

int session_on_open(void) {
    if (!psp_read8(ROOM_NOW + OPEN)) {
        gone();
        g.found_once = 0;
        psp_write32(ROOM_NOW + FLAGS, 0);
        psp_write32(ROOM_NOW + PHASE, 0);
        now_is(OPENING, 1);
        psp_write8(ROOM_NOW + OPEN, 1);
    }
    return 1;
}

int session_on_close(void) {
    gone();
    room_close();
    psp_write32(ROOM_NOW + FLAGS, 0);
    now_is(CLOSING, 1);
    return 1;
}

int session_on_create(void) {
    if (!(psp_read32(ROOM_NOW + FLAGS) & IS_OPEN)) return 1;
    about a = { .song = arg(3), .level = arg(4) };
    text_of(arg(1), a.name, sizeof a.name);
    text_of(arg(5), a.host, sizeof a.host);
    char name[NAME_SJIS];
    if (name_for_game(name)) snprintf(a.host, sizeof a.host, "%s", name);
    const int ok = link_host(&a, sizeof a) == 0;
    call(0x08A3930Cu, SHARED, 0, 0, 0);
    forget();
    g.me = 0;
    g.in = ok;
    g.there = ok;
    now_is(ok ? CREATING : NOT_CREATED, ok);
    if (ok) room_opened();
    return 1;
}

int session_on_find(void) {
    if (!(flags(0, 0) & IS_OPEN)) return 1;
    flags(0, HAS_FOUND);
    if (!g.found_once) room_ask();
    now_is(FINDING, 1);
    return 1;
}

int session_on_join(void) {
    if (psp_read32(ROOM_NOW + PHASE) != 1) return 1;
    call(0x08A3930Cu, SHARED, 0, 0, 0);
    forget();
    link_join(psp_read32(arg(1) + ROOM_ID));
    now_is(JOINING, 1);
    return 1;
}

int session_on_leave(void) {
    gone();
    room_close();
    now_is(LEAVING, 1);
    return 1;
}

/* The song begins: nobody else can come in now. */
int session_on_shut(void) { link_open(0); room_close(); return 1; }

static void clear_found(void) {
    const uint32_t first = psp_read32(ROOM_NOW + FOUND);
    if (!first) return;
    const uint32_t kind = psp_read32(first + ROOM_KIND);
    psp_write32(ROOM_NOW + FOUND, 0);
    call(psp_read32(kind + 0xC), first + (uint32_t)(int16_t)psp_read16(kind + 8), 3, 0, 0);      /* and those after it */
}

/* The rooms the player can choose from, as the game lists them. */
static int list_found(void) {
    link_room room[16];
    const int n = link_rooms(room, 16);
    uint32_t last = ROOM_NOW + FOUND;
    int shown = 0;
    clear_found();
    for (int i = 0; i < n; i++) {
        about a;
        if (!room[i].open || room[i].players >= LINK_PLAYERS) continue;
        memcpy(&a, room[i].about, sizeof a);
        if (a.song == ~0u) {                                    /* versus.c's */
            if (room_by_code()) menu_notice("That room is for VS: choose VS to join it", "そのルームはVS用です。「VS」から参加してください");
            continue;
        }
        a.name[sizeof a.name - 1] = a.host[sizeof a.host - 1] = 0;
        const uint32_t entry = call(ALLOC, ROOM_SIZE, 0, 0, 0), name = call(ALLOC_TEXT, (uint32_t)strlen(a.name) + 1, 0, 0, 0);
        if (!entry || !name) break;
        call(ROOM_MAKE, entry, 0, 0, 0);
        psp_write32(last, entry);
        psp_write32(entry + ROOM_BEFORE, last);
        psp_write32(entry + ROOM_ID, room[i].id);
        psp_write32(entry + ROOM_NAME, name);
        memcpy(psp_mem_ptr(name, (uint32_t)strlen(a.name) + 1), a.name, strlen(a.name) + 1);
        psp_write32(entry + ROOM_SONG, a.song);
        psp_write32(entry + ROOM_LEVEL, a.level);
        const uint32_t host = NAMES + 64u * (uint32_t)shown++;
        memcpy(psp_mem_ptr(host, 64), a.host, sizeof a.host);
        psp_write32(entry + ROOM_HOST, host);
        last = entry + ROOM_NEXT;
    }
    return shown;
}

/* All scores are in. From here on everybody leaves when they have seen enough, which is no news. */
static int over(void) {
    for (int i = 0; i < LINK_PLAYERS; i++) if (g.scored[i] == 2) return 1;
    return 0;
}

/* Whoever came or went since the last frame. */
static void look_who(void) {
    const unsigned there = link_there(), was = g.there;
    g.there = there;
    atomic_store(&g_players, __builtin_popcount(there));
    for (int i = 0; i < LINK_PLAYERS; i++) {
        const unsigned bit = 1u << i;
        if (i == g.me || !((there ^ was) & bit)) continue;
        if (there & bit) { tell(ON_JOINED, (uint32_t)i); continue; }
        if (over()) continue;
        room_left(psp_mem_ptr(table(USER, (uint32_t)i), 18));
        for (int k = 0; k < KINDS; k++) if (k != SCORE || !g.scored[i]) memset(psp_mem_ptr(table(k, (uint32_t)i), SIZE[k]), 0, SIZE[k]);
        g.live[i] = 0;
        if (!song() || !others()) tell(ON_LEFT, (uint32_t)i);
        else if (g.me == 0 && psp_read8(SHARED + MEMBER + (uint32_t)i)) {       /* the song goes on with the rest */
            psp_write8(SHARED + MEMBER + (uint32_t)i, 0);
            psp_write32(SHARED + MEMBERS, (uint32_t)others() + 1);
        }
    }
}

static void take_all(void) {
    uint8_t d[LINK_RECORD];
    int r, n;
    while ((n = link_take(&r, d))) {
        if (r < COMMONS) {
            if (n != COMMON[r].size) continue;
            memcpy(psp_mem_ptr(SHARED + COMMON[r].at, (uint32_t)n), d, (size_t)n);
            if (r == 0) psp_write8(SHARED + GOT_MEMBERS, 1);
            if (r == 1) psp_write8(SHARED + GOT_ROOM, 1);
            news(NEWS_MEMBERS + r, -1, r);
            continue;
        }
        if (r < LINK_SHARED) continue;
        const int player = (r - LINK_SHARED) / LINK_OWN, kind = (r - LINK_SHARED) % LINK_OWN;
        if (kind >= KINDS || n != SIZE[kind]) continue;
        memcpy(psp_mem_ptr(table(kind, (uint32_t)player), (uint32_t)n), d, (size_t)n);
        if (kind == USER) news(NEWS_USER, player, 5 + player);
        else if (kind == STATUS) news(NEWS_STATUS, player, 7 + player);
        else if (kind == LIVE) g.live[player] = 1;
        else if (kind == SCORE) g.scored[player] = 1;
    }
    /* The song's screen looks at one of these in a frame. */
    for (int i = 0; i < LINK_PLAYERS; i++) {
        const int player = (g.live_next + i) % LINK_PLAYERS;
        if (!g.live[player]) continue;
        g.live[player] = 0;
        g.live_next = player + 1;
        news(NEWS_LIVE, player, 9 + player);
        break;
    }
    /* And goes on to the result when it has heard of a score: that is when all are there. */
    int all = 0, last = -1;
    for (int i = 0; i < LINK_PLAYERS; i++) if (i != g.me && g.there >> i & 1) { all++; if (g.scored[i] == 1) { all--; last = i; } }
    if (last >= 0 && !all) {
        for (int i = 0; i < LINK_PLAYERS; i++) if (g.scored[i]) g.scored[i] = 2;
        news(NEWS_SCORE, last, 11 + last);
    }
}

/* The panels of the others: the game keeps the first of the three up to date. */
static int player_of(uint32_t net, uint32_t panel) {
    for (uint32_t i = 0; i < LINK_PLAYERS; i++) if (i != mine() && g.there >> i & 1 && psp_read32(net + NET_PANEL + i * 4) == panel) return (int)i;
    return -1;
}
static uint32_t life_of(int player) { return player < 0 ? 0 : psp_read32(table(LIVE, (uint32_t)player) + 4); }

static void show_panels(void) {
    static unsigned frame;
    const uint32_t net = song();
    if (!net || !psp_read8(net + NET_SHOWN) || frame++ % 10) return;
    for (uint32_t panel = 2; panel < LINK_PLAYERS; panel++) {
        const int player = player_of(net, panel);
        if (player < 0) continue;
        call(PANEL_LINE, net, panel, (uint32_t)link_quality(player), 0);
        call(PANEL_LIFE, net, panel, life_of(player), 0);
    }
}
int session_on_panel_line(void) { if (arg(1) == 1 && g.in) psp_cpu.r[6] = (uint32_t)link_quality(player_of(arg(0), 1)); return 0; }
int session_on_panel_life(void) { if (arg(1) == 1 && g.in) psp_cpu.r[6] = life_of(player_of(arg(0), 1)); return 0; }

/* The host has made the average of its own life and that of the player it heard of last: make it all of them. */
static void share_life(void) {
    const uint32_t net = song();
    if (!net || others() < 2) return;
    int32_t sum = 2 * (int32_t)psp_read32(SHARED + LIFE) - (int32_t)life_of((int)psp_read32(net + NET_OTHER));
    for (int i = 0; i < LINK_PLAYERS; i++) if (i != g.me && g.there >> i & 1) sum += (int32_t)life_of(i);
    psp_write32(SHARED + LIFE, (uint32_t)(sum / (others() + 1)));
    psp_write32(net + NET_LIFE, psp_read32(SHARED + LIFE));
}

int session_on_update(void) {
    if (!psp_read8(ROOM_NOW + OPEN)) return 1;
    const double waited = link_time() - g.since;
    const link_state link = link_now();
    switch ((int)psp_read32(ROOM_NOW + STATE)) {
    case OPENING:
        flags(IS_OPEN | IS_READY, 0);
        psp_write32(ROOM_NOW + PHASE, 1);
        now_is(OPENED, 0);
        break;
    case CLOSING:
        clear_found();
        now_is(CLOSED, 0);
        psp_write8(ROOM_NOW + OPEN, 0);
        return 1;
    case CREATING:
        flags(HAS_ROOM, 0);
        now_is(CREATED, 0);
        break;
    case FINDING:
        if (!room_asked()) { g.since = link_time(); break; }
        if (link != LINK_LOOKING) { now_is(HAVE_FOUND, 0); flags(HAS_FOUND, 0); break; }
        if (!g.found_once && waited < 700) break;                /* they need a moment to answer */
        if (!list_found() && !g.found_once && waited < 2500) break;
        g.found_once = 1;
        flags(HAS_FOUND, 0);
        now_is(HAVE_FOUND, 0);
        break;
    case JOINING:
        if (link == LINK_GUEST && link_there() >> link_me() & 1) {
            g.me = link_me();
            g.in = 1;
            g.there = 1u << g.me;
            flags(HAS_JOINED, 0);
            now_is(JOINED, 0);
        } else if (link != LINK_JOINING && link != LINK_GUEST) {
            gone();
            now_is(NOT_JOINED, 0);
        }
        break;
    case LEAVING:
        flags(0, HAS_ROOM | HAS_JOINED | HAS_LOST);
        now_is(LEFT, 0);
        break;
    default: break;
    }
    if (g.in && link == LINK_LOST) {
        gone();
        if (!over()) { flags(HAS_LOST, 0); tell(ON_CLOSED, 0); }
    }
    if (g.in) { look_who(); take_all(); show_panels(); link_flush(); }
    room_step(g.in && g.me == 0 && !song());
    return 1;
}

int session_on_dialog(void) { return 1; }                       /* the PSP's own, to turn the network on with */
int session_on_switch(void) { return gives(0); }                /* the wireless one: not off */

/* ---- the session ----------------------------------------------------------- */

int session_on_active(void)  { return gives((uint32_t)g.in); }
int session_on_time(void)    { return gives((uint32_t)(int64_t)link_time()); }
int session_on_me(void)      { return gives(g.in ? (uint32_t)g.me : ~0u); }
int session_on_host(void)    { return gives(g.in ? 0 : ~0u); }
int session_on_there(void)   { return gives(g.in && arg(0) < LINK_PLAYERS && g.there >> arg(0) & 1); }
int session_on_here(void)    { return gives((uint32_t)g.in); }
int session_on_count(void)   { return gives(g.in ? (uint32_t)__builtin_popcount(g.there) : 0); }
int session_on_quality(void) { return gives((uint32_t)link_quality((int)arg(0))); }
int session_on_worst(void) {
    int q = g.in ? 100 : 0;
    for (int i = 0; i < LINK_PLAYERS; i++) if (i != g.me && g.there >> i & 1 && link_quality(i) < q) q = link_quality(i);
    return gives((uint32_t)q);
}
int session_on_get(void) { return gives(arg(0) == HERE_KEY && arg(1) < LINK_PLAYERS && g.in ? psp_read32(table(HERE, arg(1))) : 0); }
int session_on_set(void) {
    if (arg(0) != HERE_KEY || arg(1) >= LINK_PLAYERS || !g.in) return 1;
    psp_write32(table(HERE, arg(1)), arg(2));
    put(HERE, arg(1));
    return 1;
}
int session_on_quit(void) {                                     /* it takes the others to be gone */
    if (g.in) { gone(); flags(HAS_LOST, 0); tell(ON_CLOSED, 0); }
    return 1;
}
int session_on_entry(void) { return 1; }

/* ---- what the players share ------------------------------------------------ */

int session_on_shared(void) {
    const uint32_t id = arg(1);
    if (id < (uint32_t)COMMONS && g.in && g.me == 0) {
        if (id == 3) share_life();
        link_put((int)id, psp_mem_ptr(arg(2), COMMON[id].size), COMMON[id].size);
        if (id == 1) link_open(1);                              /* the host is where the others can come in */
    }
    return 1;
}

int session_on_user(void)        { return gives(table(USER, arg(1))); }
int session_on_user_send(void)   { put(USER, mine()); return 1; }
int session_on_user_set(void) {
    memcpy(psp_mem_ptr(table(USER, mine()), USER_SIZE), psp_mem_ptr(arg(1), USER_SIZE), USER_SIZE);
    char name[NAME_SJIS];                                       /* it begins with the nickname */
    if (name_for_game(name)) memcpy(psp_mem_ptr(table(USER, mine()), NAME_SJIS), name, NAME_SJIS);
    put(USER, mine());
    return 1;
}
int session_on_user_clear(void)  { memset(psp_mem_ptr(table(USER, arg(1)), USER_SIZE), 0, USER_SIZE); return 1; }
int session_on_status(void)      { return gives(table(STATUS, arg(1))); }
int session_on_status_mine(void) { return gives(table(STATUS, mine())); }
int session_on_status_send(void) { put(STATUS, mine()); return 1; }
int session_on_status_seen(void) {
    for (uint32_t i = 0; i < LINK_PLAYERS; i++)
        if (psp_read8(SHARED + MEMBER + i)) psp_write32(table(STATUS, i), psp_read32(table(STATUS, i)) & ~1u);
    return 1;
}
int session_on_live(void)        { return gives(table(LIVE, arg(1))); }
int session_on_live_mine(void)   { return gives(table(LIVE, mine())); }
int session_on_live_send(void)   { put(LIVE, mine()); return 1; }
int session_on_score_mine(void)  { return gives(table(SCORE, mine())); }
int session_on_score_send(void)  { g.scored[mine()] = 1; put(SCORE, mine()); return 1; }

/* The game asks for the other's score, to add it to the player's own and halve that. With more than one
 * other it is given what makes that the average of all. */
int session_on_score(void) {
    int32_t sum[SCORE_SIZE / 4] = { 0 };
    int n = 0;
    for (uint32_t p = 0; p < LINK_PLAYERS; p++) {
        if (p != mine() && g.scored[p] != 2) continue;
        for (uint32_t i = 0; i < SCORE_SIZE / 4; i++) sum[i] += (int32_t)psp_read32(table(SCORE, p) + i * 4);
        n++;
    }
    if (n <= 2) return gives(table(SCORE, arg(1)));
    for (uint32_t i = 0; i < SCORE_SIZE / 4; i++)
        psp_write32(BLEND + i * 4, (uint32_t)(2 * sum[i] / n - (int32_t)psp_read32(table(SCORE, mine()) + i * 4)));
    return gives(BLEND);
}

int session_on_reset(void) {
    psp_write32(SHARED + SLOT_NOW, ~0u);
    psp_write32(SHARED + MEMBERS, 0);
    psp_write32(SHARED + MEMBER, 0);
    psp_write32(SHARED + MEMBER + 4, ~0u);
    psp_write32(SHARED + COMMAND, (psp_read32(SHARED + COMMAND) & ~1u) | 0x1FE);
    memset(psp_mem_ptr(table(STATUS, 0), STATUS_SIZE * LINK_PLAYERS), 0, STATUS_SIZE * LINK_PLAYERS);
    return 1;
}

int session_on_members(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < LINK_PLAYERS; i++) n += psp_read8(SHARED + MEMBER + i) != 0;
    return gives(n);
}

/* The slot of the nth player there is, or -1. */
int session_on_nth(void) {
    uint32_t n = arg(1) + (g.met ? 2 : 0);
    for (uint32_t i = 0; i < LINK_PLAYERS; i++) if (psp_read8(SHARED + MEMBER + i) && !n--) return gives(i);
    return gives(~0u);
}

/* ---- pages and the song's screen ------------------------------------------- */

/* A line of the list of players, of which the page fills two. */
int session_on_row(void) {
    if (g.row || arg(1) != 1) return 0;
    const psp_cpu_state was = psp_cpu;
    g.row = 1;
    for (uint32_t i = 1; i < LINK_PLAYERS; i++) {
        psp_cpu = was;
        psp_cpu.r[5] = i;
        psp_call_from_host(0x088DA9F0u);
    }
    g.row = 0;
    psp_cpu = was;
    return 1;
}

/* The players met, two of them: once more for the other two. */
int session_on_met(void) {
    if (g.met || session_players() <= 2) return 0;
    const psp_cpu_state was = psp_cpu;
    g.met = 1;
    psp_call_from_host(0x088DB2E4u);
    g.met = 0;
    psp_cpu = was;
    return 0;
}

/* Whether the host can begin: there is somebody, and all of them are on the page. */
int session_on_ready(void) {
    int ready = g.in && others() && !psp_read8(ROOM_NOW + BUSY) && !(psp_read32(psp_read32(0x08C916A0u) + 0x100) & 4);
    for (uint32_t i = 0; i < LINK_PLAYERS; i++) if (g.there >> i & 1 && !psp_read32(table(HERE, i))) ready = 0;
    return gives((uint32_t)ready);
}

/* Before the game looks whether the other player is still there. It takes one who has not said they are
 * for one who left, as loading from a disc always took longer than that. Here it does not, and their
 * word may have the world to cross: they have to have been there to be gone. And it is not over while
 * anybody else is left, nor once all scores are in. */
int session_on_watch(void) {
    static int seen;
    const uint32_t scene = arg(0), at = psp_read32(scene + SCENE_AT);
    if (at < 4 || at > 0x13) { seen = 0; return 0; }
    int there = 0;
    for (uint32_t i = 0; i < LINK_PLAYERS; i++) there |= i != mine() && g.there >> i & 1 && psp_read8(table(STATUS, i) + 4);
    seen |= there;
    psp_write8(scene + SCENE_TOGETHER, there || !seen || over());
    return 0;
}
