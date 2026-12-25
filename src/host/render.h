/* The renderer. The GE's thread records what the game draws, a frame at a time; a thread of
 * the renderer's own draws the newest frames, at the display's pace and the window's size. */
#ifndef MEGPOID_RENDER_H
#define MEGPOID_RENDER_H

#include "input.h"

#include <stdint.h>

struct SDL_Window;
/* What the window must be made with. */
uint64_t render_window_flags(void);
/* On the main thread: draws on this window, or on nothing at all if `hidden`, w by h pixels. 0 if it worked. */
int  render_open(struct SDL_Window *window, int hidden, int w, int h);
/* The window's size in pixels has changed. Main thread. */
void render_resized(int w, int h);

/* A picture over the game's: premultiplied 0xAARRGGBB, at x, y of the window's pixels, for the caller
 * to free. NULL takes it away. A higher slot covers a lower one. Main thread. */
enum { OVERLAY_TAG, OVERLAY_CAPTION = OVERLAY_TAG + 4, OVERLAY_TOUCH, OVERLAY_FPS = OVERLAY_TOUCH + IN_COUNT, OVERLAY_LOBBY, OVERLAY_RANKS, OVERLAY_MENU, OVERLAY_ROOM,
       OVERLAY_DIALOG, OVERLAY_NOTE, OVERLAYS };
/* Under all of these are the notes of other players: bars.h. */
void render_overlay(int slot, const uint32_t *px, int x, int y, int w, int h);

/* The newest finished frame as the player sees it, 0xAABBGGRR, rows top first, for the caller to
 * free. NULL if there is none. */
uint32_t *render_read(int *w, int *h);

/* Frames drawn in the last second, and how many of them the game made. */
void render_rate(float *drawn, float *made);
/* The graphics settings a picture depends on, as settings.h has them. */
typedef struct { int resolution, supersample, msaa, filter; } render_look;
/* Draws the game's newest frames for a window of w by h pixels, unseen, over and over for so many seconds: what one takes,
 * from the call until it is finished. 0 if it cannot be drawn so. */
int  render_measure(const render_look *look, int w, int h, double seconds, double *typical, double *worst);
/* How many pictures were not there when the display wanted them, since the last call, if it wants one each `period` seconds. */
unsigned render_missed(double period);
/* Whether the graphics hardware draws. */
int  render_ready(void);
/* What draws: "Metal, Apple M1 Max". */
const char *render_device(void);

#endif
