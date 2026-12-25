/* What the settings menu draws with, too. y goes down, and a unit is whatever the canvas makes it. */
#ifndef MEGPOID_ART_DRAW_H
#define MEGPOID_ART_DRAW_H

#include "input.h"

#include "../port/cg.h"

typedef enum { ART_MEDIUM, ART_BOLD, ART_HEAVY } art_weight;

CTFontRef art_font(art_weight weight, CGFloat size);                       /* for cg_font_release */
/* 0xAABBGGRR. */
void art_fill(CGContextRef c, CGPathRef p, uint32_t colour);
/* The picture of a button on a device, within x0, y0, x1, y1. */
void art_button(CGContextRef c, const input_sign *s, input_kind_t device, input_button which, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1);

#endif
