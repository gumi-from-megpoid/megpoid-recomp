/* The window, its events and what is shown in it, through SDL3. Everything here must be called from
 * the process's main thread, as macOS requires. */
#ifndef MEGPOID_WINDOW_H
#define MEGPOID_WINDOW_H

#include <stdint.h>

/* Opens it for the graphics hardware (gpu.h), or for the software renderer if that cannot be had or `software` is set.
 * Returns 1 for the hardware, 0 for software, -1 for no window. */
int  window_open(const char *title, int scale, int software);
/* Handles events, hands the buttons to the game and shows what is new. Returns 0 once the player has
 * closed the window. */
int  window_step(uint32_t scripted_buttons);
/* The same as render_overlay, whichever renderer it is. */
void window_overlay(int slot, const uint32_t *px, int x, int y, int w, int h);
/* Shows a folder to the player. */
void window_open_folder(const char *path);
/* "Metal, Apple M1 Max", and the display's refresh rate. */
const char *window_renderer(void);
float window_refresh(void);
/* All of the display it is on, in pixels. */
void window_screen(int *w, int *h);
/* How many times the window has gone out of sight, behind others or put away, and whether it is now. From any thread. */
unsigned window_lost(int *now);
/* The setup (src/setup/page.h), until the player is done with it. 0 if the window was closed instead. */
int  window_setup(void);
/* Returns once the program is in sight, on systems that hide it whole: phones. */
void window_wait_shown(void);

#endif
