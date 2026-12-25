/* The page of the setup: the player chooses the image of their disc, and the game is made of it. Later it does that
 * again, or makes the versions for consoles. Main thread. */
#ifndef MEGPOID_SETUP_PAGE_H
#define MEGPOID_SETUP_PAGE_H

#include <stdint.h>

/* Before the game starts. */
void setup_open(void);
int  setup_is_open(void);
int  setup_quit(void);                          /* the player closed the program */
void setup_step(uint32_t held, void *window);   /* `window` is SDL's */
void setup_mouse(float x, float y, int pressed);
/* Whether the event is for it: a file that was dropped on the window. */
union SDL_Event;
int  setup_event(const union SDL_Event *e);
void setup_draw(int w, int h);

/* iOS, where SDL has no way to choose a file: src/setup/pick_ios.m. Gives the path to `chosen`, on the main thread; NULL if none
 * was. The file can be read until pick_done. */
void pick_file(void *window, void (*chosen)(const char *path));
void pick_done(void);

#endif
