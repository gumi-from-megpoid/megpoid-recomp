/* How many pictures a second there are, and when the game makes its own.
 *
 * The game waits for the display between two frames. Its display is made up, and runs in step with the real one: a
 * frame is finished shortly before a picture is due, and every picture has one. Where the pictures are not a whole
 * number to a game frame (144 a second, say), it runs by itself, and the pictures are made in between. */
#ifndef MEGPOID_PACE_H
#define MEGPOID_PACE_H

/* The choices of SET_FPS. */
enum { RATE_30, RATE_60, RATE_90, RATE_120, RATE_144, RATE_165, RATE_240, RATE_DISPLAY, RATES };
int    pace_offered(int rate);          /* whether the display can show it evenly; 30, 60 and its own always */

/* The display's refresh rate, now and then. Main thread. */
void   pace_display(double hz);
/* Pictures a second that are wanted: never more than the display has. */
double pace_rate(void);
/* Refreshes to a picture, or 0 if it does not come out even. */
int    pace_every(void);
/* Whether pictures in between the game's own frames are wanted. */
int    pace_between(void);
/* For graphics interfaces that show a picture at the next refresh: waits until it is time to draw the one after that
 * seen at `last`, the display having one each `period` seconds. */
void   pace_hold(double last, double period, int synced);

/* The renderer's thread, as it begins a picture that is `synced` to the display. */
void   pace_picture(double now, int synced);

/* The game's threads: until the next refresh of its display. */
void   pace_wait(void);
/* Its main loop, before it waits for the refresh its frame is shown at. */
void   pace_frame(void);
double pace_refresh(void);              /* seconds between two of them */

#endif
