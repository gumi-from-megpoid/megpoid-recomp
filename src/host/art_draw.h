/* What the settings menu draws with, too. y goes down, and a unit is whatever the canvas makes it. */
#ifndef MEGPOID_ART_DRAW_H
#define MEGPOID_ART_DRAW_H

#include "input.h"

#include <CoreText/CoreText.h>

typedef enum { ART_MEDIUM, ART_BOLD, ART_HEAVY } art_weight;

/* w by h units of `k` pixels, over `px`: RGBA in this order, or BGRA; colours times their alpha. */
CGContextRef art_canvas(uint32_t *px, int w, int h, double k, int bgra);
CTFontRef art_font(art_weight weight, CGFloat size);                       /* to be released */
/* The outlines of a line of text, its left end and baseline at the origin. To be released. */
CGPathRef art_outline(CFStringRef s, CTFontRef font, CGFloat *width);
/* 0xAABBGGRR. */
void art_fill(CGContextRef c, CGPathRef p, uint32_t colour);
/* The picture of a button on a device, within x0, y0, x1, y1. */
void art_button(CGContextRef c, const input_sign *s, input_kind_t device, input_button which, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1);

#endif
