/* What the game is doing, from its memory. Its pages are trees of named elements, as in Silverlight. */
#include "lower.h"
#include "../rt/rt.h"
#include <psprecomp/mem.h>
#include <string.h>

#define GAME    0x08C916A0u         /* where the addresses are of the game's data, */
#define WINDOWS 0x08C9169Cu         /* and of its pages: */
enum { PAGES = 4 };                 /* from and to; each is (its file's name, what it is, count of owners) */
enum { PAGE_ROOT = 8, PAGE_STATE = 0x54, PAGE_THERE = 2 };
enum { ELEMENT_FLAGS = 0, ELEMENT_KIND = 0xAC, ELEMENT_NAME = 0xB0, ELEMENT_INSIDE = 0x1D4, ELEMENT_SEEN = 0x218, LIST_AT = 0x264, HIDDEN = 0x100 };
enum { ROW = 0x10, HERE = 0x1C, SONG = 0x20, LEVEL = 0x28, RECORDS = 0x1AF0, SONGS = 0x1B00 };             /* in the game's data */
enum { ID = 0x08, TITLE = 0x10, ARTIST = 0x14, TEMPO = 0x44, STARS = 0x48 };           /* in a song */
enum { BEST = 0x70, COMBO = 0x80, OPEN = 0x94, PLAYS = 0xA4, CLEARS = 0xB4 };          /* in the player's record of it, for each level */
enum { PLAYER = 0x1D90, ENDING = 0xF0 };                /* the list the player is in; there, having seen the ending */
#define FIRST 3                     /* the row in the middle of the page, from the one the game counts from */
enum { SCENE_STEP = 0x9C, STEP_READY = 4, STEP_PLAYING = 5, STEP_RESULT = 0xB, STEP_LEAVING = 0x14 };
enum { TALLY = 0x1BF8, NOTES = 0x1C18, TIME = 0x1C78, LIFE = 0x1CA8, THIS_SONG = 0x37DC, THIS_LEVEL = 0x37E0 };       /* in the rhythm game */
#define RESULT  0x08CE1F80u
#define PATIENCE 40                 /* frames in which there may be nothing, between two pages */

/* Everything goes by here: an address that has become wrong must not stop the game. */
static int good(uint32_t a, uint32_t size) { return !(a & 3) && a >= 0x08C40000u && a < 0x0A000000u - size; }
static uint32_t word(uint32_t a) { return good(a, 4) ? psp_read32(a) : 0; }
static float real(uint32_t a) { union { uint32_t u; float f; } c = { word(a) }; return c.f; }
static int text(uint32_t at, char *to, int size) {          /* a string of the game's: from, to */
    const uint32_t from = word(at), n = word(at + 4) - from;
    to[0] = 0;
    if (from < 0x08C40000u || from >= 0x0A000000u - 256 || n >= (uint32_t)size) return 0;
    for (uint32_t i = 0; i < n; i++) to[i] = (char)psp_read8(from + i);
    to[n] = 0;
    return (int)n;
}

/* The list in a page; not every one has a name. */
static uint32_t list_in(uint32_t element) {
    const uint32_t list = word(element + ELEMENT_INSIDE);
    char s[16];
    int most = 64;
    for (uint32_t n = word(list); n && n != list && most--; n = word(n)) {
        const uint32_t e = word(n + 8);
        if (text(word(e + ELEMENT_KIND), s, sizeof s) && !strcmp(s, "ListBox")) return e;
    }
    return 0;
}
static int inside(uint32_t element) {
    const uint32_t list = word(element + ELEMENT_INSIDE);
    int k = 0;
    for (uint32_t n = word(list); n && n != list && k < 64; n = word(n)) k++;
    return k;
}

/* The page that counts: the last one that is no background and no part of another. */
static uint32_t page(int *number) {
    const uint32_t windows = word(WINDOWS), to = word(windows + PAGES + 4);
    uint32_t found = 0;
    int most = 40;
    *number = -1;
    for (uint32_t at = word(windows + PAGES); at && at < to && most--; at += 12) {
        char s[48];
        const uint32_t p = word(at + 4);
        int n = 0, digits = 0;
        if (!text(word(at), s, sizeof s) || !(word(p + PAGE_STATE) & PAGE_THERE)) continue;
        for (const char *c = s; *c >= '0' && *c <= '9'; c++, digits++) n = n * 10 + *c - '0';
        if (!digits || n < 100 || n == 111 || n == 501 || n == 620 || n == 810 || n == 2000 || n == 10000) continue;
        if (n == 110 && strncmp(s, "0110_BG", 7) == 0) continue;
        if (n == 5000) {                        /* the questions: always there, but mostly hidden */
            const uint32_t root = word(p + PAGE_ROOT);
            const uint32_t list = word(root + ELEMENT_INSIDE), first = word(word(list) + 8);
            if (!first || word(first + ELEMENT_FLAGS) & HIDDEN) continue;
        }
        *number = n;
        found = p;
    }
    return found;
}

static void look_at_song(lower_state *s, uint32_t game) {
    const uint32_t from = word(game + SONGS), n = (word(game + SONGS + 4) - from) / 4;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        const uint32_t g = word(from + i * 4);
        char sjis[64];
        if ((int)word(g + ID) != s->song) continue;
        text(word(g + TITLE), sjis, sizeof sjis);
        text_from_sjis(sjis, s->title, sizeof s->title);
        text(word(g + ARTIST), sjis, sizeof sjis);
        text_from_sjis(sjis, s->artist, sizeof s->artist);
        text(word(g + TEMPO), sjis, sizeof sjis);
        text_from_sjis(sjis, s->tempo, sizeof s->tempo);
        for (uint32_t k = 0; k < 4; k++) s->stars[k] = (int)word(g + STARS + k * 4);
    }
}

static uint32_t record_of(uint32_t game, int song) {
    const uint32_t from = word(game + RECORDS), n = (word(game + RECORDS + 4) - from) / 4;
    for (uint32_t i = 0; i < n && i < 64; i++) { const uint32_t r = word(from + i * 4); if ((int)word(r + ID) == song) return r; }
    return 0;
}

static void look_at_records(lower_state *s, uint32_t game) {
    const uint32_t from = word(game + SONGS), n = (word(game + SONGS + 4) - from) / 4;
    s->songs = n <= 32 ? (int)n : 0;
    for (int i = 0; i < s->songs; i++) {
        const uint32_t r = record_of(game, (int)word(word(from + (uint32_t)i * 4) + ID));
        int done = 0;
        for (uint32_t k = 0; k < 4; k++) done |= word(r + CLEARS + k * 4) != 0;
        s->done += done;
        if (word(r + OPEN)) { s->mine |= 1u << i; s->owned++; }
    }
}

static void look_at_record(lower_state *s, uint32_t game) {
    const uint32_t r = s->song > 0 ? record_of(game, s->song) : 0, k = (uint32_t)s->level * 4;
    for (uint32_t i = 0; i < 4; i++) s->open[i] = word(r + OPEN) && (i < 3 || word(word(word(game + PLAYER)) + ENDING));     /* a song is there with three levels, and with the last after the ending */
    s->best = (int)word(r + BEST + k);
    s->best_combo = (int)word(r + COMBO + k);
    s->plays = (int)word(r + PLAYS + k);
    s->cleared = word(r + CLEARS + k) != 0;
}

static void set_level(lower_state *s, uint32_t level) { s->level = level >= 1 && level <= 4 ? (int)level - 1 : 0; }

static uint32_t g_playing;          /* the rhythm game, while a song plays */
static int g_best;                  /* what it was when the song began */
static int look_at_scene(lower_state *s, uint32_t game) {
    static uint32_t scene, rhythm, time;
    static int gone, still, begun;
    g_playing = 0;
    if (rt_seen[1]) { rhythm = rt_seen[1]; rt_seen[1] = 0; }
    if (rt_seen[0]) { scene = rt_seen[0]; rt_seen[0] = 0; gone = 0; }
    else if (++gone > 4) { scene = rhythm = 0; return 0; }
    if (!scene) return 0;
    const uint32_t step = word(scene + SCENE_STEP);
    s->song = (int)word(game + SONG);
    set_level(s, word(game + LEVEL));
    s->place = L_LOADING;
    if (rhythm && step >= STEP_READY && step < STEP_LEAVING) {
        s->song = (int)word(rhythm + THIS_SONG);
        set_level(s, word(rhythm + THIS_LEVEL));
    }
    look_at_song(s, game);
    look_at_record(s, game);
    if (!rhythm || step < STEP_READY) { g_best = s->best; still = begun = 0; return 1; }
    if (step >= STEP_RESULT) {
        s->place = L_RESULT;
        s->score = (int)word(RESULT);
        s->combo = (int)word(RESULT + 4);
        s->failed = word(RESULT + 19 * 4) != 2 || word(RESULT + 7 * 4) >= 4;        /* how it ended, and the grade */
        for (uint32_t i = 0; i < 5; i++) s->count[i] = (int)word(RESULT + 8 + i * 4);
        s->fresh = s->score > g_best;
        return 1;
    }
    const uint32_t tally = word(rhythm + TALLY), now = word(rhythm + TIME), notes = word(rhythm + NOTES);
    const float score = real(tally + 4) * real(tally + 0x30) + real(tally + 8), life = real(rhythm + LIFE);
    s->place = L_PLAYING;
    if (step == STEP_PLAYING) g_playing = rhythm;
    s->score = score > 0 && score < 1e8f ? (int)score : 0;
    s->combo = (int)word(tally + 0x3C);
    s->life = life > 0 ? life < 100 ? (int)(life + .99f) : 100 : 0;
    const uint32_t end = notes && notes < 4096 ? word(word(word(tally + 0x44) + (notes - 1) * 4) + 8) : 0;       /* the last note's time */
    s->part = end ? now >= end ? 256 : (int)(now * 256ull / end) : 0;
    /* The song's clock stands still in a pause, and then its menu needs other buttons. It does so before the song begins, too. */
    if (now == time && step == STEP_PLAYING) still += begun; else { still = 0; begun = now != time && step == STEP_PLAYING; }
    time = now;
    if (still > 20) { s->place = L_PAGE; s->page = 0; }
    return 1;
}

void lower_look(lower_state *s) {
    static lower_state last;
    static int nothing;
    const uint32_t game = word(GAME);
    memset(s, 0, sizeof *s);
    if (!game) return;
    if (look_at_scene(s, game)) { last = *s; nothing = 0; return; }
    const uint32_t p = page(&s->page);
    if (!p) {
        if (++nothing <= PATIENCE) *s = last;
        return;
    }
    nothing = 0;
    s->place = L_PAGE;
    if (s->page == 200 || s->page == 300 || s->page == 400 || s->page == 600) {
        const uint32_t list = list_in(word(p + PAGE_ROOT));
        const int first = s->page == 200;       /* its list begins with an empty row */
        if (first) look_at_records(s, game);
        if (list && (s->page != 400 || word(list + ELEMENT_SEEN) & 2)) {        /* the room's menu opens and closes */
            s->place = L_HOME;
            s->items = inside(list) - first;
            s->item = (int)word(list + LIST_AT) - first;
        }
    } else if (s->page == 500 || s->page == 530) {
        const uint32_t from = word(game + SONGS);
        s->place = s->page == 500 ? L_LIST : L_READY;
        look_at_records(s, game);
        if (s->songs) s->row = ((int)word(game + ROW) + FIRST) % s->songs;
        s->song = (int)word(game + (s->page == 500 ? HERE : SONG));
        if (s->song <= 0 || !(s->mine >> s->row & 1) || (s->page == 500 && (int)word(word(from + (uint32_t)s->row * 4) + ID) != s->song)) s->song = s->page == 500 ? 0 : s->song;
        set_level(s, word(game + LEVEL));
        if (s->song > 0) look_at_song(s, game);
        look_at_record(s, game);
    }
    last = *s;
}

#ifdef SCRIPT
/* A test: every song is there to play, nobody fails, and notes are hit now and then. What to press, too. */
uint32_t lower_test(void) {
    static uint32_t n;
    const uint32_t game = word(GAME);
    n++;
    if (!game) return 0;
    const uint32_t from = word(game + RECORDS), many = (word(game + RECORDS + 4) - from) / 4;
    if (many <= 64) for (uint32_t i = 0; i < many; i++) {
        const uint32_t r = word(from + i * 4);
        if (r) *(uint32_t *)rt_ptr(r + OPEN) = 1;
    }
    const uint32_t player = word(word(game + PLAYER));
    if (player) *(uint32_t *)rt_ptr(player + ENDING) = 1;
    if (!g_playing) return 0;
    const float full = 100;
    memcpy(rt_ptr(g_playing + LIFE), &full, 4);
    return n % 12 < 4 ? n / 12 % 2 ? 0x2020 : 0x4040 : 0;
}
#endif
