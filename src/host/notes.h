/* Where the icons of the rhythm game are. The game places them by a clock that stands still in one frame and goes
 * two steps in the next, as the thread that reads the buttons sets it whenever that has its turn. Here the same
 * clock is evened out, and the renderer puts every icon where it is at the moment a picture is seen: the same way
 * at every frame rate, and always as far behind the music. What counts as a hit is not touched. */
#ifndef MEGPOID_NOTES_H
#define MEGPOID_NOTES_H

/* Hooks of the game's thread, see tools/fix_generated.py: the icons are about to be placed; one is; the bar of one
 * to be held; the line between two of the same moment. All give back 0. */
int notes_on_layout(void);
int notes_on_place(void);
int notes_on_tail(void);
int notes_on_line(void);

/* What a flat piece of the picture has to do with them. `left` and `right` are whether these edges go with the
 * music, `tick` is the time it was placed for, and `per_tick` how far it goes, in pixels of the PSP's. */
typedef struct { int left, right; float tick, per_tick; } notes_piece;
/* The GE's thread: 1 if the piece from x0, y0 to x1, y1 is one of theirs. */
int notes_is_icon(float w, float h);     /* by its size */
int notes_find(float x0, float y0, float x1, float y1, notes_piece *out);

/* The song's time, as the charts count it, that belongs on the screen at `when`; 0 if no song plays. Any thread. */
int notes_tick(double when, float *tick);
int notes_on(void);     /* whether there is such a time */

#endif
