/* The Metal renderer. The GE's thread records what the game draws, a frame at a time; a thread of
 * the renderer's own draws the newest frames, at the display's pace and the window's size. */
#ifndef MEGPOID_RENDER_H
#define MEGPOID_RENDER_H

#include <stdint.h>

/* On the main thread: draws on this CAMetalLayer, or on nothing at all if `hidden`, w by h pixels.
 * 0 if it worked. */
int  render_open(void *layer, int hidden, int w, int h);
/* The layer's size in pixels has changed. Main thread. */
void render_resized(int w, int h);

/* A picture over the game's: premultiplied 0xAARRGGBB, at x, y of the window's pixels, for the caller
 * to free. NULL takes it away. A higher slot covers a lower one. Main thread. */
enum { OVERLAY_FPS, OVERLAY_NOTE, OVERLAY_MENU, OVERLAYS };
void render_overlay(int slot, const uint32_t *px, int x, int y, int w, int h);

/* The newest finished frame as the player sees it, 0xAABBGGRR, rows top first, for the caller to
 * free. NULL if there is none. */
uint32_t *render_read(int *w, int *h);

/* Frames drawn in the last second, and how many of them the game made. */
void render_rate(float *drawn, float *made);
/* What draws: "Apple M1 Max". */
const char *render_device(void);

#endif
