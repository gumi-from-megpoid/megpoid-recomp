/* The prompt of osk_ask.h, drawn over the game like a dialog. The letters come from the system: its
 * keyboard, its input method, or the one on a phone's screen. */
#include "osk.h"
#include "osk_ask.h"
#include "osk_panel.h"
#include "input.h"
#include "look.h"
#include "render.h"
#include "script.h"
#include "text.h"
#include "window.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

/* In units of 1/544 of the window's height. */
enum { WIDTH = 520, HEIGHT = 214, SIDE = 30, BUTTON_Y = 158, BUTTON_W = 214, BUTTON_H = 40, FIELD_Y = 88, FIELD_H = 42 };

static SDL_Window *g_window;
static osk_question g_q;
static char g_editing[256];     /* kana on their way to being kanji */
static int g_open, g_length, g_at, g_dirty;     /* g_at: 0 the first button */
static CGRect g_panel;
static double g_unit;

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

static void finish(int yes) {
    if (yes && g_q.needed && osk_blank(g_q.text)) return;
    osk_answer(yes ? g_q.text : NULL);
}

static void add(const char *utf8) {
    uint16_t more[OSK_MOST + 1], all[2 * OSK_MOST + 2];
    const int n = osk_from_utf8(utf8, OSK_MOST, more);
    memcpy(all, g_q.text, (size_t)g_length * 2);
    memcpy(all + g_length, more, (size_t)n * 2);
    g_length = osk_fit(all, g_length + n, g_q.limit, g_q.text);
    g_dirty = 1;
}

int osk_event(const SDL_Event *e) {
    if (!g_open) return 0;
    switch (e->type) {
    case SDL_EVENT_TEXT_INPUT: *g_editing = 0; add(e->text.text); return 1;
    case SDL_EVENT_TEXT_EDITING: snprintf(g_editing, sizeof g_editing, "%s", e->edit.text ? e->edit.text : ""); g_dirty = 1; return 1;
    case SDL_EVENT_KEY_DOWN:
        if (*g_editing) return 1;                       /* the input method's */
        if (e->key.key == SDLK_BACKSPACE && g_length) { g_q.text[--g_length] = 0; g_dirty = 1; }
        else if (e->key.key == SDLK_RETURN || e->key.key == SDLK_KP_ENTER) finish(1);
        else if (e->key.key == SDLK_ESCAPE || e->key.key == SDLK_AC_BACK) finish(0);
        else if (e->key.key == SDLK_V && e->key.mod & SDL_KMOD_CTRL) { char *s = SDL_GetClipboardText(); if (s) add(s); SDL_free(s); }
        return 1;
    default: return 0;
    }
}

int osk_mouse(float x, float y, int pressed) {
    if (!g_open || !g_unit) return 0;
    const double u = (x - g_panel.origin.x) / g_unit, v = (y - g_panel.origin.y) / g_unit;
    if (v >= BUTTON_Y && v < BUTTON_Y + BUTTON_H) for (int i = 0; i < 2; i++) {
        const double at = i ? WIDTH - SIDE - BUTTON_W : SIDE;
        if (u < at || u >= at + BUTTON_W) continue;
        if (g_at != i) { g_at = i; g_dirty = 1; }
        if (pressed) finish(!i);
    } else if (pressed && v >= FIELD_Y && v < FIELD_Y + FIELD_H && g_window) SDL_StartTextInput(g_window);      /* a phone's keyboard may have been put away */
    return 1;
}

static void draw(CGContextRef c) {
    char text[OSK_MOST * 3 + 1], *p = text;
    for (int i = 0; i < g_length; i++) p += str_put(g_q.text[i], p);
    *p = 0;
    look_box(c, WIDTH, HEIGHT);
    put(c, g_q.name, SIDE, 42, 22, ART_BOLD, WHITE, AT_LEFT, WIDTH - 2 * SIDE);
    put(c, *g_q.hint ? g_q.hint : str(say("Up to %d characters.", "%d文字まで入力できます。"), g_q.limit), SIDE, 68, 14, ART_MEDIUM, WHITE, AT_LEFT, WIDTH - 2 * SIDE - 70);
    put(c, str("%d / %d", g_length, g_q.limit), WIDTH - SIDE, 68, 14, ART_MEDIUM, WHITE, AT_RIGHT, 80);
    box(c, SIDE, FIELD_Y, WIDTH - 2 * SIDE, FIELD_H, 10, LOOK_YELLOW);
    box(c, SIDE + 2, FIELD_Y + 2, WIDTH - 2 * SIDE - 4, FIELD_H - 4, 8, WHITE);
    const CGFloat room = WIDTH - 2 * SIDE - 28, x = SIDE + 12;
    CGFloat w = put(c, text, x, FIELD_Y + 28, 19, ART_BOLD, INK, AT_LEFT, room);
    if (*g_editing) w += put(c, g_editing, x + w, FIELD_Y + 28, 19, ART_BOLD, ORANGE, AT_LEFT, room - w > 20 ? room - w : 20);
    box(c, x + w + 2, FIELD_Y + 10, 2, FIELD_H - 20, 1, ORANGE);
    for (int i = 0; i < 2; i++) {
        const CGFloat at = i ? WIDTH - SIDE - BUTTON_W : SIDE;
        const int can = i || !g_q.needed || !osk_blank(g_q.text), here = i == g_at && can;
        look_button(c, can ? i ? say("Cancel", "キャンセル") : say("OK", "決定") : "-", at, BUTTON_Y, BUTTON_W - 5, BUTTON_H, here);
    }
}

void osk_draw(int w, int h) {
    static int was_w, was_h, shown;
    if (!g_open) { if (shown) window_overlay(OVERLAY_DIALOG, NULL, 0, 0, 0, 0); shown = 0; return; }
    if (shown && !g_dirty && w == was_w && h == was_h) return;
    shown = 1; g_dirty = 0; was_w = w; was_h = h;
    void *pool = pool_in();
    g_unit = fmin(h / 544.0, w / 960.0);
    const int pw = (int)(WIDTH * g_unit), ph = (int)(HEIGHT * g_unit);
    uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
    CGContextRef c = px ? cg_canvas(px, WIDTH, HEIGHT, g_unit, 1) : NULL;
    if (c) {
        draw(c);
        CGContextRelease(c);
        /* High up: the lower half may be a keyboard. */
        g_panel = CGRectMake((w - pw) / 2, (int)(24 * g_unit), pw, ph);
        window_overlay(OVERLAY_DIALOG, px, (int)g_panel.origin.x, (int)g_panel.origin.y, pw, ph);
    }
    free(px);
    pool_out(pool);
}

void osk_step(void *window, uint32_t pad) {
    static double opened;
    static uint32_t was;
    static const char *typed;   /* by a script, for tests */
    const double now = now_seconds();
    if (osk_is_open() && !g_open) {
        osk_question_now(&g_q);
        for (g_length = 0; g_q.text[g_length]; ) g_length++;
        g_open = g_dirty = 1;
        g_at = 0;
        *g_editing = 0;
        opened = now;
        was = ~0u;              /* the button that opened it is still held */
        typed = script_typed();
        if ((g_window = window)) SDL_StartTextInput(window);
    }
    if (g_open && typed && now - opened > 1.5) {
        const char *s = typed;
        typed = NULL;
        if (strcmp(s, SCRIPT_BACK)) { add(s); finish(1); if (osk_is_open()) finish(0); } else finish(0);
    } else if (g_open && !window && !typed) finish(0);      /* there is nobody to type */
    const uint32_t press = pad & ~was;
    was = pad;
    if (g_open && osk_is_open()) {
        if (press & (input_bit(IN_LEFT) | input_bit(IN_RIGHT))) { g_at = !g_at; g_dirty = 1; }
        if (press & input_bit(IN_CIRCLE)) finish(!g_at);
        else if (press & input_bit(IN_CROSS)) finish(0);
    }
    if (g_open && !osk_is_open()) { g_open = 0; if (g_window) SDL_StopTextInput(g_window); }
}
