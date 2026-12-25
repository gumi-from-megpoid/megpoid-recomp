/* English in place of the game's Japanese, switched while it runs. */
#ifndef MEGPOID_TEXT_H
#define MEGPOID_TEXT_H

#include <stdint.h>

/* After the settings: MEGPOID_LANG=en or ja chooses the language. */
void text_start(void);
/* From any thread. The game redraws what is on screen at its next frame. */
void text_switch(void);
int  text_english(void);

/* A string of the game's in UTF-8, by its translation if it has one. */
void text_translated(char *s, int size);

/* The key of a string or picture: 64-bit FNV-1a. */
uint64_t text_hash(const void *p, uint32_t n);

/* A box of text, in the pixels of its picture. */
enum { TEXT_RUNS = 16, TEXT_LETTERS = 128 };
enum { LEFT, CENTRE, RIGHT };
typedef struct {
    char text[TEXT_LETTERS * 2 + 1];   /* Shift-JIS */
    float x, y, width;                 /* its left and top, and how wide the game made it */
    int place, colour, english;        /* colour: which of the 16 */
    int letters;
    float pen[TEXT_LETTERS];           /* the middle of each letter, from x */
} text_run;
typedef struct {
    int w, h, count;
    int cap_top, baseline;             /* rows of a capital, from a run's top */
    text_run run[TEXT_RUNS];
} text_box;
/* From any thread: the box whose texture's pixels are at `data`, for the caller to free, or NULL. */
text_box *text_box_at(uint32_t data);

/* From the game's own thread, once a frame. */
void text_frame(void);

/* Called by the game's code on entry to its text routines: see tools/fix_generated.py. Nonzero
 * means the call is dealt with, and the game's own version is not run. */
int text_on_print(void);      /* (text box, x, y, colour, string) */
int text_on_measure(void);    /* (text box, string) */
int text_on_clear(void);      /* (text box, transparent) */
int text_on_destroy(void);    /* (text box) */
int text_on_pictured(void);   /* (?, text with pictures in it, ...) */
int text_on_upload(void);     /* (text box) */

#endif
