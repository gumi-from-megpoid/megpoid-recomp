/* The settings menu over the game, short notices, and the frame counter. On the main thread. */
#ifndef MEGPOID_MENU_H
#define MEGPOID_MENU_H

#include <stdint.h>

int  menu_is_open(void);
void menu_toggle(void);
/* Once for every look at the buttons: what is held (SceCtrlData), for moving about in it. */
void menu_step(uint32_t held);
/* The mouse, in pixels of the window. */
void menu_mouse(float x, float y, int pressed);
void menu_wheel(float up);
/* A line at the foot of the window for a few seconds, in the language of the game. */
void menu_notice(const char *english, const char *japanese);
/* Draws what has changed for a window of w by h pixels: see show in window.h. */
void menu_draw(int w, int h);
/* The player chose to quit. */
int  menu_quit(void);

#endif
