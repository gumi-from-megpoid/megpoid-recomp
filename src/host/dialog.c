/* See dialog.h. */

#include "dialog.h"
#include "look.h"
#include "render.h"
#include "text.h"
#include "window.h"
#include "../port/port.h"

#include <psprecomp/hle.h>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_init.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In units of 1/544 of the window's height. */
enum { WIDTH = 620, SIDE = 42, TITLE = 52, TEXT = 90, TEXT_SIZE = 18, LINES = 8, BUTTON_H = 54, BUTTON_GAP = 22, FOOT = 42 };
#define LOOK_US 10000

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { dialog d; int open, at, answer; unsigned changes; } g_is = { .answer = DIALOG_WAITING };
static struct { char text[160]; unsigned changes; int pressed; } g_line;
static CGRect g_panel;          /* on the window, and a unit of it in pixels: the main thread's */
static double g_unit;
static int g_height;

static int count_of(const dialog *d) { int n = 0; while (n < DIALOG_CHOICES && *d->choice[n]) n++; return n; }

void dialog_open(const dialog *d) {
    pthread_mutex_lock(&g_lock);
    g_is.d = *d;
    g_is.open = 1;
    g_is.at = d->first;
    g_is.answer = DIALOG_WAITING;
    g_is.changes++;
    pthread_mutex_unlock(&g_lock);
}

static void finish(int answer) {
    pthread_mutex_lock(&g_lock);
    if (g_is.open) { g_is.open = 0; g_is.answer = answer; g_is.changes++; }
    pthread_mutex_unlock(&g_lock);
}

void dialog_close(void) { finish(DIALOG_WAITING); }

int dialog_answer(void) {
    pthread_mutex_lock(&g_lock);
    const int a = g_is.answer;
    g_is.answer = DIALOG_WAITING;
    pthread_mutex_unlock(&g_lock);
    return a;
}

int dialog_is_open(void) {
    pthread_mutex_lock(&g_lock);
    const int open = g_is.open;
    pthread_mutex_unlock(&g_lock);
    return open;
}

int dialog_ask(const dialog *d) {
    dialog_open(d);
    for (;;) {
        const int a = dialog_answer();
        if (a != DIALOG_WAITING || !dialog_is_open()) return a == DIALOG_WAITING ? DIALOG_BACK : a;
        psp_threadman_sleep_us(LOOK_US);        /* the game's other threads, its music among them, go on */
    }
}

void dialog_tell(const char *title, const char *text) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, "%s", text);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", "OK");
    dialog_open(&d);
}

void dialog_line(const char *text) {
    pthread_mutex_lock(&g_lock);
    if (strcmp(text, g_line.text)) { snprintf(g_line.text, sizeof g_line.text, "%s", text); g_line.changes++; g_line.pressed = 0; }
    pthread_mutex_unlock(&g_lock);
}

int dialog_line_pressed(void) {
    pthread_mutex_lock(&g_lock);
    const int pressed = g_line.pressed;
    g_line.pressed = 0;
    pthread_mutex_unlock(&g_lock);
    return pressed;
}

/* Clipboards belong to the main thread. */
static void SDLCALL copy_now(void *text) { if (!SDL_SetClipboardText(text)) fprintf(stderr, "dialog: %s\n", SDL_GetError()); free(text); }

void dialog_copy(const char *text) {
    if (getenv("MEGPOID_HIDDEN")) { fprintf(stderr, "copied: %s\n", text); return; }        /* a test's, not the player's */
    char *own = strdup(text);
    if (own && !SDL_RunOnMainThread(copy_now, own, false)) free(own);
}

/* ---- using it ---------------------------------------------------------------- */

static void go(int to) {
    pthread_mutex_lock(&g_lock);
    const int n = count_of(&g_is.d);
    if (g_is.open && n) { to = (to + n) % n; if (to != g_is.at) { g_is.at = to; g_is.changes++; } }
    pthread_mutex_unlock(&g_lock);
}

void dialog_step(uint32_t held) {
    static uint32_t was = ~0u, before = ~0u;
    if (!dialog_is_open()) {
        pthread_mutex_lock(&g_lock);
        if (*g_line.text && held & ~before & input_bit(IN_TRIANGLE)) g_line.pressed = 1;
        pthread_mutex_unlock(&g_lock);
        before = held;
        was = ~0u;              /* the button that opened it is still held */
        return;
    }
    before = ~0u;
    const uint32_t press = held & ~was;
    was = held;
    const int at = g_is.at;
    if (press & (input_bit(IN_LEFT) | input_bit(IN_UP))) go(at - 1);
    else if (press & (input_bit(IN_RIGHT) | input_bit(IN_DOWN))) go(at + 1);
    else if (press & input_bit(IN_CIRCLE)) finish(count_of(&g_is.d) ? at : DIALOG_BACK);
    else if (press & input_bit(IN_CROSS)) finish(DIALOG_BACK);
    if (!dialog_is_open()) input_let_go();
}

static CGRect button(int i, int n) {
    const CGFloat w = n == 1 ? 200 : (WIDTH - 2 * SIDE - (n - 1) * BUTTON_GAP) / (CGFloat)n, all = n * w + (n - 1) * BUTTON_GAP;
    return CGRectMake((WIDTH - all) / 2 + i * (w + BUTTON_GAP), g_height - FOOT - BUTTON_H, w, BUTTON_H);
}

void dialog_mouse(float x, float y, int pressed) {
    if (!dialog_is_open() || !g_unit) return;
    const CGPoint p = CGPointMake((x - g_panel.origin.x) / g_unit, (y - g_panel.origin.y) / g_unit);
    const int n = count_of(&g_is.d);
    for (int i = 0; i < n; i++) if (CGRectContainsPoint(button(i, n), p)) { go(i); if (pressed) finish(i); }
}

/* ---- drawing it ---------------------------------------------------------------- */

static int lines(CGContextRef c, const dialog *d) {
    int n = 0;
    const char *rest = d->text;
    for (const char *line; (line = str_cut(&rest, "\n")) != NULL; )
        n += *line ? put_lines(c, line, SIDE, TEXT + n * TEXT_SIZE * 1.4, TEXT_SIZE, WHITE, WIDTH - 2 * SIDE, LINES - n) : 1;
    return n;
}

static void draw(CGContextRef c, const dialog *d, int at) {
    look_box(c, WIDTH, g_height);
    put(c, d->title, SIDE, TITLE, 25, ART_BOLD, WHITE, AT_LEFT, WIDTH - 2 * SIDE);
    look_line(c, SIDE, TITLE + 11, WIDTH - 2 * SIDE);
    lines(c, d);
    const int n = count_of(d);
    for (int i = 0; i < n; i++) {
        const CGRect r = button(i, n);
        look_button(c, d->choice[i], r.origin.x, r.origin.y, r.size.width, r.size.height, i == at);
    }
}

/* The line alone. */
static void draw_line(int w, int h) {
    static unsigned drawn = 0;
    static int was_w, was_h, shown;
    char text[sizeof g_line.text];
    pthread_mutex_lock(&g_lock);
    const unsigned changes = g_line.changes;
    memcpy(text, g_line.text, sizeof text);
    pthread_mutex_unlock(&g_lock);
    if (!*text) { if (shown) window_overlay(OVERLAY_ROOM, NULL, 0, 0, 0, 0); shown = 0; return; }
    if (shown && changes == drawn && w == was_w && h == was_h) return;
    drawn = changes; was_w = w; was_h = h; shown = 1;
    void *pool = pool_in();
    enum { LW = 620, LH = 36 };
    const double unit = fmin(h / 544.0, w / 960.0);
    const int pw = (int)(LW * unit), ph = (int)(LH * unit);
    uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
    CGContextRef c = px ? cg_canvas(px, LW, LH, unit, 1) : NULL;
    if (c) {
        box(c, 0, 0, LW, LH, 10, LOOK_TAB);
        put(c, text, LW / 2, 24, 16, ART_BOLD, WHITE, AT_MIDDLE, LW - 32);
        CGContextRelease(c);
        window_overlay(OVERLAY_ROOM, px, (w - pw) / 2, h - ph - (int)(14 * unit), pw, ph);
    }
    free(px);
    pool_out(pool);
}

void dialog_draw(int w, int h) {
    draw_line(w, h);
    static unsigned drawn;
    static int was_w, was_h, shown;
    pthread_mutex_lock(&g_lock);
    const dialog d = g_is.d;
    const int open = g_is.open, at = g_is.at;
    const unsigned changes = g_is.changes;
    pthread_mutex_unlock(&g_lock);
    if (!open) { if (shown) window_overlay(OVERLAY_DIALOG, NULL, 0, 0, 0, 0); shown = 0; return; }
    if (shown && changes == drawn && w == was_w && h == was_h) return;
    drawn = changes; was_w = w; was_h = h; shown = 1;
    void *pool = pool_in();
    uint32_t none[4];
    CGContextRef m = cg_canvas(none, 1, 1, 1, 1);      /* to measure on */
    const int n = m ? lines(m, &d) : 1;
    CGContextRelease(m);
    g_height = TEXT + (int)((n - 1) * TEXT_SIZE * 1.4) + 28 + BUTTON_H + FOOT;
    g_unit = fmin(h / 544.0, w / 960.0);
    const int pw = (int)(WIDTH * g_unit), ph = (int)(g_height * g_unit);
    uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
    CGContextRef c = px ? cg_canvas(px, WIDTH, g_height, g_unit, 1) : NULL;
    if (c) {
        draw(c, &d, at);
        CGContextRelease(c);
        g_panel = CGRectMake((w - pw) / 2, (h - ph) / 2, pw, ph);
        window_overlay(OVERLAY_DIALOG, px, (int)g_panel.origin.x, (int)g_panel.origin.y, pw, ph);
    }
    free(px);
    pool_out(pool);
}
