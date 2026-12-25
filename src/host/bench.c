#include "bench.h"
#include "dialog.h"
#include "menu.h"
#include "pace.h"
#include "render.h"
#include "settings.h"
#include "stage.h"
#include "text.h"
#include "window.h"
#include "../port/port.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INTO   7.0          /* seconds into the song, when all of the stage is there */
#define EACH   0.8          /* seconds a step is timed for, */
#define HOLD   6.0          /* and that the one chosen has to hold for */
#define LENGTH 70.0         /* of the song: the play is over soon after */

static atomic_int g_at;         /* what the game's thread is to do, or has done: */
enum { NOTHING, ASKED, START, LOADING, PLAYING, LEAVE, HOMEWARD };
static atomic_int g_stop;       /* the player has seen enough */
static int g_plain;             /* it ends in the main menu, not in the settings */

static struct { double hz; int w, h; } g_screen;
static const setting CHANGED[] = { SET_RESOLUTION, SET_SUPERSAMPLE, SET_MSAA, SET_FILTER, SET_FPS, SET_SMOOTH, SET_VSYNC };
enum { CHANGES = sizeof CHANGED / sizeof *CHANGED };
static int g_before[CHANGES];
static dialog g_result;

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }
int bench_running(void) { return atomic_load(&g_at) != NOTHING; }

static void show(const char *what) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", say("Auto-detect settings", "最適な設定を探しています"));
    snprintf(d.text, sizeof d.text, "%s", what);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", say("Stop", "中止"));
    dialog_open(&d);
}

static int stopped(void) {
    const int a = dialog_answer();
    if (a != DIALOG_WAITING) atomic_store(&g_stop, 1);
    return atomic_load(&g_stop);
}

/* Waits, and gives back whether it is to go on. */
static int wait_for(double seconds) {
    for (const double until = now_seconds() + seconds; now_seconds() < until; sleep_seconds(0.02)) if (stopped()) return 0;
    return 1;
}

/* Behind other windows a display hardly takes pictures: what is measured there says nothing. Waits until it is
 * in sight again; 0 to stop. */
static int in_sight(unsigned *lost) {
    int unseen;
    while (*lost = window_lost(&unseen), unseen) if (!wait_for(0.1)) return 0;
    return 1;
}
static int still(unsigned lost) { int unseen; return window_lost(&unseen) == lost && !unseen; }

static void apply(const bench_step *s, int display_rate) {
    settings_set(SET_RESOLUTION, s->resolution);
    settings_set(SET_SUPERSAMPLE, s->supersample);
    settings_set(SET_MSAA, s->msaa);
    settings_set(SET_FILTER, s->filter);
    settings_set(SET_FPS, display_rate ? RATE_DISPLAY : RATE_60);
    settings_set(SET_SMOOTH, 1);
    settings_set(SET_VSYNC, 1);
}

/* On the screen itself, for as long as it takes to be sure. */
static int holds(const bench_step *s, double hz, int display_rate) {
    apply(s, display_rate);
    if (!wait_for(1)) return 0;             /* new textures and targets are made once */
    unsigned missed, lost;
    do {
        if (!in_sight(&lost) || !wait_for(0.5)) return 0;
        render_missed(1 / hz);
        if (!wait_for(HOLD)) return 0;
        missed = render_missed(1 / hz);
    } while (!still(lost));
    fprintf(stderr, "bench: %dx%s msaa %d at %.0f Hz: %u missed\n", s->resolution, s->supersample ? " twice" : "", 1 << s->msaa, hz, missed);
    return !missed;
}

static void describe(const bench_step *s, double hz, int steady) {
    char size[48], edges[32];
    if (s->resolution) snprintf(size, sizeof size, "%d × %d", 480 * s->resolution, 272 * s->resolution);
    else snprintf(size, sizeof size, "%s", s->supersample ? say("window size, supersampled 2x", "ウィンドウサイズ、スーパーサンプリング2倍") : say("window size", "ウィンドウサイズ"));
    if (s->msaa) snprintf(edges, sizeof edges, "MSAA %dx", 1 << s->msaa); else snprintf(edges, sizeof edges, "%s", say("off", "オフ"));
    if (!steady) {
        snprintf(g_result.title, sizeof g_result.title, "%s", say("Lowest settings applied", "最も軽い設定にしました"));
        snprintf(g_result.text, sizeof g_result.text, say("Could not hold %.0f fps.\nResolution: %s\nAnti-aliasing: %s",
                                                          "%.0f fpsを維持できませんでした。\n解像度：%s\nアンチエイリアス：%s"), hz, size, edges);
        return;
    }
    snprintf(g_result.title, sizeof g_result.title, "%s", say("Settings applied", "設定を適用しました"));
    snprintf(g_result.text, sizeof g_result.text, say("Frame rate: %.0f fps\nResolution: %s\nAnti-aliasing: %s",
                                                      "フレームレート：%.0f fps\n解像度：%s\nアンチエイリアス：%s"), hz, size, edges);
}

static int best_at_60(const double *cost, int n) { int best = 0; for (int i = 0; i < n; i++) if (cost[i] <= 0.5 / 60) best = i; return best; }

static void *measure(void *none) {
    (void)none;
    bench_step step[BENCH_STEPS];
    int fast[BENCH_STEPS], n = bench_steps(g_screen.w, g_screen.h, step), best = -1, sure = 0, timed = 0;
    double cost[BENCH_STEPS], hz = g_screen.hz;
    while (atomic_load(&g_at) != PLAYING) { if (stopped()) goto out; sleep_seconds(0.02); }
    if (!wait_for(INTO)) goto out;
    /* Once unseen: a sleeping graphics chip takes a moment to be itself. */
    render_look warm = { 0, 0, 0, 2 };
    double typical, worst;
    render_measure(&warm, g_screen.w, g_screen.h, EACH, &typical, &worst);
    for (int i = 0, slow = 0; i < n && slow < 2; i++) {
        char text[200];
        snprintf(text, sizeof text, say("Testing %d of %d", "%d / %d を計測中"), i + 1, n);
        show(text);
        const render_look l = { step[i].resolution, step[i].supersample, step[i].msaa, step[i].filter };
        unsigned lost;
        do {
            if (!in_sight(&lost) || !wait_for(0.15)) goto out;
            fast[i] = render_measure(&l, g_screen.w, g_screen.h, EACH, &typical, &worst);
        } while (!still(lost));
        cost[i] = typical;
        timed = i + 1;
        fprintf(stderr, "bench: %dx%s msaa %d: %.2f ms, at worst %.2f\n", l.resolution, l.supersample ? " twice" : "", 1 << l.msaa, typical * 1e3, worst * 1e3);
        fast[i] = fast[i] && bench_fits(typical, worst, 1 / hz);
        slow = fast[i] ? 0 : slow + 1;
        if (fast[i]) best = i;
    }
    /* A fast display that even the plainest is too much for: 60 it is. */
    int display_rate = 1, steady = 1;
    if (best < 0 && hz > 66) { hz = 60; display_rate = 0; best = best_at_60(cost, timed); }
    if (best < 0) best = 0;
    show(say("Verifying", "確認中"));
    for (int again = 0; !(sure = holds(&step[best], hz, display_rate)); ) {
        if (stopped()) goto out;
        if (!again++) continue;             /* once may be something else on this device */
        if (best) best--;
        else if (display_rate && hz > 66) { hz = 60; display_rate = 0; best = best_at_60(cost, timed); }
        else { steady = 0; break; }
        if (again > 4) again = 1;
    }
    sure = 1;
    describe(&step[best], hz, steady);
out:
    if (!sure || atomic_load(&g_stop)) {
        for (int i = 0; i < CHANGES; i++) settings_set(CHANGED[i], g_before[i]);
        g_result = (dialog){ .first = 0 };
    }
    atomic_store(&g_at, LEAVE);
    return NULL;
}

static int start(void) {
    if (!render_ready()) {
        dialog_tell(say("Auto-detect settings", "最適な設定を探す"), say("Not available with the software renderer.", "GPUが使われていないため、計測できません。"));
        return 0;
    }
    g_screen.hz = window_refresh();
    window_screen(&g_screen.w, &g_screen.h);
    for (int i = 0; i < CHANGES; i++) g_before[i] = settings_get(CHANGED[i]);
    atomic_store(&g_stop, 0);
    atomic_store(&g_at, START);
    show(say("This takes about a minute.", "約1分かかります。"));
    pthread_t t;                            /* which asks for the answer at once */
    if (pthread_create(&t, NULL, measure, NULL)) { dialog_close(); atomic_store(&g_at, NOTHING); return 0; }
    pthread_detach(t);
    return 1;
}

int bench_start(void) {
    if (bench_running()) return 0;
    g_plain = 0;
    return start();
}

void bench_ask(void) { int none = NOTHING; atomic_compare_exchange_strong(&g_at, &none, ASKED); }

void bench_step_main(void) {
    if (atomic_load(&g_at) != ASKED) return;
    g_plain = 1;
    if (!start()) atomic_store(&g_at, NOTHING);
}

void bench_frame(void) {
    static double began;
    const stage_step now = stage_now();
    switch (atomic_load(&g_at)) {
    case START:
        if (!stage_try(stage_any_song(), 3)) { atomic_store(&g_stop, 1); break; }
        atomic_store(&g_at, LOADING);
        break;
    case LOADING:
        if (now == STAGE_READY) stage_go();
        if (now == STAGE_PLAYING) { began = now_seconds(); atomic_store(&g_at, PLAYING); }
        break;
    case PLAYING:
        /* A slow device takes more than one song. */
        if (now == STAGE_READY) stage_go();
        if (now == STAGE_PLAYING && now_seconds() - began > LENGTH) stage_stop();
        if (now == STAGE_IDLE && stage_where() == AT_LIST && stage_try(stage_any_song(), 3)) began = now_seconds() + 10;
        break;
    case LEAVE:
        if (now != STAGE_IDLE) { stage_stop(); break; }
        if (stage_where() == AT_LIST && stage_home()) atomic_store(&g_at, HOMEWARD);
        else if (stage_where() == AT_MENU) atomic_store(&g_at, HOMEWARD);
        break;
    case HOMEWARD:
        if (stage_where() != AT_MENU || !stage_settled()) break;
        if (!g_plain) stage_hide_menu();
        dialog_close();
        if (!g_plain) menu_open();
        if (*g_result.title) { snprintf(g_result.choice[0], sizeof g_result.choice[0], "OK"); dialog_open(&g_result); }
        atomic_store(&g_at, NOTHING);
        break;
    }
}
