/* The PSP's buttons on a touchscreen: a cluster under each thumb. Seen once the screen is touched, and gone while a
 * controller or keyboard is used. Main thread. */
#ifndef MEGPOID_TOUCH_H
#define MEGPOID_TOUCH_H

#include <stdint.h>

union SDL_Event;
struct SDL_Window;
/* Whether the finger is on one of the buttons, or was. `covered` is whether a menu or the like is over the game. */
int  touch_event(const union SDL_Event *e, int covered);
/* What fingers hold, as SceCtrlData has it. */
uint32_t touch_held(void);
void touch_draw(struct SDL_Window *window, int w, int h, int covered);

#endif
