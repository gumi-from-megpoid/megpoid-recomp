/* The page of the settings, which the main menu leads to (home.c), short notices, and the frame counter. On the main
 * thread, unless said otherwise. */
#ifndef MEGPOID_MENU_H
#define MEGPOID_MENU_H

#include <stdint.h>

/* From any thread. */
int  menu_is_open(void);
void menu_open(void);
/* Once for every look at the buttons: what is held (SceCtrlData), for moving about in it; ~0 if that is for others. */
void menu_step(uint32_t held);
/* The mouse, in pixels of the window. */
void menu_mouse(float x, float y, int pressed);
void menu_wheel(float up);
/* A line at the foot of the window for a few seconds, in the language of the game. */
void menu_notice(const char *english, const char *japanese);
/* Draws what has changed for a window of w by h pixels: see show in window.h. */
void menu_draw(int w, int h);
/* The player chose to quit; MENU_SETUP if that is for the setup. */
enum { MENU_SETUP = 2 };
int  menu_quit(void);

#endif
