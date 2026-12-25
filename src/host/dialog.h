/* Questions and messages over the game, where the PSP's system had screens of its own. */
#ifndef MEGPOID_DIALOG_H
#define MEGPOID_DIALOG_H

#include <stdint.h>

enum { DIALOG_CHOICES = 3 };
enum { DIALOG_BACK = -1, DIALOG_WAITING = -2 };

typedef struct {
    char title[96], text[512];              /* UTF-8; the text may have lines of its own */
    char choice[DIALOG_CHOICES][48];        /* the first ones up to an empty one */
    int first;                              /* the choice to begin on */
} dialog;

/* Shows it, instead of another there may be. The game gets no buttons while it is open. From any thread. */
void dialog_open(const dialog *d);
/* What was chosen, once: DIALOG_BACK if the player backed out, DIALOG_WAITING until then. */
int  dialog_answer(void);
void dialog_close(void);
/* All of that, on a thread of the game's, which waits. */
int  dialog_ask(const dialog *d);
/* A message with a button to close it. */
void dialog_tell(const char *title, const char *text);

/* A line at the foot of the window while nothing is open, "" for none; and whether the player has
 * pressed Triangle since the last look, which is what it is to invite to. From any thread. */
void dialog_line(const char *text);
int  dialog_line_pressed(void);

/* Onto the clipboard. From any thread. */
void dialog_copy(const char *text);

/* Main thread. */
int  dialog_is_open(void);
void dialog_step(uint32_t held);
void dialog_mouse(float x, float y, int pressed);
void dialog_draw(int w, int h);

#endif
