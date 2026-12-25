/* Finds the finest graphics settings with which this device never misses a frame at the display's own rate: a song
 * plays by itself while each step up is timed, and the one chosen has to hold on the screen itself. */
#ifndef MEGPOID_BENCH_H
#define MEGPOID_BENCH_H

/* Main thread. 0 if it cannot be done now. It ends in the settings. */
int  bench_start(void);
/* The same from any thread, but it ends in the main menu. */
void bench_ask(void);
/* Main thread, all the time: begins what was asked for. */
void bench_step_main(void);
/* Until the player is back at the main menu. Any thread. */
int  bench_running(void);
/* The game's thread, once in a frame. */
void bench_frame(void);

/* What is tried, from the plainest to the finest, on a screen of w by h pixels: gives back how many there are, at
 * most BENCH_STEPS. `samples` is how many a picture has, a thousand thousand of them at a time. */
enum { BENCH_STEPS = 16 };
typedef struct { int resolution, supersample, msaa, filter; double samples; } bench_step;
int  bench_steps(int w, int h, bench_step out[BENCH_STEPS]);
/* Whether frames that took this long, usually and at worst, leave enough room in one period. */
int  bench_fits(double typical, double worst, double period);

#endif
