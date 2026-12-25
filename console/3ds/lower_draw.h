/* Drawing on the 3DS's lower screen, by the processor: the picture is kept, and only parts of it are drawn again. The
 * screen's memory has it on its side, by columns from below, and so has the canvas here. */
#ifndef MEGPOID_LOWER_DRAW_H
#define MEGPOID_LOWER_DRAW_H
#include <stdint.h>

enum { LOWER_W = 320, LOWER_H = 240 };

/* What console/tools/lower_art.c made: coverage only. */
typedef struct { uint16_t code; int8_t x, y; uint8_t w, h; uint16_t advance; uint32_t at; } art_glyph;     /* advance in 1/8 pixels */
typedef struct { const art_glyph *glyph; int count, size; } art_font;
typedef struct { const char *name; uint8_t w, h; uint32_t at; } art_shape;
extern const art_font ART_FONT[4];
extern const art_shape ART_SHAPE[];
typedef struct { uint16_t w, h; uint32_t at; } art_picture;
extern const art_picture ART_LOGO[2];                   /* the game's logo, large and small */
extern const uint8_t ART_PIXELS[];
enum { SMALL, MIDDLE, LARGE, DIGITS };
enum { S_CIRCLE, S_CROSS, S_SQUARE, S_TRIANGLE, S_RIGHT, S_DOWN, S_LEFT, S_UP, S_SIGNS };
enum { SHAPE_WIDE = 0, SHAPE_BIG = 3,                  /* the heart buttons, and their two smaller insides */
       SHAPE_14 = 6, SHAPE_22 = SHAPE_14 + S_SIGNS, SHAPE_52 = SHAPE_22 + S_SIGNS,
       SHAPE_POINT = SHAPE_52 + S_SIGNS,               /* to the right, down, left, up */
       SHAPE_STAR = SHAPE_POINT + 4, SHAPE_STAR_BIG, SHAPE_NOTE, SHAPE_NOTE_BIG, SHAPE_LOCK, SHAPE_LOCK_BIG, SHAPE_HEART, SHAPE_HEART_BIG, SHAPE_SPARKLE };

typedef struct { int x, y, w, h; } area;
extern uint8_t draw_canvas[LOWER_W * LOWER_H * 3];      /* blue, green, red */
extern area draw_clip;                                  /* nothing is drawn outside */

/* Colours are 0xRRGGBB, `a` is 0 to 256. */
void draw_box(int x, int y, int w, int h, uint32_t c, int a);
void draw_round(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom, int a);
void draw_dot(int x, int y, int d, uint32_t c, int a);  /* a round one, d wide */
void draw_slant(int x, int y, int w, int h, int lean, uint32_t c, int a);      /* its left side leans, as the game's plates do */
void draw_shape(int shape, int x, int y, uint32_t c, int a);
void draw_shape_middle(int shape, int x, int y, uint32_t c, int a);
void draw_logo(int small, int x, int y);
int  text_width(int font, const char *s);
enum { AT_LEFT, AT_MIDDLE, AT_RIGHT };
/* y is the top of the line. If it is wider than `most`, it ends in dots. */
void draw_text(int font, const char *s, int x, int y, int most, int side, uint32_t c);
/* The same with a rim around the letters, as the game's headings have. */
void draw_rimmed(int font, const char *s, int x, int y, int most, int side, uint32_t c, uint32_t rim);
uint32_t draw_mix(uint32_t a, uint32_t b, int part);    /* part 0 to 256: how much of b */
/* From Shift JIS; what no font here has is left out. */
void text_from_sjis(const char *from, char *to, int size);
#endif
