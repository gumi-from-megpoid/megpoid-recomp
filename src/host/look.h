/* The look of the game's own menus, for the pages that this program adds to them: an orange bar with the title and
 * the buttons' hints, panels the background shows through, lime names that turn green, and slanted buttons. In
 * units of 1/544 of the height of the PSP's screen; a page is 960 of them wide, or more. */
#ifndef MEGPOID_LOOK_H
#define MEGPOID_LOOK_H

#include "panel.h"

typedef struct { const char *en, *ja; } both;
const char *look_say(both b);

static const uint32_t LOOK_BAR = RGBA(246, 158, 0, 255), LOOK_TAB = RGBA(236, 120, 0, 255), LOOK_PANEL = RGBA(236, 118, 6, 222), LOOK_BOX = RGBA(246, 158, 0, 255),
                      LOOK_LIME = RGBA(168, 210, 24, 255), LOOK_GREEN = RGBA(38, 164, 22, 255), LOOK_YELLOW = RGBA(255, 226, 60, 255), LOOK_BLACK = RGBA(35, 24, 21, 255),
                      LOOK_BUTTON = RGBA(240, 124, 30, 255), LOOK_GREY = RGBA(98, 92, 86, 255), LOOK_PALE = RGBA(255, 240, 214, 255), LOOK_SHADE = RGBA(120, 52, 0, 120);
enum { LOOK_BAR_H = 48 };

/* What a page is drawn on: the place of the game's picture on a window of w by h pixels. */
typedef struct { double unit; int x, y, pw, ph, w, h; } look_page;       /* pixels, and then units */
look_page look_whole(int w, int h);
/* A canvas for w by h units, with y down, and its way to the window. NULL if there is no memory. */
typedef struct { uint32_t *px; CGContextRef c; int pw, ph; } look_canvas;
int  look_begin(look_canvas *k, double unit, int w, int h);
void look_end(look_canvas *k, int slot, int x, int y);

/* The bar, `w` wide, with hints from the right: the last one has a `b` of IN_COUNT. */
typedef struct { input_button b, also; both does; } look_hint;           /* `also` is a second button, or IN_COUNT */
void look_bar(CGContextRef c, int w, const char *title, const look_hint *hints);
/* A button as the device in use has it, `h` high, and how wide it came out. */
CGFloat look_sign(CGContextRef c, input_button b, CGFloat x, CGFloat y, CGFloat h);
void look_panel(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h);
void look_box(CGContextRef c, CGFloat w, CGFloat h);                      /* a question's */
void look_line(CGContextRef c, CGFloat x, CGFloat y, CGFloat w);
void look_name(CGContextRef c, const char *s, CGFloat x, CGFloat y, CGFloat w, CGFloat h, int here);
void look_value(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h);     /* the yellow frame around one */
void look_button(CGContextRef c, const char *s, CGFloat x, CGFloat y, CGFloat w, CGFloat h, int here);
void look_arrow(CGContextRef c, CGFloat x, CGFloat y, int right, uint32_t colour);
/* The dark panel of lamps that is behind the game's own co-op. */
void look_lamps(CGContextRef c, int w, int h, uint32_t lit);

#endif
