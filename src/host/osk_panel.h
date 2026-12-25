/* What osk_panel.c wants of the window. Main thread. */
#ifndef MEGPOID_OSK_PANEL_H
#define MEGPOID_OSK_PANEL_H

union SDL_Event;
/* Whether the event is the prompt's, and nobody else's. */
int  osk_event(const union SDL_Event *e);
int  osk_mouse(float x, float y, int pressed);
void osk_draw(int w, int h);

#endif
