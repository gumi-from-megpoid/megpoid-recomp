#include "bars.h"
#include "look.h"
#include "notes.h"
#include "settings.h"
#include "../port/port.h"

#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* The screen between the game's title and the words of the song. */
#define TOP 23.0f
#define FOOT 238.0f
#define APART 48.0f                 /* of the game's own lanes, */
#define LEAST 31.0f                 /* and as near as its notes can be read */
#define BETWEEN 4.0f                /* two players */
#define HIT_X 90.0f                 /* where notes are to be hit, and come from */
#define FAR_X 512.0f

void bars_lay_out(int lanes, int players, bars_place *out) {
    const int others = players > 1 ? players - 1 : 0;
    const float all = FOOT - TOP - BETWEEN * (float)others;
    float own = fminf(APART, all / (float)(lanes * (others + 1)));
    float each = own;
    if (own < LEAST) { own = LEAST; each = (all - LEAST * (float)lanes) / (float)(lanes * others); }
    const float used = own * (float)lanes + (each * (float)lanes + BETWEEN) * (float)others;
    float y = TOP + (FOOT - TOP - used) / 2;
    *out = (bars_place){ .lanes = lanes, .players = players };
    for (int i = 0; i < others; i++, y += each * (float)lanes + BETWEEN)
        out->other[i] = (bars_block){ each, y + each * (float)lanes / 2, y, each * (float)lanes };
    out->own = (bars_block){ own, y + own * (float)lanes / 2, y, own * (float)lanes };
}

/* ---- the song, as the game has it ------------------------------------------- */

enum { NOTES = 6000 };
enum { JUDGE = 0x1B24, TALLY = 0xD4, COUNT = 0xF4, LIST = 0x44, WINDOW = 0x16C, NOW = 0x170 };       /* the first in the rhythm game's object */
enum { CODE = 4, START = 8, LENGTH = 0xC, HIT = 0x1C, PRESSED = 0x24 };                              /* a note */
#define HELD 0xF0                   /* ticks from which one is to be held */
#define CODES  0x08C55A90u          /* pairs of first and past the last, one for each lane of the charts */
#define KEYS   0x08C55AB8u          /* a letter for every code: U, R, D, L, T, C, X, S */
#define LANES  0x08C7C508u          /* those lanes to the screen's */
#define PLACES 0x08C7C478u          /* and where on it, by how many there are */

typedef struct { float at, end; uint8_t lane, key, real; } note;
static note g_note[NOTES];
static uint8_t g_mine[NOTES];
static int g_notes;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int on, first;                                      /* the first note that may still be seen */
    bars_place place;
    int player[MATCH_PLAYERS - 1];
    float now, window, rate;                            /* ticks, and ticks in a second */
    double when;
    struct { int from, there; uint8_t packed[MATCH_NOTES / 2]; } heard[MATCH_PLAYERS];
} g;

static float f32(uint32_t at) { return psp_bits_to_f32(psp_read32(at)); }

static int read_note(uint32_t judge, uint32_t at, int lanes, note *n) {
    static const char KEY[] = "URDLTCXS";
    const int32_t code = (int32_t)psp_read32(at + CODE);
    *n = (note){ .at = (float)(int32_t)psp_read32(at + START), .end = (float)(int32_t)psp_read32(at + START) };
    (void)judge;
    if (!code) return 0;
    for (uint32_t row = 0; row < 10; row++) {
        const int32_t first = (int32_t)psp_read32(CODES + row * 8), past = (int32_t)psp_read32(CODES + row * 8 + 4);
        if (code < first || code >= past) continue;
        const uint32_t lane = psp_read32(LANES + row * 4);
        const char letter = (char)psp_read8(KEYS + (uint32_t)(code - first)), *key = letter ? strchr(KEY, letter) : NULL;
        if (lane > 3 || !key) return 0;
        const int32_t length = (int32_t)psp_read32(at + LENGTH), place = (int32_t)psp_read32(PLACES + (uint32_t)lanes * 16 + lane * 4);
        n->lane = (uint8_t)(place < 0 || place > 3 ? 0 : place);
        n->key = (uint8_t)(key - KEY);
        n->real = 1;
        if (length > HELD) n->end += (float)length;
        return 1;
    }
    return 0;
}

static uint32_t note_at(uint32_t rhythm, int i) { return psp_read32(psp_read32(psp_read32(rhythm + JUDGE + TALLY) + LIST) + (uint32_t)i * 4); }

int bars_begin(unsigned rhythm, const bars_place *place, const int player[MATCH_PLAYERS - 1]) {
    int n = (int)psp_read32(rhythm + JUDGE + COUNT);
    if (n < 0 || n > NOTES) n = n < 0 ? 0 : NOTES;
    pthread_mutex_lock(&g_lock);
    g_notes = n;
    for (int i = 0; i < n; i++) read_note(rhythm + JUDGE, note_at(rhythm, i), place->lanes, &g_note[i]);
    memset(g_mine, 0, sizeof g_mine);
    memset(&g, 0, sizeof g);
    g.place = *place;
    memcpy(g.player, player, sizeof g.player);
    for (int i = 0; i < place->players - 1; i++) g.heard[player[i]].there = 1;
    g.now = -1e9f;
    g.on = 1;
    pthread_mutex_unlock(&g_lock);
    return n;
}

const uint8_t *bars_step(unsigned rhythm, int *next) {
    static int newest;
    const double when = now_seconds();
    const float now = f32(rhythm + JUDGE + NOW), window = f32(rhythm + JUDGE + WINDOW);
    pthread_mutex_lock(&g_lock);
    if (g.now < -1e8f) newest = 0;
    else if (now > g.now && when > g.when) {
        /* The game's clock goes in steps; how fast it goes on the whole is what counts in between. */
        const float rate = (now - g.now) / (float)(when - g.when);
        g.rate = g.rate > 0 ? g.rate + (rate - g.rate) * 0.05f : rate;
    }
    if (now != g.now) { g.now = now; g.when = when; }
    g.window = window;
    pthread_mutex_unlock(&g_lock);
    for (int i = newest > MATCH_NOTES ? newest - MATCH_NOTES : 0; i < g_notes; i++) {
        if (!g_note[i].real) { g_mine[i] = 1; if (g_note[i].at < now && i >= newest) newest = i + 1; continue; }
        if (g_note[i].at > now + window) break;
        const uint32_t at = note_at(rhythm, i);
        const int hit = (int)psp_read32(at + HIT), pressed = (int)psp_read32(at + PRESSED);
        const int holding = g_note[i].end > g_note[i].at && hit < 0 && pressed >= 0 && pressed < 4;
        g_mine[i] = (uint8_t)(hit >= 0 && hit <= 4 ? hit + 1 : holding ? 8 : 0);
        if (g_mine[i] && i >= newest) newest = i + 1;
    }
    *next = newest;
    return g_mine;
}

void bars_heard(int player, int from, const uint8_t packed[MATCH_NOTES / 2]) {
    pthread_mutex_lock(&g_lock);
    g.heard[player].from = from;
    memcpy(g.heard[player].packed, packed, MATCH_NOTES / 2);
    pthread_mutex_unlock(&g_lock);
}
void bars_gone(int player) { pthread_mutex_lock(&g_lock); g.heard[player].there = 0; pthread_mutex_unlock(&g_lock); }
void bars_end(void) { pthread_mutex_lock(&g_lock); g.on = 0; pthread_mutex_unlock(&g_lock); }

/* ---- the pictures ------------------------------------------------------------ */

enum { KEY_PICTURES = 8, RING = KEY_PICTURES, FLASH = RING + 4, TAIL = FLASH + 4, SHADE = TAIL + 4, PICTURES };
static gpu_texture *g_new[PICTURES], *g_used[PICTURES];
static int g_fresh;

static const uint32_t LANE[4] = { RGBA(30, 190, 140, 255), RGBA(236, 50, 90, 255), RGBA(230, 60, 160, 255), RGBA(50, 130, 230, 255) };

static gpu_texture *picture(int which, double size) {
    const int side = which >= TAIL ? 8 : (int)ceil(size);
    uint32_t *px = calloc((size_t)side * (size_t)side, 4);
    CGContextRef c = px ? cg_canvas(px, 32, 32, side / 32.0, 1) : NULL;
    gpu_texture *t = NULL;
    if (c) {
        if (which < KEY_PICTURES) {
            static const input_button KEY[] = { IN_UP, IN_RIGHT, IN_DOWN, IN_LEFT, IN_TRIANGLE, IN_CIRCLE, IN_CROSS, IN_SQUARE };
            const input_sign s = input_sign_of(KEY[which]);
            box(c, 1, 1, 30, 30, 15, WHITE);
            art_button(c, &s, input_kind(), KEY[which], 6.5, 6.5, 25.5, 25.5);
        } else if (which < TAIL) {
            const int lit = which >= FLASH;
            const uint32_t colour = LANE[(which - RING) % 4];
            if (lit) box(c, 1, 1, 30, 30, 15, RGBA(255, 255, 255, 150));
            CGPathRef p = CGPathCreateWithEllipseInRect(CGRectMake(4, 4, 24, 24), NULL);
            CGContextAddPath(c, p);
            cg_stroke_colour(c, lit ? WHITE : colour);
            CGContextSetLineWidth(c, 3);
            CGContextStrokePath(c);
            CGPathRelease(p);
        } else if (which < SHADE) box(c, 0, 0, 32, 32, 0, (LANE[which - TAIL] & 0xFFFFFF) | 0xA0000000u);
        else box(c, 0, 0, 32, 32, 0, RGBA(20, 14, 18, 96));
        CGContextRelease(c);
        t = gpu_texture_new(px, side, side, 0, 1);
    }
    free(px);
    return t;
}

void bars_draw(int w, int h) {
    static double made;
    static unsigned inputs;
    pthread_mutex_lock(&g_lock);
    const int on = g.on;
    const float apart = g.place.other[0].apart;
    pthread_mutex_unlock(&g_lock);
    if (!on || apart <= 0) return;
    const double size = fmin(apart, 32) * look_whole(w, h).unit * 2;
    if (made == size && inputs == input_changes()) return;
    made = size;
    inputs = input_changes();
    gpu_texture *t[PICTURES];
    void *pool = pool_in();
    for (int i = 0; i < PICTURES; i++) t[i] = picture(i, size);
    pool_out(pool);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < PICTURES; i++) { if (g_fresh && g_new[i]) gpu_texture_free(g_new[i]); g_new[i] = t[i]; }
    g_fresh = 1;
    pthread_mutex_unlock(&g_lock);
}

/* ---- on the screen ----------------------------------------------------------- */

typedef struct { gpu_over *out; int n, room, w, h; double x, y, kx, ky; } sheet;

/* A picture between two points; the screen is 480 wide, and what is past that is not seen. */
static void lay(sheet *s, int which, float x0, float y0, float x1, float y1) {
    if (s->n == s->room || !g_used[which] || x1 <= 0 || x0 >= 480) return;
    gpu_over *o = &s->out[s->n++];
    o->t = g_used[which];
    o->rect[0] = (float)((s->x + x0 * s->kx) / s->w * 2 - 1);
    o->rect[1] = (float)(1 - (s->y + y0 * s->ky) / s->h * 2);
    o->rect[2] = (float)((s->x + x1 * s->kx) / s->w * 2 - 1);
    o->rect[3] = (float)(1 - (s->y + y1 * s->ky) / s->h * 2);
}

int bars_overs(gpu_over *out, int room, const double at[4], int w, int h, double when) {
    const int aspect43 = settings_get(SET_ASPECT) == 2;
    const double bh = aspect43 ? at[3] * (272.0 / 360.0) : at[3];
    const double by = aspect43 ? at[1] + (at[3] - bh) / 2.0 : at[1];
    sheet s = { out, 0, room, w, h, at[0], by, at[2] / 480, bh / 272 };
    pthread_mutex_lock(&g_lock);
    if (g_fresh) {
        for (int i = 0; i < PICTURES; i++) { if (g_used[i]) gpu_texture_free(g_used[i]); g_used[i] = g_new[i]; g_new[i] = NULL; }
        g_fresh = 0;
    }
    if (!g.on || g.window <= 0) { pthread_mutex_unlock(&g_lock); return 0; }
    /* On from the last look at the game's clock, but not far: it may be waiting for something. */
    const double on = now_seconds() - g.when;
    float now = g.now + g.rate * (float)(on < 0.1 ? on : 0.1);
    notes_tick(when, &now);                 /* where the player's own are, if a song plays */
    const float scale = (FAR_X - HIT_X) / g.window;
    while (g.first < g_notes && g_note[g.first].end < now - g.window) g.first++;
    for (int k = 0; k < g.place.players - 1; k++) {
        const bars_block *b = &g.place.other[k];
        const int player = g.player[k];
        const float half = fminf(b->apart, 32) / 2;
        if (!g.heard[player].there) continue;
        lay(&s, SHADE, 0, b->top, 480, b->top + b->height);
        int lit = 0;
        const int ring = s.n;
        for (int l = 0; l < g.place.lanes; l++) {
            const float y = b->top + ((float)l + 0.5f) * b->apart;
            lay(&s, RING + l, HIT_X - half, y - half, HIT_X + half, y + half);
        }
        for (int i = g.first; i < g_notes; i++) {
            const note *n = &g_note[i];
            float x = HIT_X + (n->at - now) * scale, end = HIT_X + (n->end - now) * scale;
            if (x > 480 + half) break;
            if (!n->real) continue;
            const int is = match_note(g.heard[player].packed, g.heard[player].from, i);
            const int hit = is > 0 && is < 5, held = is == 8;
            if (hit && fabsf(n->end - now) < g.window * 0.06f) lit |= 1 << n->lane;
            if (hit || end < -half) continue;
            if (held) x = HIT_X;
            const float y = b->top + ((float)n->lane + 0.5f) * b->apart;
            if (n->end > n->at && end > x) lay(&s, TAIL + n->lane, x, y - half * 0.45f, end, y + half * 0.45f);
            lay(&s, n->key, x - half, y - half, x + half, y + half);
        }
        for (int l = 0; l < g.place.lanes; l++) if (lit >> l & 1 && ring + l < s.n) out[ring + l].t = g_used[FLASH + l];
    }
    pthread_mutex_unlock(&g_lock);
    return s.n;
}
