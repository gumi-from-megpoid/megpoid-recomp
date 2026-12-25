#include "pace.h"
#include "settings.h"
#include "../port/port.h"

#include <psprecomp/hle.h>

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>

#define PSP_REFRESH (1.001 / 60)
#define LEAD  0.3           /* of a refresh, that the game's frame is ready before the picture is drawn */
#define NUDGE 0.0001        /* seconds that the game's display is moved at most by one picture */
#define SAME  0.02          /* of a refresh: a thread that wakes so much too early has still waited for it */

static const int RATE[RATES] = { 30, 60, 90, 120, 144, 165, 240, 0 };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static double g_hz = 60;
static double g_origin, g_period = PSP_REFRESH;      /* of the game's display: refresh n is at g_origin + n * g_period */

static double display(void) {
    pthread_mutex_lock(&g_lock);
    const double hz = g_hz;
    pthread_mutex_unlock(&g_lock);
    return hz;
}

/* 59.94 Hz counts as 60. */
static int even(double hz, int rate) {
    const double n = round(hz / rate);
    return n >= 1 && fabs(hz / n - rate) < rate * 0.01 ? (int)n : 0;
}

int pace_offered(int rate) { return rate == RATE_30 || rate == RATE_60 || rate == RATE_DISPLAY || even(display(), RATE[rate]); }

void pace_display(double hz) {
    static const char *test;
    if (!test && !(test = getenv("MEGPOID_HZ"))) test = "";
    if (*test) hz = atof(test);
    pthread_mutex_lock(&g_lock);
    g_hz = hz > 20 ? hz : 60;
    pthread_mutex_unlock(&g_lock);
}

double pace_rate(void) {
    const int want = RATE[settings_get(SET_FPS)];
    const double hz = display();
    return !want || want > hz * 0.99 ? hz : want;
}

int pace_every(void) {
    const int want = RATE[settings_get(SET_FPS)];
    const double hz = display();
    return !want || want > hz * 0.99 ? 1 : even(hz, want);
}

int pace_between(void) { return pace_rate() > 66 && settings_get(SET_SMOOTH); }

void pace_hold(double last, double period, int synced) {
    static double next;
    const double now = now_seconds();
    const int every = pace_every();
    if (synced && every == 1) return;
    if (synced && every) { sleep_seconds(fmin(0.1, last + (every - 0.9) * period - now)); return; }
    /* Uneven at best: by the clock. */
    if (next < now - 0.1 || next > now + 0.1) next = now;
    sleep_seconds(next - now - (synced ? 0.002 : 0));
    next += 1 / pace_rate();
}

void pace_picture(double now, int synced) {
    const double picture = 1 / pace_rate();
    pthread_mutex_lock(&g_lock);
    /* So many pictures to a refresh of the game's, or two of those to a picture. */
    const double n = picture > 1 / 50.0 ? 0.5 : round(PSP_REFRESH / picture), period = n * picture;
    const int step = synced && fabs(period / PSP_REFRESH - 1) < 0.02;
    if (period != g_period && (step || g_period != PSP_REFRESH)) {
        const double k = floor((now - g_origin) / g_period);
        g_origin += k * g_period;                       /* on from the last one */
        g_period = step ? period : PSP_REFRESH;
        if (fmod(k, 2) != 0) g_origin -= g_period;      /* and still the odd or the even ones */
    }
    if (step) {
        /* A refresh, and at 30 pictures an even one, is to be this much earlier than now. */
        const double off = remainder(now - LEAD * g_period - g_origin, picture);
        g_origin += fmax(-NUDGE, fmin(NUDGE, off * 0.05));
    }
    pthread_mutex_unlock(&g_lock);
}

/* The next refresh, and which it is. */
static double next_refresh(double now, double *which) {
    pthread_mutex_lock(&g_lock);
    if (!g_origin) g_origin = now;
    const double n = floor((now - g_origin) / g_period + SAME) + 1, at = g_origin + n * g_period;
    pthread_mutex_unlock(&g_lock);
    if (which) *which = n;
    return at;
}

void pace_wait(void) {
    thread_punctual();
    const double until = next_refresh(now_seconds(), NULL);
    for (double left; (left = until - now_seconds()) > 0; ) psp_threadman_sleep_us((uint64_t)(left * 1e6) + 1);
}

void pace_frame(void) {
    if (pace_rate() > 45) return;
    double n;
    next_refresh(now_seconds(), &n);
    if (fmod(n, 2) != 0) pace_wait();
}

double pace_refresh(void) {
    pthread_mutex_lock(&g_lock);
    const double p = g_period;
    pthread_mutex_unlock(&g_lock);
    return p;
}
