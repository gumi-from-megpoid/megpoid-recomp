/* See touch.h. Where a thumb lands decides, not whether it hits a button's picture: each cluster takes the finger
 * for the button in whose direction it is, and thumbs may slide from one to the next. */
#include "touch.h"
#include "art_draw.h"
#include "input.h"
#include "panel.h"
#include "render.h"
#include "settings.h"
#include "window.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FINGERS 10
/* In units of 1/544 of the window's height, at the middle size. */
#define AWAY   74.0             /* of a button's middle from its cluster's */
#define ROUND  42.0             /* a button's radius */
#define REACH  172.0            /* how far from the cluster's middle it still takes a finger */

typedef struct { float x, y, half_w, half_h; } place;        /* pixels */

static struct { SDL_FingerID id; int used, button; float x, y; } g_finger[FINGERS];
static place g_at[IN_COUNT];
static float g_middle[2][2], g_reach, g_unit;                   /* the clusters */
static int g_w, g_h, g_dirty = 1;

static const input_button CROSS[2][4] = { { IN_RIGHT, IN_DOWN, IN_LEFT, IN_UP }, { IN_CIRCLE, IN_CROSS, IN_SQUARE, IN_TRIANGLE } };   /* clockwise from the right */

static int button_at(float x, float y) {
    for (int b = 0; b < IN_COUNT; b++) {
        if (b <= IN_TRIANGLE) continue;
        const float slack = 14 * g_unit;
        if (fabsf(x - g_at[b].x) < g_at[b].half_w + slack && fabsf(y - g_at[b].y) < g_at[b].half_h + slack) return b;
    }
    for (int side = 0; side < 2; side++) {
        const float dx = x - g_middle[side][0], dy = y - g_middle[side][1], far = hypotf(dx, dy);
        if (far > g_reach) continue;
        if (far < 14 * g_unit) return -2;                       /* between them all: whichever it was */
        return CROSS[side][(int)floorf(atan2f(dy, dx) / (float)(SDL_PI_D / 2) + 4.5f) % 4];
    }
    return -1;
}

int touch_event(const SDL_Event *e, int covered) {
    if (e->type != SDL_EVENT_FINGER_DOWN && e->type != SDL_EVENT_FINGER_MOTION && e->type != SDL_EVENT_FINGER_UP && e->type != SDL_EVENT_FINGER_CANCELED) return 0;
    if (e->type == SDL_EVENT_FINGER_DOWN) input_touched();
    const float x = e->tfinger.x * (float)g_w, y = e->tfinger.y * (float)g_h;
    int i = 0;
    while (i < FINGERS && !(g_finger[i].used && g_finger[i].id == e->tfinger.fingerID)) i++;
    if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) {
        if (i == FINGERS) return 0;
        g_finger[i].used = 0;
        g_dirty = 1;
        return 1;
    }
    if (covered || settings_get(SET_TOUCH) == 2) return 0;
    if (i == FINGERS) {
        const int b = e->type == SDL_EVENT_FINGER_DOWN ? button_at(x, y) : -1;
        if (b < 0) return 0;
        for (i = 0; i < FINGERS && g_finger[i].used; ) i++;
        if (i == FINGERS) return 0;
        g_finger[i].used = 1;
        g_finger[i].id = e->tfinger.fingerID;
        g_finger[i].button = b;
        g_dirty = 1;
        return 1;
    }
    /* Only from one of a cluster to another. */
    const int was = g_finger[i].button, b = button_at(x, y);
    if (was <= IN_TRIANGLE && b >= 0 && b <= IN_TRIANGLE && b != was) { g_finger[i].button = b; g_dirty = 1; }
    return 1;
}

uint32_t touch_held(void) {
    uint32_t held = 0;
    for (int i = 0; i < FINGERS; i++) if (g_finger[i].used) held |= input_bit((input_button)g_finger[i].button);
    return held;
}

/* Where all of it is on a window w by h, out of the way of a camera's hole and rounded corners. */
static void lay_out(SDL_Window *window, int w, int h) {
    static const float SIZE[3] = { 0.84f, 1, 1.18f };
    SDL_Rect safe = { 0, 0, w, h };
    int ww = w, wh = h;
    if (SDL_GetWindowSafeArea(window, &safe) && SDL_GetWindowSize(window, &ww, &wh) && ww > 0 && wh > 0) {
        safe.x = safe.x * w / ww; safe.w = safe.w * w / ww;
        safe.y = safe.y * h / wh; safe.h = safe.h * h / wh;
    }
    const float base = fminf((float)h / 544, (float)w / 960), u = g_unit = base * SIZE[settings_get(SET_TOUCH_SIZE)];
    const float left = (float)safe.x + 8 * base, right = (float)(safe.x + safe.w) - 8 * base, top = (float)safe.y + 8 * base, foot = (float)(safe.y + safe.h);
    const float in = (float)(AWAY + ROUND) * u;
    g_w = w;
    g_h = h;
    g_reach = (float)REACH * u;
    g_middle[0][0] = left + in;
    g_middle[1][0] = right - in;
    g_middle[0][1] = g_middle[1][1] = fminf(foot - in - 26 * base, (float)h * 0.70f);
    for (int side = 0; side < 2; side++)
        for (int i = 0; i < 4; i++) {
            static const float X[4] = { 1, 0, -1, 0 }, Y[4] = { 0, 1, 0, -1 };
            g_at[CROSS[side][i]] = (place){ g_middle[side][0] + X[i] * (float)AWAY * u, g_middle[side][1] + Y[i] * (float)AWAY * u, (float)ROUND * u, (float)ROUND * u };
        }
    const float shoulder = g_middle[0][1] - (float)(AWAY + ROUND + 56) * u;
    g_at[IN_L] = (place){ left + 62 * u, shoulder, 58 * u, 25 * u };
    g_at[IN_R] = (place){ right - 62 * u, shoulder, 58 * u, 25 * u };
    g_at[IN_SELECT] = (place){ left + 46 * u, top + 24 * u, 42 * u, 19 * u };
    g_at[IN_START] = (place){ right - 46 * u, top + 24 * u, 42 * u, 19 * u };
}

static void draw_one(int b, int pressed) {
    static const int ALPHA[3] = { 90, 145, 215 };
    const place p = g_at[b];
    const int w = (int)ceilf(p.half_w * 2) + 4, h = (int)ceilf(p.half_h * 2) + 4;
    uint32_t *px = calloc((size_t)w * (size_t)h, 4);
    CGContextRef c = px ? cg_canvas(px, w, h, 1, 1) : NULL;
    if (c) {
        const int a = pressed ? 235 : ALPHA[settings_get(SET_TOUCH_ALPHA)];
        const CGFloat hw = p.half_w, hh = p.half_h, x = w / 2.0, y = h / 2.0, r = fmin(hw, hh), line = r * 0.1;
        const uint32_t ink = RGBA(255, 255, 255, a), body = pressed ? RGBA(76, 168, 62, 215) : RGBA(18, 26, 20, a * 6 / 10);
        CGPathRef out = CGPathCreateWithRoundedRect(CGRectMake(x - hw, y - hh, hw * 2, hh * 2), r, r, NULL);
        art_fill(c, out, ink);
        CGPathRelease(out);
        CGContextSetBlendMode(c, kCGBlendModeCopy);
        CGPathRef in = CGPathCreateWithRoundedRect(CGRectMake(x - hw + line, y - hh + line, (hw - line) * 2, (hh - line) * 2), r - line, r - line, NULL);
        art_fill(c, in, body);
        CGPathRelease(in);
        CGContextSetBlendMode(c, kCGBlendModeNormal);
        if (b <= IN_TRIANGLE) {
            const input_sign s = input_sign_touch((input_button)b);
            const uint32_t OWN[4] = { RGBA(255, 120, 120, a), RGBA(130, 170, 255, a), RGBA(255, 150, 215, a), RGBA(110, 230, 180, a) };    /* circle, cross, square, triangle */
            const CGFloat k = r * 0.42;
            const uint32_t colour = pressed || b <= IN_RIGHT ? ink : OWN[b - IN_CIRCLE];
            CGMutablePathRef q = CGPathCreateMutable();
            switch (s.symbol) {
            case SIGN_UP: case SIGN_DOWN: case SIGN_LEFT: case SIGN_RIGHT: {
                const CGFloat dx = s.symbol == SIGN_RIGHT ? 1 : s.symbol == SIGN_LEFT ? -1 : 0, dy = s.symbol == SIGN_DOWN ? 1 : s.symbol == SIGN_UP ? -1 : 0;
                CGPathMoveToPoint(q, NULL, x + dx * k, y + dy * k);
                CGPathAddLineToPoint(q, NULL, x - dx * k * 0.6 + dy * k, y - dy * k * 0.6 + dx * k);
                CGPathAddLineToPoint(q, NULL, x - dx * k * 0.6 - dy * k, y - dy * k * 0.6 - dx * k);
                CGPathCloseSubpath(q);
                art_fill(c, q, colour);
                break;
            }
            case SIGN_CIRCLE: CGPathAddEllipseInRect(q, NULL, CGRectMake(x - k, y - k, k * 2, k * 2)); break;
            case SIGN_SQUARE: CGPathAddRect(q, NULL, CGRectMake(x - k * 0.88, y - k * 0.88, k * 1.76, k * 1.76)); break;
            case SIGN_CROSS:
                CGPathMoveToPoint(q, NULL, x - k * 0.85, y - k * 0.85); CGPathAddLineToPoint(q, NULL, x + k * 0.85, y + k * 0.85);
                CGPathMoveToPoint(q, NULL, x + k * 0.85, y - k * 0.85); CGPathAddLineToPoint(q, NULL, x - k * 0.85, y + k * 0.85);
                break;
            default:
                CGPathMoveToPoint(q, NULL, x, y - k * 1.08); CGPathAddLineToPoint(q, NULL, x + k * 1.05, y + k * 0.75); CGPathAddLineToPoint(q, NULL, x - k * 1.05, y + k * 0.75);
                CGPathCloseSubpath(q);
            }
            if (b > IN_RIGHT) {
                cg_stroke_colour(c, colour);
                CGContextSetLineWidth(c, r * 0.15);
                CGContextSetLineCap(c, kCGLineCapRound);
                CGContextSetLineJoin(c, kCGLineJoinRound);
                CGContextAddPath(c, q);
                CGContextStrokePath(c);
            }
            CGPathRelease(q);
        } else {
            const char *name = b == IN_L ? "L" : b == IN_R ? "R" : b == IN_START ? "START" : "SELECT";
            const CGFloat size = name[1] ? r * 0.8 : r * 1.05;
            put(c, name, x, y + size * 0.36, size, ART_BOLD, ink, AT_MIDDLE, hw * 1.7);
        }
        CGContextRelease(c);
        window_overlay(OVERLAY_TOUCH + b, px, (int)p.x - w / 2, (int)p.y - h / 2, w, h);
    }
    free(px);
}

void touch_draw(SDL_Window *window, int w, int h, int covered) {
    static int shown, state[IN_COUNT], was_w, was_h;
    static unsigned settings;
    static uint32_t seen;
    const int want = !covered && settings_get(SET_TOUCH) != 2 && (settings_get(SET_TOUCH) == 1 || input_touching());
    if (covered) memset(g_finger, 0, sizeof g_finger);
    if (!want) {
        for (int b = 0; shown && b < IN_COUNT; b++) window_overlay(OVERLAY_TOUCH + b, NULL, 0, 0, 0, 0);
        shown = 0;
        g_w = w;
        g_h = h;
        return;
    }
    const uint32_t held = touch_held();
    const int all = !shown || w != was_w || h != was_h || settings != settings_changes();
    if (!all && !g_dirty && held == seen) return;
    void *pool = pool_in();
    if (all) lay_out(window, w, h);
    for (int b = 0; b < IN_COUNT; b++) {
        int pressed = 0;
        for (int i = 0; i < FINGERS; i++) pressed |= g_finger[i].used && g_finger[i].button == b;
        if (all || pressed != state[b]) draw_one(b, pressed);
        state[b] = pressed;
    }
    pool_out(pool);
    shown = 1;
    g_dirty = 0;
    was_w = w;
    was_h = h;
    seen = held;
    settings = settings_changes();
}
