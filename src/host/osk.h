/* The PSP's on-screen keyboard: a prompt of the system's over the window, so that Japanese and every other
 * way of typing work as they do elsewhere. */
#ifndef MEGPOID_OSK_H
#define MEGPOID_OSK_H

#include <stdint.h>

/* Before the game starts: psprecomp asks here for a text. The game's thread waits for it. */
void osk_start(void);
/* Main thread, once for every look at the buttons: opens the prompt that was asked for. `window` is its
 * NSWindow, or NULL if hidden; `pad` is what is held on controllers, to confirm or go back with. */
void osk_step(void *window, uint32_t pad);
/* The prompt is up, and has the keyboard. Main thread. */
int  osk_is_open(void);

/* The game's code calls this on entry to the routine that sees whether its keyboard has closed: see
 * tools/fix_generated.py. */
int  osk_on_poll(void);

/* A text the game did not ask for: the prompt opens, and is answered some time later. From any thread. */
void osk_prompt(const char *title, const char *hint, int limit);
/* 1 when it was, with what was entered; 0 if the player backed out; -1 until then. */
int  osk_prompted(char *out, int size);
/* The same for a text of any letters the game has, UTF-8, which begins as `now` and may be left empty. */
void osk_prompt_text(const char *title, const char *hint, const char *now, int limit);
int  osk_prompted_text(char *out, int size);

/* What the game can take of a text (osk_text.c): letters Shift-JIS has, as many as fit in `limit` UTF-16
 * units, on one line. `out` holds limit + 1. Gives back the length. */
int  osk_fit(const uint16_t *in, int n, int limit, uint16_t *out);
/* The game's own text, Shift-JIS, to UTF-16. Gives back the length. */
int  osk_from_game(const char *sjis, int limit, uint16_t *out);

#endif
