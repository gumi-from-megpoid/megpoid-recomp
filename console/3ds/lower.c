#include "lower.h"
#include "lower_text.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* The game's own colours: its orange plates, the dark wall of lamps, lime, and the pink of its heart buttons. */
#define ORANGE 0xF69E00u
#define DEEP   0xEC7606u
#define RUST   0x9C3E00u
#define DARK   0x231815u
#define LAMP   0x5E4C46u
#define LIME   0xA8D218u
#define GREEN  0x2E9C2Eu
#define PINK   0xEE86AEu
#define ROSE   0xD6447Eu
#define PALE   0xFFE3EEu
#define CREAM  0xFDEBCBu
#define RED    0xE4281Cu
#define YELLOW 0xFFE23Cu
#define WHITE  0xFFFFFFu
#define GREY   0x8C837Eu

/* ---- where there is something to touch ------------------------------------------ */

enum { NOTHING = -1, HOME = 0, LEVELS = 16, PREVIOUS = 20, NEXT, PLAY, BACK, CHANGE, MENU, PAUSE, LANGUAGE, LEFT_PADS, RIGHT_PADS, KEYS = 32 };
typedef struct { int id, x, y, w, h; } spot;

static const struct { uint32_t button; int16_t x, y, w, h; } KEY[] = {      /* of the page of buttons */
    { B_UP, 62, 74, 44, 44 }, { B_DOWN, 62, 162, 44, 44 }, { B_LEFT, 16, 118, 44, 44 }, { B_RIGHT, 108, 118, 44, 44 },
    { B_TRIANGLE, 214, 72, 44, 44 }, { B_CROSS, 214, 164, 44, 44 }, { B_SQUARE, 168, 118, 44, 44 }, { B_CIRCLE, 260, 118, 44, 44 },
    { B_L, 8, 34, 64, 30 }, { B_R, 248, 34, 64, 30 }, { B_SELECT, 92, 212, 64, 22 }, { B_START, 164, 212, 64, 22 } };
enum { KEY_COUNT = sizeof KEY / sizeof *KEY };

enum { PAD_Y = 24, PAD_W = 158, PAD_H = 166, PAD_RIGHT = 162 };

/* The menu that is on the page, or the first. */
static int hearts(const lower_state *s) { for (int i = 0; i < (int)(sizeof HEARTS / sizeof *HEARTS); i++) if (HEARTS[i].page == s->page) return i; return 0; }

static int spots(const lower_state *s, spot *p) {
    int n = 0;
    switch (s->place) {
    case L_HOME:
        for (int i = 0; i < s->items && i < HEARTS[hearts(s)].items; i++) p[n++] = (spot){ HOME + i, i % 2 ? 164 : 6, 32 + i / 2 * 46, 150, 44 };
        if (s->page == 200) p[n++] = (spot){ LANGUAGE, 222, 0, 98, 28 };
        else p[n++] = (spot){ BACK, 218, 176, 92, 36 };
        break;
    case L_LIST:
        p[n++] = (spot){ PREVIOUS, 272, 34, 42, 48 };
        p[n++] = (spot){ NEXT, 272, 86, 42, 48 };
        for (int i = 0; i < 4; i++) p[n++] = (spot){ LEVELS + i, 6 + i * 78, 140, 74, 42 };
        p[n++] = (spot){ BACK, 6, 194, 92, 38 };
        p[n++] = (spot){ PLAY, 204, 186, 112, 52 };
        break;
    case L_READY:
        p[n++] = (spot){ BACK, 6, 194, 92, 38 };
        p[n++] = (spot){ CHANGE, 104, 194, 92, 38 };
        p[n++] = (spot){ PLAY, 204, 186, 112, 52 };
        break;
    case L_RESULT:
        p[n++] = (spot){ PLAY, 104, 184, 112, 52 };
        break;
    case L_PLAYING:
        p[n++] = (spot){ LEFT_PADS, 0, PAD_Y, 160, PAD_H };
        p[n++] = (spot){ RIGHT_PADS, 160, PAD_Y, 160, PAD_H };
        p[n++] = (spot){ PAUSE, 252, 0, 68, 22 };
        break;
    case L_PAGE:
        if (s->page == 400) {                           /* the room: what it asks for by its signs, in place of the last two */
            p[n++] = (spot){ BACK, 62, 211, 92, 28 };
            p[n++] = (spot){ MENU, 166, 211, 92, 28 };
        }
        for (int i = 0; i < KEY_COUNT - (s->page == 400 ? 2 : 0); i++) p[n++] = (spot){ KEYS + i, KEY[i].x, KEY[i].y, KEY[i].w, KEY[i].h };
        break;
    case L_IDLE:
        p[n++] = (spot){ PLAY, 0, 0, LOWER_W, LOWER_H };
        p[n++] = (spot){ LANGUAGE, 222, 0, 98, 28 };
        break;
    default: break;
    }
    return n;
}
static spot spot_of(const lower_state *s, int id) {
    spot p[24];
    const int n = spots(s, p);
    for (int i = 0; i < n; i++) if (p[i].id == id) return p[i];
    return (spot){ NOTHING, 0, 0, 0, 0 };
}

/* ---- the buttons of a song: arrows on the left and signs on the right, as the player's own thumbs have them. A half is
 * split among those that the level uses, and a touch counts for the nearest. */
static const struct { uint32_t button; int sign; float x, y; uint32_t colour; } PAD[2][4] = {
    { { B_RIGHT, S_RIGHT, 1, 0, 0xF08A1Cu }, { B_UP, S_UP, 0, -1, 0xF4B41Cu }, { B_LEFT, S_LEFT, -1, 0, 0x8CC63Eu }, { B_DOWN, S_DOWN, 0, 1, 0x35B0A0u } },
    { { B_CIRCLE, S_CIRCLE, 1, 0, 0xE8413Cu }, { B_TRIANGLE, S_TRIANGLE, 0, -1, 0x32A852u }, { B_SQUARE, S_SQUARE, -1, 0, 0xE05C9Cu }, { B_CROSS, S_CROSS, 0, 1, 0x4C78DCu } } };

static void pad_middle(int half, int i, int level, float *x, float *y) {
    static const float FAR_X = 50, FAR_Y = 52;
    *x = PAD_W / 2.0f;
    *y = PAD_H / 2.0f;
    if (!level) return;                                 /* one button has it all */
    if (level == 1) { *y += i ? -41 : 41; return; }     /* two: one above the other */
    if (level == 2 && i != 1) { *x += PAD[half][i].x * 40; *y += 36; return; }
    if (level == 2) { *y -= 40; return; }
    *x += PAD[half][i].x * FAR_X;
    *y += PAD[half][i].y * FAR_Y;
}
static int pad_at(int half, int level, float x, float y, float *second) {
    float best = 1e9f, next = 1e9f;
    int at = 0;
    for (int i = 0; i <= level; i++) {
        float mx, my;
        pad_middle(half, i, level, &mx, &my);
        const float d = (x - mx) * (x - mx) + (y - my) * (y - my);
        if (d < best) { next = best; best = d; at = i; } else if (d < next) next = d;
    }
    if (second) *second = sqrtf(next) - sqrtf(best);
    return at;
}

/* ---- touches ------------------------------------------------------------------- */

/* A wish that takes several presses, such as another song: each waits until the game has followed the last. */
enum { NO_WISH, WISH_ITEM, WISH_ROW, WISH_LEVEL };
static struct { int kind, to, then; int seen, timer, waited, steps; uint32_t press; } g_wish;
enum { PRESS = 4, REST = 3, GIVE_UP = 45, STEPS = 40 };     /* frames; and more presses than anything is away */

static void wish(int kind, int to, uint32_t then) { g_wish.kind = kind; g_wish.to = to; g_wish.then = (int)then; g_wish.seen = -1; g_wish.timer = g_wish.waited = g_wish.steps = 0; g_wish.press = 0; }

static uint32_t grant(const lower_state *s) {
    if (g_wish.press == B_LANGUAGE) { g_wish.press = 0; g_wish.timer = 0; return B_LANGUAGE; }     /* once */
    if (g_wish.timer > 0) { g_wish.timer--; return g_wish.timer >= REST ? g_wish.press : 0; }
    if (!g_wish.kind) return 0;
    if ((g_wish.kind == WISH_ITEM) != (s->place == L_HOME) || (g_wish.kind != WISH_ITEM && s->place != L_LIST)) { g_wish.kind = NO_WISH; return 0; }
    const int now = g_wish.kind == WISH_ITEM ? s->item : g_wish.kind == WISH_ROW ? s->row : s->level;
    if (now == g_wish.to) {
        g_wish.kind = NO_WISH;
        if (!g_wish.then) return 0;
        g_wish.press = (uint32_t)g_wish.then;
        g_wish.timer = PRESS + REST;
        return 0;
    }
    if (now == g_wish.seen && ++g_wish.waited < GIVE_UP) return 0;      /* it has not followed yet */
    if (now == g_wish.seen || ++g_wish.steps > (g_wish.kind == WISH_LEVEL ? 3 : STEPS)) { g_wish.kind = NO_WISH; return 0; }
    int way = g_wish.to - now;
    const int round = g_wish.kind == WISH_ROW ? s->songs : g_wish.kind == WISH_ITEM && HEARTS[hearts(s)].round ? s->items : 0;
    if (round) { way = (way + round) % round; if (way > round / 2) way -= round; }
    g_wish.seen = now;
    g_wish.waited = 0;
    g_wish.press = g_wish.kind == WISH_LEVEL ? way > 0 ? B_RIGHT : B_LEFT : way > 0 ? B_DOWN : B_UP;
    g_wish.timer = PRESS + REST;
    return 0;
}

static int next_song(const lower_state *s, int way) {
    for (int i = 1; i < s->songs; i++) { const int r = (s->row + i * way + s->songs) % s->songs; if (s->mine >> r & 1) return r; }
    return s->row;
}
static int playable(const lower_state *s) { return s->song > 0 && s->open[s->level]; }

static void press(uint32_t button) { g_wish.kind = NO_WISH; g_wish.press = button; g_wish.timer = PRESS + REST; }
static void chosen(const lower_state *s, int id) {
    if (id == LANGUAGE) { press(B_LANGUAGE); return; }
    if (s->place == L_HOME && id != BACK) { wish(WISH_ITEM, id - HOME, B_CIRCLE); return; }
    if (id >= LEVELS && id < LEVELS + 4) { if (s->open[id - LEVELS]) wish(WISH_LEVEL, id - LEVELS, 0); return; }
    switch (id) {
    case PREVIOUS: case NEXT: { const int r = next_song(s, id == NEXT ? 1 : -1); if (r != s->row) wish(WISH_ROW, r, 0); break; }
    case PLAY: if (s->place != L_LIST || playable(s)) press(s->place == L_IDLE ? B_START : B_CIRCLE); break;
    case BACK: press(B_CROSS); break;
    case CHANGE: case MENU: press(B_TRIANGLE); break;
    case PAUSE: press(B_START); break;
    default: break;
    }
}

uint32_t lower_touch(const lower_state *s, int touched, int x, int y, uint32_t held, lower_view *v) {
    static int down = NOTHING, was_touched;
    static lower_place began;
    uint32_t add = 0;
    v->s = *s;
    if (touched && !was_touched) {
        spot p[24];
        const int n = spots(s, p);
        down = NOTHING;
        began = s->place;
        for (int i = 0; i < n; i++) if (x >= p[i].x && x < p[i].x + p[i].w && y >= p[i].y && y < p[i].y + p[i].h) down = p[i].id;
    }
    if (began != s->place) down = NOTHING;              /* a finger that stayed there means nothing on the next page */
    if (touched && s->place == L_PLAYING && was_touched && began == L_PLAYING && down != PAUSE && y >= PAD_Y && y < PAD_Y + PAD_H)
        down = x < 160 ? LEFT_PADS : RIGHT_PADS;        /* it may slide from one to another */
    int here = down;
    if (down != NOTHING && touched && s->place != L_PLAYING) {
        const spot p = spot_of(s, down);
        if (x < p.x - 8 || x >= p.x + p.w + 8 || y < p.y - 8 || y >= p.y + p.h + 8) here = NOTHING;
    }
    if (touched) {
        if (here >= KEYS && here < KEYS + KEY_COUNT) add = KEY[here - KEYS].button;
        if (here == LEFT_PADS || here == RIGHT_PADS) {
            const int half = here == RIGHT_PADS;
            add = PAD[half][pad_at(half, s->level, (float)(x - (half ? PAD_RIGHT : 0)), (float)(y - PAD_Y), NULL)].button;
        }
        v->down = here;
    } else {
        if (was_touched && down != NOTHING && down < KEYS && down != LEFT_PADS && down != RIGHT_PADS) chosen(s, down);
        down = v->down = NOTHING;
    }
    was_touched = touched;
    if (held) g_wish.kind = NO_WISH;                    /* the player's own buttons come first */
    add |= grant(s);
    v->held = s->place == L_PLAYING || s->place == L_PAGE ? held | add : 0;
    return add;
}

/* ---- the picture ---------------------------------------------------------------- */

static int g_english;
static const char *say(both b) { return g_english ? b.en : b.ja; }

/* Parts of the screen: each is drawn again when what it is made of has changed. */
enum { PARTS = 48 };
static uint32_t g_key[PARTS];
static int g_all;                   /* the whole page is new */
static area g_dirty;
static uint32_t hash(uint32_t h, const void *p, size_t n) { const uint8_t *b = p; while (n--) h = (h ^ *b++) * 16777619u; return h; }
static int part(int id, uint32_t key, int x, int y, int w, int h) {
    if (!g_all && g_key[id] == key) return 0;
    g_key[id] = key;
    draw_clip = (area){ x, y, w, h };
    if (!g_dirty.w) g_dirty = draw_clip;
    else {
        const int x1 = g_dirty.x + g_dirty.w > x + w ? g_dirty.x + g_dirty.w : x + w, y1 = g_dirty.y + g_dirty.h > y + h ? g_dirty.y + g_dirty.h : y + h;
        if (x < g_dirty.x) g_dirty.x = x;
        if (y < g_dirty.y) g_dirty.y = y;
        g_dirty.w = x1 - g_dirty.x;
        g_dirty.h = y1 - g_dirty.y;
    }
    return 1;
}
#define KEY_OF(...) hash(2166136261u, (const int[]){ __VA_ARGS__ }, sizeof((const int[]){ __VA_ARGS__ }))

/* The wall of lamps behind the song list and the save page; behind the menu, the orange one with its green field. */
static void lamps(uint32_t lit) {
    const area k = draw_clip;
    draw_box(k.x, k.y, k.w, k.h, DARK, 256);
    for (int x = k.x / 8 * 8; x < k.x + k.w; x += 8) for (int y = k.y / 8 * 8; y < k.y + k.h; y += 8) {
        const int column = x / 8, row = y / 8;
        draw_dot(x + 1, y + 1, 6, column % 8 == 4 ? lit : (row / 4) % 3 == 1 && row % 4 == 2 ? draw_mix(LAMP, DARK, 170) : LAMP, column % 8 == 4 ? 225 : 200);
    }
}
static void tiles(void) {
    const area k = draw_clip;
    for (int y = k.y; y < k.y + k.h; y++) draw_box(k.x, y, k.w, 1, draw_mix(0xFFC21Cu, 0xF48A00u, y * 256 / LOWER_H), 256);
    for (int x = k.x / 20 * 20; x < k.x + k.w; x += 20) for (int y = k.y / 20 * 20; y < k.y + k.h; y += 20) {
        const int r = (x / 20 * 7 + y / 20 * 13 + x * y / 400 * 5) % 9;
        draw_round(x + 1, y + 1, 18, 18, 3, WHITE, WHITE, r < 2 ? 70 : r < 5 ? 34 : 14);
    }
    draw_dot(168, 96, 330, 0x7CBE28u, 256);
    draw_dot(176, 104, 314, 0x5DB02Cu, 256);
    draw_dot(208, 136, 250, 0x46A42Eu, 256);
    draw_dot(236, 164, 194, 0x2E9C2Eu, 256);
}

static void header(const char *title, const char *right, uint32_t key) {
    if (!part(0, hash(key, title, strlen(title)), 0, 0, LOWER_W, 28)) return;
    draw_round(0, 0, LOWER_W, 26, 0, 0xFFB428u, 0xF08A00u, 256);
    draw_box(0, 26, LOWER_W, 2, RUST, 256);
    draw_slant(200, 0, 120, 26, 14, DEEP, 256);
    draw_shape(SHAPE_NOTE, 7, 1, RUST, 200);
    draw_shape(SHAPE_NOTE, 6, 0, WHITE, 256);
    draw_rimmed(MIDDLE, title, 36, 4, 160, AT_LEFT, WHITE, RUST);
    draw_text(SMALL, right, 312, 6, 92, AT_RIGHT, WHITE);
}

static void language_button(int down) {
    draw_round(224, 3, 92, 20, 10, down ? ROSE : WHITE, down ? ROSE : CREAM, 256);
    draw_text(SMALL, say(T_LANGUAGE), 270, 6, 88, AT_MIDDLE, down ? WHITE : RUST);
}

/* The heart button, as the game has it: pink, pale and cream, with red letters where the cursor is. */
static void heart_button(int big, int x, int y, const char *s, int here, int down, int off) {
    const int shape = big ? SHAPE_BIG : SHAPE_WIDE, w = ART_SHAPE[shape].w, h = ART_SHAPE[shape].h;
    if (down) y += 1;
    else draw_shape(shape, x + 2, y + 3, DARK, 90);
    draw_shape(shape, x, y, off ? GREY : here ? ROSE : PINK, 256);
    draw_shape(shape + 1, x, y, off ? 0xD8D4D0u : PALE, 256);
    draw_shape(shape + 2, x, y, off ? 0xC4BFBAu : down ? 0xFFC9DCu : here ? 0xFFF3B8u : CREAM, 256);
    const int most = w - h - 2 + (big ? 6 : 14), font = text_width(MIDDLE, s) > most ? SMALL : MIDDLE;
    draw_text(font, s, x + (w - h / 2) / 2 + (big ? 3 : 0), y + h / 2 - (font == SMALL ? 5 : 7), most, AT_MIDDLE, off ? 0x7A736Eu : here || down ? RED : ROSE);
    if (here && !off) { draw_shape(SHAPE_SPARKLE, x + w - 16, y + 3, WHITE, 256); draw_shape(SHAPE_SPARKLE, x + 2, y + h - 17, WHITE, 230); }
}
/* A plain one, as in the game's questions: a dark or an orange plate with a corner cut off. */
static void plate(int x, int y, int w, int h, const char *s, int sign, int down) {
    draw_box(x + 3, y + 3, w - 3, h - 3, down ? DARK : DEEP, 256);
    draw_box(x, y + 6, w - 3, h - 9, down ? DEEP : DARK, 256);
    for (int i = 0; i < 6; i++) draw_box(x + 6 - i, y + i, w - 9 + i, 1, down ? DEEP : DARK, 256);
    const uint32_t c = down ? WHITE : ORANGE;
    draw_shape_middle(SHAPE_14 + sign, x + 14, y + h / 2 - 1, c, 256);
    draw_text(MIDDLE, s, x + 24 + (w - 28) / 2, y + h / 2 - 9, w - 30, AT_MIDDLE, c);
}

/* A name in the largest letters that it fits in. */
static void draw_name(const char *s, int x, int y, int most, int side, uint32_t rim) {
    int font = LARGE;
    while (font > SMALL && text_width(font, s) > most) font--;
    draw_rimmed(font, s, x, y + (font == LARGE ? 0 : font == MIDDLE ? 3 : 6), most, side, WHITE, rim);
}

static void number(int v, char *to) {
    char s[16];
    const int n = snprintf(s, sizeof s, "%d", v < 0 ? 0 : v);
    int k = 0;
    for (int i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) to[k++] = ','; to[k++] = s[i]; }
    to[k] = 0;
}

static const char *title_of(const lower_state *s) { return g_english && s->song > 0 && s->song <= 30 ? SONG_EN[s->song].title : s->title; }
static const char *artist_of(const lower_state *s) { return g_english && s->song > 0 && s->song <= 30 ? SONG_EN[s->song].artist : s->artist; }
static const uint32_t LEVEL_COLOUR[4] = { 0x3FA7B4u, 0x4DA83Cu, 0xE8871Cu, 0xC8327Cu };

static void draw_home(const lower_view *v) {
    const lower_state *s = &v->s;
    char right[48];
    const int menu = hearts(s);
    header(say(HEARTS[menu].name), s->page == 200 ? "" : say(T_TOUCH), 1);
    if (s->page == 200 && part(14, KEY_OF(v->down == LANGUAGE), 222, 0, 98, 26)) { draw_box(222, 0, 98, 26, DEEP, 256); language_button(v->down == LANGUAGE); }
    spot p[24];
    const int n = spots(s, p);
    if (g_all && part(1, 1, 0, 28, LOWER_W, 212)) {
        tiles();
        draw_shape(SHAPE_NOTE_BIG, 242, 158, WHITE, 90);
    }
    for (int i = 0; i < n; i++) {
        const int here = i == s->item, down = v->down == p[i].id;
        if (p[i].id == LANGUAGE) continue;
        if (p[i].id == BACK) {
            if (part(11, KEY_OF(down), p[i].x, p[i].y, p[i].w, p[i].h)) { tiles(); plate(p[i].x, p[i].y, p[i].w, p[i].h, say(T_BACK), S_CROSS, down); }
            continue;
        }
        if (!part(2 + i, KEY_OF(here, down), p[i].x, p[i].y, p[i].w + 2, p[i].h + 2)) continue;
        tiles();
        heart_button(0, p[i].x, p[i].y, say(HEARTS[menu].item[i]), here, down, 0);
    }
    if (s->page == 200 && part(12, KEY_OF(s->done, s->owned, s->songs), 0, 218, LOWER_W, 22)) {
        tiles();
        draw_box(0, 218, LOWER_W, 22, DEEP, 235);
        draw_box(0, 218, LOWER_W, 1, YELLOW, 200);
        snprintf(right, sizeof right, "%s  %d / %d", say(T_CLEARED), s->done, s->songs);
        draw_text(SMALL, right, 10, 222, 150, AT_LEFT, WHITE);
        snprintf(right, sizeof right, "%s  %d / %d", say(T_OWNED), s->owned, s->songs);
        draw_text(SMALL, right, 310, 222, 150, AT_RIGHT, WHITE);
    }
}

static void stars(int x, int y, int n, uint32_t c) {
    char s[8];
    draw_shape(SHAPE_STAR, x, y, c, 256);
    snprintf(s, sizeof s, "%d", n);
    draw_text(SMALL, s, x + 14, y, 30, AT_LEFT, c);
}

static void card(const lower_state *s, int w) {
    char line[64], n[24];
    lamps(LIME);
    draw_round(8, 35, w, 100, 10, DARK, DARK, 120);
    draw_round(6, 32, w, 100, 10, PINK, PINK, 256);
    draw_round(8, 34, w - 4, 96, 8, PALE, PALE, 256);
    draw_round(10, 36, w - 8, 92, 7, 0xF08C14u, 0xD86404u, 256);
    if (s->song <= 0) {
        draw_shape(SHAPE_LOCK_BIG, 6 + w / 2 - 24, 40, WHITE, 150);
        draw_text(MIDDLE, say(T_LOCKED), 6 + w / 2, 90, w - 20, AT_MIDDLE, WHITE);
        draw_text(SMALL, say(T_SHOP), 6 + w / 2, 109, w - 20, AT_MIDDLE, 0xFFE9B0u);
        return;
    }
    draw_name(title_of(s), 18, 38, w - 24, AT_LEFT, RUST);
    draw_text(SMALL, artist_of(s), 18, 61, w - 100, AT_LEFT, 0xFFF0D6u);
    snprintf(line, sizeof line, "%s %s", say(T_BPM), s->tempo);
    draw_text(SMALL, line, w - 6, 61, 90, AT_RIGHT, 0xFFF0D6u);
    draw_box(18, 77, w - 24, 1, YELLOW, 256);
    if (!s->best && !s->cleared) {
        draw_text(MIDDLE, say(s->plays ? T_UNCLEARED : T_UNPLAYED), 6 + w / 2, 92, w - 24, AT_MIDDLE, WHITE);
        return;
    }
    draw_text(SMALL, say(T_BEST), 18, 83, 90, AT_LEFT, 0xFFE9B0u);
    number(s->best, n);
    draw_rimmed(LARGE, n, 112, 78, 130, AT_LEFT, WHITE, RUST);
    draw_text(SMALL, say(T_BEST_COMBO), 18, 106, 90, AT_LEFT, 0xFFE9B0u);
    number(s->best_combo, n);
    draw_rimmed(LARGE, n, 112, 101, 80, AT_LEFT, WHITE, RUST);
    if (s->cleared) {
        draw_round(w - 72, 104, 68, 18, 9, LIME, 0x7DB414u, 256);
        draw_text(SMALL, say(T_CLEAR), w - 38, 106, 64, AT_MIDDLE, WHITE);
    }
}

static void draw_list(const lower_view *v) {
    const lower_state *s = &v->s;
    char right[24];
    snprintf(right, sizeof right, "%d / %d", s->row + 1, s->songs);
    header(say(T_SONGS), right, KEY_OF(s->row, s->songs));
    if (g_all && part(1, 1, 0, 28, LOWER_W, 212)) lamps(LIME);
    if (part(2, KEY_OF(s->song, s->level, s->best, s->plays), 4, 30, 266, 108)) card(s, 260);
    for (int i = 0; i < 2; i++) {
        const spot p = spot_of(s, PREVIOUS + i);
        const int down = v->down == PREVIOUS + i;
        if (!part(3 + i, KEY_OF(down), p.x, p.y, p.w + 2, p.h + 2)) continue;
        lamps(LIME);
        draw_round(p.x, p.y, p.w, p.h, 9, PINK, PINK, 256);
        draw_round(p.x + 2, p.y + 2, p.w - 4, p.h - 4, 7, down ? 0xFFC9DCu : WHITE, down ? 0xFFC9DCu : CREAM, 256);
        draw_shape_middle(SHAPE_POINT + (i ? 1 : 3), p.x + p.w / 2, p.y + p.h / 2, ROSE, 256);
    }
    for (int i = 0; i < 4; i++) {
        const spot p = spot_of(s, LEVELS + i);
        const int here = i == s->level && s->song > 0, open = s->song > 0 && s->open[i], down = v->down == p.id;
        if (!part(6 + i, KEY_OF(here, open, down, s->stars[i]), p.x - 2, p.y - 2, p.w + 4, p.h + 4)) continue;
        lamps(LIME);
        const uint32_t c = open ? LEVEL_COLOUR[i] : 0x6A615Cu;
        if (here) draw_round(p.x - 2, p.y - 2, p.w + 4, p.h + 4, 11, YELLOW, YELLOW, 256);
        draw_round(p.x, p.y, p.w, p.h, 9, here ? WHITE : 0xD9D2CCu, here ? WHITE : 0xD9D2CCu, 256);
        draw_round(p.x + 2, p.y + 2, p.w - 4, p.h - 4, 7, draw_mix(c, WHITE, down ? 120 : 50), c, here || !open ? 256 : 210);
        draw_text(SMALL, say(LEVEL_NAME[i]), p.x + p.w / 2, p.y + 5, p.w - 4, AT_MIDDLE, open ? WHITE : 0xB9B1ABu);
        if (open) stars(p.x + p.w / 2 - 12, p.y + 22, s->stars[i], here ? YELLOW : WHITE);
        else draw_shape_middle(SHAPE_LOCK, p.x + p.w / 2, p.y + 28, 0xB9B1ABu, 256);
    }
    spot p = spot_of(s, BACK);
    if (part(11, KEY_OF(v->down == BACK), p.x, p.y, p.w, p.h)) { lamps(LIME); plate(p.x, p.y, p.w, p.h, say(T_BACK), S_CROSS, v->down == BACK); }
    if (part(12, KEY_OF(s->plays, s->song, s->level), 100, 194, 100, 38)) {
        lamps(LIME);
        if (s->song > 0) {
            snprintf(right, sizeof right, "%s %d", say(T_PLAYS), s->plays);
            draw_round(104, 202, 94, 20, 10, DARK, DARK, 225);
            draw_text(SMALL, right, 151, 204, 88, AT_MIDDLE, LIME);
        }
    }
    p = spot_of(s, PLAY);
    const int can = playable(s);
    if (part(13, KEY_OF(v->down == PLAY, can), p.x, p.y, p.w + 2, p.h + 2)) { lamps(LIME); heart_button(1, p.x, p.y, say(T_PLAY), can, v->down == PLAY && can, !can); }
}

static void level_badge(const lower_state *s, int x, int y) {
    x -= 12;
    draw_round(x, y, 144, 26, 12, WHITE, WHITE, 256);
    draw_round(x + 2, y + 2, 140, 22, 10, draw_mix(LEVEL_COLOUR[s->level], WHITE, 50), LEVEL_COLOUR[s->level], 256);
    draw_text(MIDDLE, say(LEVEL_NAME[s->level]), x + 56, y + 4, 100, AT_MIDDLE, WHITE);
    stars(x + 112, y + 7, s->stars[s->level], YELLOW);
}

static void draw_ready(const lower_view *v) {
    const lower_state *s = &v->s;
    header(say(T_READY), "", 1);
    if (g_all && part(1, 1, 0, 28, LOWER_W, 212)) lamps(LIME);
    if (part(2, KEY_OF(s->song, s->level, s->best, s->plays), 4, 30, 314, 154)) { card(s, 308); level_badge(s, 100, 146); }
    static const struct { int id, sign; const both *name; } B[2] = { { BACK, S_CROSS, &T_BACK }, { CHANGE, S_TRIANGLE, &T_CHANGE } };
    for (int i = 0; i < 2; i++) {
        const spot p = spot_of(s, B[i].id);
        if (part(3 + i, KEY_OF(v->down == p.id), p.x, p.y, p.w, p.h)) { lamps(LIME); plate(p.x, p.y, p.w, p.h, say(*B[i].name), B[i].sign, v->down == p.id); }
    }
    const spot p = spot_of(s, PLAY);
    if (part(6, KEY_OF(v->down == PLAY), p.x, p.y, p.w + 2, p.h + 2)) { lamps(LIME); heart_button(1, p.x, p.y, say(T_START), 1, v->down == PLAY, 0); }
}

static void draw_loading(const lower_view *v) {
    const lower_state *s = &v->s;
    static unsigned tip;
    if (g_all) tip++;
    if (!part(0, KEY_OF(s->song, s->level), 0, 0, LOWER_W, LOWER_H)) return;
    tiles();
    draw_shape(SHAPE_HEART_BIG, 118, 13, RUST, 90);
    draw_shape(SHAPE_HEART_BIG, 115, 9, PINK, 256);
    draw_shape_middle(SHAPE_NOTE_BIG, 160, 47, WHITE, 256);
    draw_rimmed(LARGE, say(T_READY), 160, 96, 300, AT_MIDDLE, WHITE, ROSE);
    if (s->song > 0) {
        draw_slant(0, 124, LOWER_W, 46, 0, DEEP, 225);
        draw_box(0, 124, LOWER_W, 1, YELLOW, 256);
        draw_box(0, 169, LOWER_W, 1, YELLOW, 256);
        draw_name(title_of(s), 160, 126, 300, AT_MIDDLE, RUST);
        draw_text(SMALL, artist_of(s), 160, 151, 300, AT_MIDDLE, 0xFFF0D6u);
        level_badge(s, 100, 176);
    }
    draw_box(0, 210, LOWER_W, 30, DARK, 215);
    draw_text(SMALL, say(TIP[tip % (sizeof TIP / sizeof *TIP)]), 160, 217, 310, AT_MIDDLE, WHITE);
}

/* Which button each point of a half belongs to, and how bright it is there: made once for a level. */
static uint8_t g_pad[2][PAD_W * PAD_H];
static void make_pads(int level) {
    static int made = -1;
    if (made == level) return;
    made = level;
    for (int half = 0; half < 2; half++) for (int x = 0; x < PAD_W; x++) for (int y = 0; y < PAD_H; y++) {
        float apart = 99, mx, my;
        const int i = pad_at(half, level, (float)x + .5f, (float)y + .5f, level ? &apart : NULL);
        pad_middle(half, i, level, &mx, &my);
        const float dx = (float)x - mx, dy = (float)y - my, d = sqrtf(dx * dx + dy * dy);
        const int edge = apart < 4 || x < 2 || y < 2 || x >= PAD_W - 2 || y >= PAD_H - 2;
        int light = edge ? 63 : (int)(40 - d * .36f);
        if (!edge && d > 29 && d < 33) light += 12;     /* a ring around the sign */
        g_pad[half][x * PAD_H + PAD_H - 1 - y] = (uint8_t)(i << 6 | (light < 4 ? 4 : light));
    }
}
static void draw_pad(int half, int level, uint32_t held) {
    uint32_t c[256];
    for (int i = 0; i <= level; i++) {
        const int on = (held & PAD[half][i].button) != 0;
        const uint32_t base = PAD[half][i].colour;
        for (int k = 0; k < 64; k++) c[i << 6 | k] = k == 63 ? on ? WHITE : base : on ? draw_mix(base, WHITE, k * 5 > 200 ? 200 : k * 5) : draw_mix(DARK, base, k * 4);
    }
    const uint8_t *p = g_pad[half];
    for (int x = half ? PAD_RIGHT : 0, end = x + PAD_W; x < end; x++) {
        uint8_t *to = draw_canvas + (x * LOWER_H + LOWER_H - PAD_Y - PAD_H) * 3;
        for (int y = 0; y < PAD_H; y++, to += 3) { const uint32_t k = c[*p++]; to[0] = (uint8_t)k; to[1] = (uint8_t)(k >> 8); to[2] = (uint8_t)(k >> 16); }
    }
    for (int i = 0; i <= level; i++) {
        float x, y;
        pad_middle(half, i, level, &x, &y);
        const int on = (held & PAD[half][i].button) != 0, mx = (half ? PAD_RIGHT : 0) + (int)x, my = PAD_Y + (int)y;
        draw_shape_middle(SHAPE_52 + PAD[half][i].sign, mx + 1, my + 2, DARK, on ? 60 : 160);
        draw_shape_middle(SHAPE_52 + PAD[half][i].sign, mx, my, on ? draw_mix(PAD[half][i].colour, DARK, 40) : WHITE, 256);
    }
}

static void draw_playing(const lower_view *v) {
    const lower_state *s = &v->s;
    char n[24];
    make_pads(s->level);
    if (part(0, KEY_OF(s->song, s->level, v->down == PAUSE), 0, 0, LOWER_W, PAD_Y)) {
        draw_round(0, 0, LOWER_W, PAD_Y, 0, PINK, 0xDC5C92u, 256);
        draw_shape(SHAPE_NOTE, 4, 0, WHITE, 256);
        draw_text(MIDDLE, title_of(s), 32, 3, 210, AT_LEFT, WHITE);
        draw_round(254, 2, 62, 19, 9, v->down == PAUSE ? ROSE : WHITE, v->down == PAUSE ? ROSE : CREAM, 256);
        draw_text(SMALL, say(T_PAUSE), 285, 4, 58, AT_MIDDLE, v->down == PAUSE ? WHITE : ROSE);
    }
    if (g_all && part(1, 1, 0, PAD_Y, LOWER_W, PAD_H)) draw_box(0, PAD_Y, LOWER_W, PAD_H, DARK, 256);
    for (int half = 0; half < 2; half++) {
        uint32_t of = 0;
        for (int i = 0; i <= s->level; i++) of |= PAD[half][i].button;
        if (part(2 + half, KEY_OF((int)(v->held & of), s->level), half ? PAD_RIGHT : 0, PAD_Y, PAD_W, PAD_H)) draw_pad(half, s->level, v->held);
    }
    const int foot = PAD_Y + PAD_H;
    if (g_all && part(4, 1, 0, foot, LOWER_W, LOWER_H - foot)) {
        draw_round(0, foot, LOWER_W, LOWER_H - foot, 0, 0x3A2A24u, DARK, 256);
        draw_text(SMALL, say(T_SCORE), 8, foot + 11, 60, AT_LEFT, ORANGE);
        draw_text(SMALL, say(T_COMBO), 204, foot + 11, 60, AT_LEFT, ORANGE);
        draw_text(SMALL, say(T_LIFE), 8, foot + 31, 60, AT_LEFT, PINK);
    }
    if (part(5, KEY_OF(s->score), 60, foot + 4, 140, 24)) {
        draw_box(60, foot + 4, 140, 24, 0x34261Fu, 256);
        number(s->score, n);
        draw_text(LARGE, n, 196, foot + 5, 136, AT_RIGHT, WHITE);
    }
    if (part(6, KEY_OF(s->combo), 256, foot + 4, 64, 24)) {
        draw_box(256, foot + 4, 64, 24, 0x34261Fu, 256);
        number(s->combo, n);
        draw_text(LARGE, n, 312, foot + 5, 60, AT_RIGHT, s->combo >= 10 ? YELLOW : WHITE);
    }
    if (part(7, KEY_OF(s->life), 60, foot + 30, 256, 14)) {
        draw_box(60, foot + 30, 256, 14, 0x2A1D19u, 256);
        draw_round(62, foot + 31, 250, 12, 6, 0x5E4C46u, 0x463630u, 256);
        const int w = s->life * 246 / 100;
        const uint32_t c = s->life <= 25 ? RED : s->life >= 70 ? LIME : ORANGE;
        if (w > 3) draw_round(64, foot + 33, w, 8, 4, draw_mix(c, WHITE, 110), c, 256);
    }
    /* How much of the song is over. */
    if (part(8, KEY_OF(s->part), 0, foot, LOWER_W, 3)) {
        draw_box(0, foot, LOWER_W, 3, 0x5E4C46u, 256);
        draw_box(0, foot, s->part * LOWER_W / 256, 3, LIME, 256);
    }
}

static void draw_result(const lower_view *v) {
    const lower_state *s = &v->s;
    char n[24];
    header(say(T_RESULT), "", 1);
    if (g_all && part(1, 1, 0, 28, LOWER_W, 212)) lamps(LIME);
    if (part(2, KEY_OF(s->score, s->combo, s->failed, s->fresh, s->count[0], s->count[1], s->count[2], s->count[3], s->count[4]), 4, 30, 314, 150)) {
        lamps(LIME);
        draw_round(6, 32, 308, 144, 10, PINK, PINK, 256);
        draw_round(8, 34, 304, 140, 8, PALE, PALE, 256);
        draw_round(10, 36, 300, 136, 7, 0xF08C14u, 0xD86404u, 256);
        draw_name(title_of(s), 160, 38, 288, AT_MIDDLE, RUST);
        level_badge(s, 100, 63);
        draw_box(18, 93, 284, 1, YELLOW, 256);
        draw_text(SMALL, say(T_SCORE), 20, 106, 80, AT_LEFT, 0xFFE9B0u);
        number(s->score, n);
        draw_rimmed(DIGITS, n, 300, 92, 220, AT_RIGHT, WHITE, RUST);
        draw_text(SMALL, say(T_COMBO), 20, 128, 80, AT_LEFT, 0xFFE9B0u);
        number(s->combo, n);
        draw_rimmed(LARGE, n, 300, 122, 100, AT_RIGHT, WHITE, RUST);
        if (s->failed || s->fresh) {
            draw_round(90, 125, 120, 19, 10, s->failed ? GREY : LIME, s->failed ? 0x6A615Cu : 0x7DB414u, 256);
            draw_text(SMALL, say(s->failed ? T_FAILED : T_NEW_BEST), 150, 127, 114, AT_MIDDLE, WHITE);
        }
        static const char *const JUDGED[5] = { "BRILLIANT", "GREAT", "GOOD", "FINE", "MISS" };
        static const uint32_t COLOUR[5] = { YELLOW, 0xFFB0D0u, LIME, 0x8CD8F0u, 0xE0D8D2u };
        draw_round(14, 146, 292, 25, 6, DARK, DARK, 150);
        for (int i = 0; i < 5; i++) {
            draw_text(SMALL, JUDGED[i], 45 + i * 58, 144, 58, AT_MIDDLE, COLOUR[i]);
            number(s->count[i], n);
            draw_text(SMALL, n, 45 + i * 58, 156, 58, AT_MIDDLE, WHITE);
        }
    }
    const spot p = spot_of(s, PLAY);
    if (part(3, KEY_OF(v->down == PLAY), p.x, p.y, p.w + 2, p.h + 2)) { lamps(LIME); heart_button(1, p.x, p.y, say(T_NEXT), 1, v->down == PLAY, 0); }
}

/* Any other page: its name, and all the buttons. */
static void draw_page(const lower_view *v) {
    const lower_state *s = &v->s;
    const char *name = s->page ? "Megpoid the Music♯" : say(T_PAUSE);
    for (size_t i = 0; i < sizeof PAGE_NAME / sizeof *PAGE_NAME; i++) if (s->page >= PAGE_NAME[i].from && s->page <= PAGE_NAME[i].to) { name = say(PAGE_NAME[i].name); break; }
    const uint32_t lit = s->page >= 800 && s->page < 900 ? 0xC81E96u : LIME;
    header(name, "", 1);
    if (g_all && part(1, 1, 0, 28, LOWER_W, 212)) {
        lamps(lit);
        draw_dot(8, 64, 152, DEEP, 215);
        draw_dot(160, 64, 152, DEEP, 215);
        draw_dot(62, 118, 44, RUST, 120);
        draw_dot(214, 118, 44, RUST, 120);
    }
    for (int i = 0; i < 2 && s->page == 400; i++) {
        const spot p = spot_of(s, i ? MENU : BACK);
        if (part(20 + i, KEY_OF(v->down == p.id), p.x, p.y, p.w, p.h)) { lamps(lit); plate(p.x, p.y, p.w, p.h, say(i ? T_MENU : T_BACK), i ? S_TRIANGLE : S_CROSS, v->down == p.id); }
    }
    for (int i = 0; i < KEY_COUNT - (s->page == 400 ? 2 : 0); i++) {
        const uint32_t b = KEY[i].button;
        const int x = KEY[i].x, y = KEY[i].y, w = KEY[i].w, h = KEY[i].h, on = (v->held & b) != 0;
        if (!part(2 + i, KEY_OF(on), x, y, w, h)) continue;
        if (i < 8) {                                    /* on the plates, which are round and flat */
            const uint32_t c = PAD[i >= 4][(const int[]){ 1, 3, 2, 0 }[i % 4]].colour;
            draw_box(x + w / 4, y + h / 4, w / 2, h / 2, DEEP, 256);
            draw_round(x, y, w, h, i < 4 ? 9 : h / 2, on ? WHITE : DARK, on ? WHITE : DARK, 256);
            draw_round(x + 2, y + 2, w - 4, h - 4, i < 4 ? 7 : h / 2 - 2, on ? draw_mix(c, WHITE, 140) : 0x4A3A34u, on ? c : 0x2A1D19u, 256);
            draw_shape_middle(SHAPE_22 + PAD[i >= 4][(const int[]){ 1, 3, 2, 0 }[i % 4]].sign, x + w / 2, y + h / 2, on ? WHITE : draw_mix(c, WHITE, i < 4 ? 200 : 60), 256);
        } else {
            draw_round(x, y, w, h, 9, on ? WHITE : ORANGE, on ? WHITE : DEEP, 256);
            draw_round(x + 2, y + 2, w - 4, h - 4, 7, on ? ORANGE : 0x3A2A24u, on ? DEEP : DARK, 256);
            draw_text(h > 24 ? MIDDLE : SMALL, b == B_L ? "L" : b == B_R ? "R" : b == B_START ? "START" : "SELECT", x + w / 2, y + h / 2 - (h > 24 ? 9 : 7), w, AT_MIDDLE, WHITE);
        }
    }
}

static void draw_idle(const lower_view *v) {
    if (!part(0, KEY_OF(v->down), 0, 0, LOWER_W, LOWER_H)) return;
    tiles();
    language_button(v->down == LANGUAGE);
    draw_shape(SHAPE_HEART_BIG, 118, 34, RUST, 90);
    draw_shape(SHAPE_HEART_BIG, 115, 30, v->down == PLAY ? ROSE : PINK, 256);
    draw_shape_middle(SHAPE_NOTE_BIG, 160, 68, WHITE, 256);
    draw_box(0, 132, LOWER_W, 34, DEEP, 225);
    draw_box(0, 132, LOWER_W, 1, YELLOW, 256);
    draw_box(0, 165, LOWER_W, 1, YELLOW, 256);
    draw_rimmed(LARGE, "Megpoid the Music♯", 160, 136, 310, AT_MIDDLE, WHITE, RUST);
    draw_rimmed(MIDDLE, say(T_START_HINT), 160, 186, 310, AT_MIDDLE, WHITE, RUST);
}

area lower_draw(const lower_view *v) {
    static int place = -1, page, english, level;
    g_dirty = (area){ 0, 0, 0, 0 };
    g_english = v->english;
    g_all = place != (int)v->s.place || page != v->s.page || english != v->english || (v->s.place == L_PLAYING && level != v->s.level);
    place = (int)v->s.place; page = v->s.page; english = v->english; level = v->s.level;
    switch (v->s.place) {
    case L_HOME: draw_home(v); break;
    case L_LIST: draw_list(v); break;
    case L_READY: draw_ready(v); break;
    case L_LOADING: draw_loading(v); break;
    case L_PLAYING: draw_playing(v); break;
    case L_RESULT: draw_result(v); break;
    case L_PAGE: draw_page(v); break;
    default: draw_idle(v); break;
    }
    draw_clip = (area){ 0, 0, LOWER_W, LOWER_H };
    return g_dirty;
}
