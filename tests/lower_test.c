/* The 3DS version's lower screen, on this computer: tests/lower.sh. Draws every page with made-up numbers into pictures, in
 * both languages, and checks what touches do. Nothing of the game is needed. */
#include "../console/3ds/lower.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
#define CHECK(x) do { if (!(x)) { printf("lower_test.c:%d: %s\n", __LINE__, #x); g_failed = 1; } } while (0)

static void save(const char *dir, const char *name, int english) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s-%s.ppm", dir, name, english ? "en" : "ja");
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 %d %d 255\n", LOWER_W, LOWER_H);
    for (int y = 0; y < LOWER_H; y++) for (int x = 0; x < LOWER_W; x++) { const uint8_t *p = draw_canvas + (x * LOWER_H + LOWER_H - 1 - y) * 3; fputc(p[2], f); fputc(p[1], f); fputc(p[0], f); }
    fclose(f);
}

static lower_state song(lower_place place, int number, int level) {
    lower_state s = { .place = place, .page = place == L_LIST ? 500 : 530, .songs = 30, .row = 4, .mine = 0x2000003Cu, .song = number, .level = level, .stars = { 2, 4, 5, 6 }, .open = { 1, 1, 1, 0 },
        .best = 1234567, .best_combo = 321, .plays = 12, .cleared = 1, .owned = 5, .done = 3 };
    strcpy(s.title, "ロゼッタ"); strcpy(s.artist, "トオカＰ"); strcpy(s.tempo, "132");
    return s;
}

/* What the game would do with the buttons: the cursor moves once for each press. */
static int follow(lower_state *s, int *at, uint32_t less, uint32_t more, int count, int frames, uint32_t *seen) {
    uint32_t was = 0;
    int presses = 0;
    lower_view v;
    for (int i = 0; i < frames; i++) {
        const uint32_t b = lower_touch(s, 0, 0, 0, 0, &v), now = b & ~was;
        if (now & less) { *at = (*at + count - 1) % count; presses++; }
        if (now & more) { *at = (*at + 1) % count; presses++; }
        *seen |= now;
        was = b;
    }
    return presses;
}
static uint32_t tap(const lower_state *s, int x, int y) {
    lower_view v;
    uint32_t b = 0;
    for (int i = 0; i < 4; i++) b |= lower_touch(s, 1, x, y, 0, &v);
    return b | lower_touch(s, 0, 0, 0, 0, &v);
}

static void touches(void) {
    lower_state s = { .place = L_HOME, .page = 200, .items = 7, .item = 2, .songs = 30 };
    lower_view v;
    uint32_t seen = 0;
    CHECK(!tap(&s, 80, 190));                           /* the last: "Other", four further down */
    CHECK(follow(&s, &s.item, B_UP, B_DOWN, 7, 200, &seen) == 4 && s.item == 6 && seen & B_CIRCLE);
    seen = 0;
    tap(&s, 80, 50);
    follow(&s, &s.item, B_UP, B_DOWN, 7, 200, &seen);
    CHECK(s.item == 0 && seen & B_CIRCLE && !(seen & B_DOWN));

    s = (lower_state){ .place = L_HOME, .page = 600, .items = 5, .item = 4 };           /* the shop: it goes round */
    seen = 0;
    tap(&s, 240, 50);
    CHECK(follow(&s, &s.item, B_UP, B_DOWN, 5, 200, &seen) == 2 && s.item == 1 && !(seen & B_UP) && seen & B_CIRCLE);
    seen = 0;
    tap(&s, 260, 194);
    follow(&s, &s.item, B_UP, B_DOWN, 5, 60, &seen);
    CHECK(seen == B_CROSS);
    s = (lower_state){ .place = L_PAGE, .page = 400 };                                  /* the room, its menu closed */
    seen = 0;
    tap(&s, 210, 225);
    follow(&s, &s.item, B_UP, B_DOWN, 5, 60, &seen);
    CHECK(seen == B_TRIANGLE);

    s = (lower_state){ .place = L_HOME, .page = 200, .items = 7, .item = 2 };           /* the other language, once */
    CHECK(tap(&s, 270, 12) == B_LANGUAGE);
    for (int i = 0; i < 60; i++) CHECK(!lower_touch(&s, 0, 0, 0, 0, &v));

    s = song(L_LIST, 4, 0);                             /* songs in rows 2, 3, 4, 5 and 30 */
    s.mine = 0x20000024u; s.row = 2;
    seen = 0;
    tap(&s, 290, 60);
    CHECK(follow(&s, &s.row, B_UP, B_DOWN, 30, 200, &seen) == 3 && s.row == 29 && seen == B_UP);       /* round, the short way */
    seen = 0;
    tap(&s, 200, 160);
    CHECK(follow(&s, &s.level, B_LEFT, B_RIGHT, 4, 200, &seen) == 2 && s.level == 2 && seen == B_RIGHT);
    seen = 0;
    tap(&s, 280, 160);                                  /* closed */
    follow(&s, &s.level, B_LEFT, B_RIGHT, 4, 60, &seen);
    CHECK(!seen);
    seen = 0;
    tap(&s, 260, 212);
    follow(&s, &s.level, B_LEFT, B_RIGHT, 4, 60, &seen);
    CHECK(seen == B_CIRCLE);
    s.song = 0;
    seen = 0;
    tap(&s, 260, 212);
    follow(&s, &s.level, B_LEFT, B_RIGHT, 4, 60, &seen);
    CHECK(!seen);

    /* A game that does not follow is asked once, and left alone. */
    s = (lower_state){ .place = L_HOME, .page = 200, .items = 7, .item = 2 };
    int elsewhere = 0;
    seen = 0;
    tap(&s, 80, 50);
    CHECK(follow(&s, &elsewhere, B_UP, B_DOWN, 7, 400, &seen) == 1 && !(seen & B_CIRCLE));
    /* The player's own buttons end a wish. */
    tap(&s, 80, 50);
    lower_touch(&s, 0, 0, 0, B_UP, &v);
    for (int i = 0; i < 20; i++) lower_touch(&s, 0, 0, 0, 0, &v);
    seen = 0;
    follow(&s, &elsewhere, B_UP, B_DOWN, 7, 100, &seen);
    CHECK(!seen);

    /* In a song: every point is a button of the level, at once and for as long as it is held. */
    static const uint32_t OF[4] = { B_RIGHT | B_CIRCLE, B_UP | B_TRIANGLE, B_LEFT | B_SQUARE, B_DOWN | B_CROSS };
    for (int level = 0; level < 4; level++) {
        s = song(L_PLAYING, 4, level);
        uint32_t all = 0, may = 0;
        for (int i = 0; i <= level; i++) may |= OF[i];
        for (int x = 2; x < LOWER_W; x += 7) for (int y = 24; y < 190; y += 7) {
            lower_touch(&s, 0, 0, 0, 0, &v);
            const uint32_t b = lower_touch(&s, 1, x, y, 0, &v);
            CHECK(b && !(b & (b - 1)) && !(b & ~may) && ((b & 0xF0) != 0) == (x < 160));
            all |= b;
        }
        CHECK(all == may);
        lower_touch(&s, 0, 0, 0, 0, &v);
        const uint32_t first = lower_touch(&s, 1, 10, 100, 0, &v);
        for (int i = 0; i < 50; i++) CHECK(lower_touch(&s, 1, 10, 100, 0, &v) == first);
        CHECK(lower_touch(&s, 1, 310, 100, B_UP, &v) != first && v.held & B_UP);        /* it slides; and with the player's own */
        CHECK(!lower_touch(&s, 0, 0, 0, 0, &v));
    }
    /* A finger that is still down when the page changes does nothing there. */
    s = song(L_READY, 4, 0);
    lower_touch(&s, 1, 260, 212, 0, &v);
    s.place = L_LIST; s.page = 500;
    for (int i = 0; i < 5; i++) CHECK(!lower_touch(&s, 1, 260, 212, 0, &v));
    CHECK(!lower_touch(&s, 0, 0, 0, 0, &v));
    for (int i = 0; i < 20; i++) CHECK(!lower_touch(&s, 0, 0, 0, 0, &v));
    s = (lower_state){ .place = L_PAGE, .page = 610 };
    CHECK(tap(&s, 282, 140) == B_CIRCLE && tap(&s, 84, 96) == B_UP && tap(&s, 40, 48) == B_L && !tap(&s, 160, 40));
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    touches();
    for (int english = 0; english < 2; english++) {
        lower_view v = { .english = english, .down = -1 };
        area d;
        #define SHOW(name, ...) do { v.s = (lower_state)__VA_ARGS__; d = lower_draw(&v); CHECK(d.w == LOWER_W && d.h == LOWER_H); save(dir, name, english); d = lower_draw(&v); CHECK(!d.w); } while (0)
        SHOW("1-idle", { .place = L_IDLE });
        SHOW("2-home", { .place = L_HOME, .page = 200, .items = 7, .item = 2, .songs = 30, .owned = 5, .done = 3 });
        SHOW("4-locked", { .place = L_LIST, .page = 500, .songs = 30, .row = 9 });
        const lower_state l = song(L_LIST, english ? 10 : 4, 1), r = song(L_READY, english ? 28 : 4, 2), w = song(L_LOADING, 4, 2);
        v.s = l; d = lower_draw(&v); CHECK(d.w); save(dir, "3-list", english);
        SHOW("5-ready", r);
        SHOW("6-loading", w);
        for (int level = 0; level < 4; level++) {
            char name[16];
            snprintf(name, sizeof name, "7-play%d", level);
            v.s = song(L_PLAYING, 5, level);
            v.s.score = 204350; v.s.combo = 87; v.s.life = 20 + level * 25; v.s.part = 100;
            v.held = level == 1 ? B_TRIANGLE : level == 3 ? B_LEFT | B_CROSS : 0;
            d = lower_draw(&v); CHECK(d.w == LOWER_W); save(dir, name, english);
            v.held |= B_CIRCLE;
            d = lower_draw(&v); CHECK(d.w == 158 && d.x == 162);        /* a press draws one half, and no more */
        }
        v.held = 0;
        lower_state e = song(L_RESULT, 4, 1);
        e.score = 987654; e.combo = 210; e.fresh = 1; e.count[0] = 180; e.count[1] = 24; e.count[2] = 6; e.count[3] = 1; e.count[4] = 0;
        SHOW("8-result", e);
        v.held = B_CIRCLE;
        SHOW("9-page", { .place = L_PAGE, .page = 800 });
        SHOW("9-title", { .place = L_PAGE, .page = 150 });
        v.held = 0;
        SHOW("9-shop", { .place = L_HOME, .page = 600, .items = 5, .item = 3 });
        SHOW("9-room", { .place = L_PAGE, .page = 400 });
        SHOW("9-roommenu", { .place = L_HOME, .page = 400, .items = 7, .item = 3 });
        SHOW("9-mydata", { .place = L_HOME, .page = 300, .items = 4, .item = 2 });
    }
    puts(g_failed ? "the lower screen: FAILED" : "the lower screen: all right");
    return g_failed;
}
