#include "notes.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define MUSIC       0x08CB6740u     /* the player of songs, */
#define MUSIC_PLAYS 0x08AF25ACu
#define MUSIC_AT    0x08AF246Cu     /* and where it is, in seconds: counted in blocks of 46 ms, and the time since the last */
#define LANES       0x08CE1E08u     /* from and to where the icons of each go */
enum { NOW = 0x170, END = 0x174, TEMPO = 0x2C4 };       /* in the judge: ticks now and at the right end; and */
enum { T_TICK = 4, T_MS = 8, T_BEAT = 0x18, T_SIZE = 0x20 };     /* the part of the song with one tempo */
#define BEAT 960.0                  /* ticks */
#define HIT_X 90.0f                 /* a bar that is held begins here, */
#define HIDE_FROM 140.0f            /* and with the item that hides icons they end and begin here */
#define HIDE_TO 430.0f

/* How far the picture is behind the music, in seconds. By the game's own way an icon was seen this long after the
 * time it was placed for: 11 ms that its clock is old on average, two frames until it is drawn, and one more on the way
 * to the next. It is kept, at every frame rate, so that hitting by eye is as it was. */
#define BEHIND 0.062
#define WIDE  31.0f                 /* pixels: an icon as it is drawn, */
#define HIGH  32.0f
#define HALF  0.5f                  /* that all is drawn left of its place and above it */
#define SAME  0.05f                 /* It is there exactly, and just as large: sparks fly past that are nearly so. */
#define LANE  0.6f                  /* but in some lanes half a pixel higher */
#define TAIL  8.0f                  /* how high the bar of a held note is */
#define EVEN  1.0                   /* seconds that the clock is evened out over */
#define START 0.05                  /* seconds in which it may still be set right at once, for BEHIND hides them; then */
#define TURN  0.01                  /* it only goes this much faster or slower, until it is right */
#define JUMP  40.0                  /* ms: no jitter, but another place in the song */
#define ALONE 0.05                  /* seconds it goes on without news: the game may have been paused */
#define AHEAD 200.0                 /* ms: when it goes on after that, the icons are ahead. They never go back, but */
#define SLOW  0.5                   /* at this speed until the music has caught up */

enum { ICONS = 128, BARS = 64, LAYOUTS = 4 };
typedef struct { float x0, x1, y0, y1; int left, right; } bar;
typedef struct { float tick, per_tick; int icons, bars; struct { float x, y; } icon[ICONS]; bar bar[BARS]; } layout;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static layout g_layout[LAYOUTS];    /* the game's lists are drawn a frame or two after they are made */
static unsigned g_layouts;
static struct { double at, ms, last, since; unsigned n; struct { double tick, ms, beat; } tempo[2]; } g;

static struct { double when, ms; int ahead; } g_seen;       /* the last picture; and whether it was held since the music was caught up with */

static float f32(uint32_t at) { return psp_bits_to_f32(psp_read32(at)); }

static float ask(uint32_t what, uint32_t *whole) {
    const psp_cpu_state was = psp_cpu;
    psp_cpu.r[4] = MUSIC;
    psp_call_from_host(what);
    const float f = psp_cpu.f[0];
    if (whole) *whole = psp_cpu.r[2];
    psp_cpu = was;
    return f;
}

static double expected(double when) { return g.ms + (when - g.at) * 1000; }

static void hear(double now, double ms) {
    const double off = ms - expected(now), since = now - g.last;
    if (!g.n || since > 0.2 || fabs(off) > JUMP) { g.n = 1; g.ms = ms; g.since = now; }
    else {
        const double most = now - g.since < START ? JUMP : since * 1000 * TURN;
        g.n++;
        g.ms = expected(now) + fmax(-most, fmin(most, off * fmin(1, fmax(since / EVEN, 1.0 / g.n))));
    }
    g.at = g.last = now;
}

int notes_on_layout(void) {
    const uint32_t judge = psp_cpu.r[4], tempo = psp_read32(judge + TEMPO);
    uint32_t plays;
    ask(MUSIC_PLAYS, &plays);
    const double ms = plays ? ask(MUSIC_AT, NULL) * 1000.0 : 0, now = now_seconds();
    const float tick = f32(judge + NOW), window = f32(judge + END) - tick;
    pthread_mutex_lock(&g_lock);
    layout *l = &g_layout[++g_layouts % LAYOUTS];
    l->icons = l->bars = 0;
    l->tick = tick;
    l->per_tick = window > 0 ? (f32(LANES + 8) - f32(LANES)) / window : 0;
    if (ms > 0 && tempo) {
        hear(now, ms);
        for (uint32_t i = 0; i < 2; i++) {
            const uint32_t t = tempo + i * T_SIZE;
            g.tempo[i].tick = (int32_t)psp_read32(t + T_TICK);
            g.tempo[i].ms = (int32_t)psp_read32(t + T_MS);
            g.tempo[i].beat = (int32_t)psp_read32(t + T_BEAT);
        }
    } else g.n = 0;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int notes_on_place(void) {
    const uint32_t lane = LANES + psp_cpu.r[6] * 16;
    if (psp_cpu.r[6] > 3) return 0;
    const float far = psp_cpu.f[12];
    pthread_mutex_lock(&g_lock);
    layout *l = &g_layout[g_layouts % LAYOUTS];
    if (l->icons < ICONS) {
        l->icon[l->icons].x = f32(lane) + (f32(lane + 8) - f32(lane)) * far;
        l->icon[l->icons++].y = f32(lane + 4) + (f32(lane + 12) - f32(lane + 4)) * far;
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static void add_bar(bar b) {
    pthread_mutex_lock(&g_lock);
    layout *l = &g_layout[g_layouts % LAYOUTS];
    if (l->bars < BARS) l->bar[l->bars++] = b;
    pthread_mutex_unlock(&g_lock);
}

int notes_on_tail(void) {
    const uint32_t a = psp_cpu.r[5], b = psp_cpu.r[6];
    const float x0 = f32(a), x1 = f32(b), y = f32(a + 4);
    add_bar((bar){ x0, x1, y - TAIL / 2, y + TAIL / 2, x0 != HIT_X && x0 != HIDE_TO, x1 != HIDE_FROM });
    return 0;
}

int notes_on_line(void) {
    const uint32_t a = psp_cpu.r[5], b = psp_cpu.r[6];
    const float x = f32(a), y0 = f32(a + 4), y1 = f32(b + 4);
    add_bar((bar){ x - 4, x + 4, fminf(y0, y1), fmaxf(y0, y1), 1, 1 });
    return 0;
}

int notes_is_icon(float w, float h) { return fabsf(w - WIDE) < 0.1f && fabsf(h - HIGH) < 0.1f; }

int notes_find(float x0, float y0, float x1, float y1, notes_piece *out) {
    x0 += HALF; y0 += HALF; x1 += HALF; y1 += HALF;
    const float x = (x0 + x1) / 2, y = (y0 + y1) / 2;
    const int icon = notes_is_icon(x1 - x0, y1 - y0);
    float best = SAME;
    pthread_mutex_lock(&g_lock);
    /* The newest first: where two would do, they are of the same time. */
    for (unsigned k = 0; k < LAYOUTS; k++) {
        const layout *l = &g_layout[(g_layouts - k) % LAYOUTS];
        notes_piece is = { 1, 1, l->tick, l->per_tick };
        for (int i = 0; icon && i < l->icons; i++) {
            const float off = fabsf(x - l->icon[i].x);
            if (fabsf(y - l->icon[i].y) < LANE && off < best) { best = off; *out = is; }
        }
        for (int i = 0; i < l->bars; i++) {
            const bar *b = &l->bar[i];
            const float off = fmaxf(fmaxf(fabsf(x0 - b->x0), fabsf(x1 - b->x1)), fmaxf(fabsf(y0 - b->y0), fabsf(y1 - b->y1)));
            is.left = b->left;
            is.right = b->right;
            if (off < best - 0.01f) { best = off; *out = is; }
        }
    }
    pthread_mutex_unlock(&g_lock);
    return best < SAME;
}

int notes_on(void) {
    pthread_mutex_lock(&g_lock);
    const int on = g.n > 0;
    pthread_mutex_unlock(&g_lock);
    return on;
}

int notes_tick(double when, float *tick) {
    pthread_mutex_lock(&g_lock);
    const int on = g.n > 0;
    if (on) {
        const int alone = when - BEHIND > g.last + ALONE;
        double ms = fmax(0, expected(alone ? g.last + ALONE : when - BEHIND));
        const double least = g_seen.ms + (alone ? 0 : fmax(0, fmin(when - g_seen.when, 0.05)) * 1000 * SLOW);
        if (alone) g_seen.ahead = ms > AHEAD;       /* not at the start, where its clock is still being set */
        else if (ms >= least || g_seen.ms - ms >= AHEAD) g_seen.ahead = 0;
        if (g_seen.ahead && ms < least) ms = least;
        g_seen.when = when;
        g_seen.ms = ms;
        const int i = ms >= g.tempo[1].ms && g.tempo[1].ms > g.tempo[0].ms;
        *tick = (float)(g.tempo[i].tick + (g.tempo[i].beat > 0 ? (ms - g.tempo[i].ms) * BEAT / g.tempo[i].beat : 0));
    } else g_seen.ms = g_seen.ahead = 0;
    pthread_mutex_unlock(&g_lock);
    return on;
}
