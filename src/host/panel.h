/* What the settings menu and the dialogs draw with, on a cg_canvas. */
#ifndef MEGPOID_PANEL_H
#define MEGPOID_PANEL_H

#include "art_draw.h"

#define RGBA(r, g, b, a) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))
static const uint32_t PAPER = RGBA(250, 252, 246, 248), INK = RGBA(48, 58, 50, 255), SOFT = RGBA(108, 122, 110, 255), GREEN = RGBA(76, 168, 62, 255),
                      LIME = RGBA(196, 226, 92, 255), PALE_GREEN = RGBA(226, 240, 208, 255), ORANGE = RGBA(242, 124, 30, 255), WHITE = RGBA(255, 255, 255, 255),
                      LINE = RGBA(212, 222, 204, 255);

typedef enum { AT_LEFT, AT_MIDDLE, AT_RIGHT } align;

/* One line of UTF-8, no wider than `most` if that is given. Gives back its width. */
CGFloat put(CGContextRef c, const char *s, CGFloat x, CGFloat base, CGFloat size, art_weight weight, uint32_t colour, align how, CGFloat most);
/* Breaks a text in lines no wider than `most`, `limit` of them at most. Gives back how many. */
int  put_lines(CGContextRef c, const char *s, CGFloat x, CGFloat base, CGFloat size, uint32_t colour, CGFloat most, int limit);
void box(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h, CGFloat r, uint32_t colour);

#endif
