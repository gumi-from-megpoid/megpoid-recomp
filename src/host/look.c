#include "look.h"
#include "settings.h"
#include "text.h"
#include "window.h"

#include <stdlib.h>
#include <string.h>

const char *look_say(both b) { return text_english() ? b.en : b.ja; }

look_page look_whole(int w, int h) {
    look_page p = { .pw = w, .ph = h };
    const int aspect = settings_get(SET_ASPECT);
    if (aspect == 0) {
        p.pw = (int)fmin(w, (double)h * 960 / 544);
        p.ph = (int)fmin(h, (double)w * 544 / 960);
    } else if (aspect == 2) {
        p.pw = (int)fmin(w, (double)h * 4.0 / 3.0);
        p.ph = (int)fmin(h, (double)w * 3.0 / 4.0);
    }
    p.x = (w - p.pw) / 2;
    p.y = (h - p.ph) / 2;
    p.unit = fmin(p.pw / 960.0, p.ph / 544.0);
    p.w = (int)ceil(p.pw / p.unit - 0.01);
    p.h = (int)ceil(p.ph / p.unit - 0.01);
    return p;
}

int look_begin(look_canvas *k, double unit, int w, int h) {
    k->pw = (int)(w * unit);
    k->ph = (int)(h * unit);
    k->px = calloc((size_t)k->pw * (size_t)k->ph, 4);
    k->c = k->px ? cg_canvas(k->px, w, h, unit, 1) : NULL;
    if (!k->c) { free(k->px); k->px = NULL; return 0; }
    return 1;
}

void look_end(look_canvas *k, int slot, int x, int y) {
    CGContextRelease(k->c);
    window_overlay(slot, k->px, x, y, k->pw, k->ph);
    free(k->px);
    k->px = NULL;
}

/* ---- parts ----------------------------------------------------------------- */

static void shape(CGContextRef c, const CGFloat (*at)[2], int n, uint32_t colour) {
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathMoveToPoint(p, NULL, at[0][0], at[0][1]);
    for (int i = 1; i < n; i++) CGPathAddLineToPoint(p, NULL, at[i][0], at[i][1]);
    CGPathCloseSubpath(p);
    art_fill(c, p, colour);
    CGPathRelease(p);
}

static CGFloat width_of(const char *s, CGFloat size, art_weight weight) {
    CTFontRef font = art_font(weight, size);
    CGFloat w;
    CGPathRelease(cg_outline(s, font, &w));
    cg_font_release(font);
    return w;
}

static CGFloat sign_width(input_button b, const input_sign *s, CGFloat h) {
    return b == IN_L || b == IN_R || b == IN_START || b == IN_SELECT || (s->symbol == SIGN_TEXT && strlen(s->text) > 2) ? h * 1.55 : h;
}
CGFloat look_sign(CGContextRef c, input_button b, CGFloat x, CGFloat y, CGFloat h) {
    const input_sign s = input_sign_of(b);
    const CGFloat w = sign_width(b, &s, h);
    art_button(c, &s, input_kind(), b, x, y, x + w, y + h);
    return w;
}

void look_bar(CGContextRef c, int w, const char *title, const look_hint *hints) {
    enum { SIGN_H = 26, TEXT = 18 };
    CGFloat all = 0;
    for (const look_hint *h = hints; h->b != IN_COUNT; h++) {
        input_sign s = input_sign_of(h->b);
        all += sign_width(h->b, &s, SIGN_H) + 7 + width_of(look_say(h->does), TEXT, ART_BOLD) + 18;
        if (h->also != IN_COUNT) { s = input_sign_of(h->also); all += sign_width(h->also, &s, SIGN_H) + 3; }
    }
    const CGFloat tab = all > 0 ? w - all - 22 : w;
    box(c, 0, 0, w, LOOK_BAR_H, 0, LOOK_BAR);
    box(c, 0, LOOK_BAR_H - 5, w, 5, 0, RGBA(255, 190, 96, 90));
    if (all > 0) {
        box(c, tab, 0, w - tab + 40, LOOK_BAR_H, 22, LOOK_TAB);
        box(c, tab + 24, 0, w - tab, LOOK_BAR_H, 0, LOOK_TAB);
    }
    const CGFloat wide = width_of(title, 25, ART_BOLD), middle = fmin(w / 2.0 - 20, tab - 24 - wide / 2);
    put(c, title, fmax(middle, 20 + fmin(wide, tab - 48) / 2), 32, 25, ART_BOLD, WHITE, AT_MIDDLE, tab - 48);
    CGFloat x = tab + 22;
    for (const look_hint *h = hints; h->b != IN_COUNT; h++) {
        x += look_sign(c, h->b, x, 11, SIGN_H);
        if (h->also != IN_COUNT) x += 3 + look_sign(c, h->also, x + 3, 11, SIGN_H);
        x += 7;
        x += put(c, look_say(h->does), x, 31, TEXT, ART_BOLD, WHITE, AT_LEFT, 0) + 18;
    }
}

void look_panel(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h) { box(c, x, y, w, h, 14, LOOK_PANEL); }

void look_box(CGContextRef c, CGFloat w, CGFloat h) {
    CGContextSaveGState(c);
    CGPathRef all = CGPathCreateWithRoundedRect(CGRectMake(0, 0, w, h), 18, 18, NULL);
    art_fill(c, all, LOOK_BOX);
    CGContextAddPath(c, all);
    CGContextClip(c);
    CGPathRelease(all);
    const uint32_t foot[2] = { RGBA(240, 138, 44, 255), RGBA(246, 176, 96, 255) };
    CGContextClipToRect(c, CGRectMake(0, h - 20, w, 20));
    cg_line_gradient(c, foot, 2, CGPointMake(0, h - 20), CGPointMake(0, h));
    CGContextRestoreGState(c);
}

void look_line(CGContextRef c, CGFloat x, CGFloat y, CGFloat w) { box(c, x, y, w, 1.6, 0, LOOK_YELLOW); }

void look_name(CGContextRef c, const char *s, CGFloat x, CGFloat y, CGFloat w, CGFloat h, int here) {
    box(c, x, y, w, h, h / 2, here ? LOOK_GREEN : LOOK_LIME);
    const CGFloat size = fmin(18, h * 0.68);
    put(c, s, x + w / 2, y + h / 2 + size * 0.36, size, ART_BOLD, here ? RGBA(255, 246, 120, 255) : WHITE, AT_MIDDLE, w - 24);
}

void look_value(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
    CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), 6, 6, NULL);
    CGContextAddPath(c, p);
    cg_stroke_colour(c, LOOK_YELLOW);
    CGContextSetLineWidth(c, 1.8);
    CGContextStrokePath(c);
    CGPathRelease(p);
}

void look_button(CGContextRef c, const char *s, CGFloat x, CGFloat y, CGFloat w, CGFloat h, int here) {
    const CGFloat cut = h * 0.17, down = 5;
    const CGFloat face[][2] = { { x + cut, y }, { x + w, y }, { x + w, y + h }, { x, y + h }, { x, y + cut } };
    CGFloat under[5][2];
    for (int i = 0; i < 5; i++) { under[i][0] = face[i][0] + down; under[i][1] = face[i][1] + down; }
    shape(c, (const CGFloat (*)[2])under, 5, here ? LOOK_BLACK : LOOK_BUTTON);
    shape(c, face, 5, here ? LOOK_BUTTON : LOOK_BLACK);
    const CGFloat size = fmin(24, h * 0.46);
    put(c, s, x + w / 2, y + h / 2 + size * 0.36, size, ART_BOLD, here ? WHITE : LOOK_BUTTON, AT_MIDDLE, w - 20);
}

void look_arrow(CGContextRef c, CGFloat x, CGFloat y, int right, uint32_t colour) {
    const CGFloat d = right ? 5 : -5, at[][2] = { { x - d, y - 7 }, { x + d, y }, { x - d, y + 7 } };
    shape(c, at, 3, colour);
}

void look_lamps(CGContextRef c, int w, int h, uint32_t lit) {
    enum { APART = 16, GROUP = 128 };
    box(c, 0, 0, w, h, 0, LOOK_BLACK);
    CGMutablePathRef dim = CGPathCreateMutable(), on = CGPathCreateMutable();
    for (int y = 8; y < h + 8; y += APART)
        for (int x = 0; x < w + 8; x += APART) {
            const int column = x % GROUP / APART, row = y % GROUP / APART;
            if (column && (column == 4 || row == 0)) continue;
            CGPathAddEllipseInRect(column ? dim : on, NULL, CGRectMake(x + 1.5, y - 6.5, 13, 13));
        }
    art_fill(c, dim, RGBA(105, 83, 80, 255));
    art_fill(c, on, lit);
    CGPathRelease(dim);
    CGPathRelease(on);
}
