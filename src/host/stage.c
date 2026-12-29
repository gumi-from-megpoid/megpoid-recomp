#include "stage.h"
#include "bench.h"
#include "home.h"
#include "pace.h"
#include "ranks.h"
#include "save.h"
#include "scores.h"
#include "screen.h"
#include "settings.h"
#include "unlock.h"
#include "updater.h"
#include "versus.h"
#include "welcome.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME    0x08C916A0u         /* where the game keeps the address of its data, */
#define WINDOWS 0x08C9169Cu         /* of its pages */
#define SOUNDS  0x08C916D0u         /* and of the music in the menus */
enum { NEXT = 4, SONG = 0x20, KIND = 0x24, LEVEL = 0x28, SONGS = 0x1AF0, PLAYER = 0x1D90 };          /* in GAME */
enum { TO_MENU = 2, TO_SONG = 8 };                                                      /* NEXT */
#define TO_TUTORIAL 8               /* four bytes on */
#define FADER 0x1E54u               /* in WINDOWS */

#define OPEN_PAGE  0x08AA56F8u
#define CLOSE_PAGE 0x08AA54C4u
#define FADE       0x08AA0E48u      /* of a menu's picture */
#define MENU_PAGE  "0200_GameMenu.xaml.bim"
#define NEW_GAME   0x08885A20u      /* what "New Game" does */
#define READY      0x088CBC84u      /* what the button at the end of the choice of a song does */

/* The song's scene, and what is in it. */
enum { SCENE_STEP = 0x9C, SCENE_QUIT = 0x85, SCENE_COOP = 0x87, SCENE_RHYTHM = 0xB4 };
enum { STEP_READY = 4, STEP_PLAYING = 5, STEP_FADING = 7, STEP_RESULT = 0xB, STEP_LEAVING = 0x14 };
#define PART       0x08AF0C20u      /* gives a part of a scene, that much into its object: */
#define PART_IN    0x138u
#define FADE_SOUND 0x08AF23C8u
#define FADE_WHITE 0x08AEBD10u
#define FADED_BY   0x08CB6740u

/* In the memory the PSP's system had for itself: session.c has what comes before. */
#define SPARE 0x08300900u

/* Frames that a page needs until its buttons would do anything. */
#define SETTLED 45

static struct {
    stage_place where;
    int since;                      /* frames there */
    stage_step step;
    int number, song, level;        /* the song's own, and its place in the list */
    int go, stop, asked, quiet;
    uint32_t rhythm;
    float apart, middle;
    int hidden;
    int need_autosave;
} g = { .apart = 48, .middle = 136 };

static uint32_t call(uint32_t to, uint32_t a, uint32_t b, float f) {
    const psp_cpu_state was = psp_cpu;
    psp_cpu.r[4] = a;
    psp_cpu.r[5] = b;
    psp_cpu.f[12] = f;
    psp_call_from_host(to);
    const uint32_t v = psp_cpu.r[2];
    psp_cpu = was;
    return v;
}

static uint32_t game(void) { return psp_read32(GAME); }
static void flag(uint32_t at, uint8_t bit) { psp_write8(game() + at, psp_read8(game() + at) | bit); }

stage_place stage_where(void) { return g.where; }
stage_step stage_now(void) { return g.step; }
unsigned stage_rhythm(void) { return g.step == STAGE_READY || g.step == STAGE_PLAYING ? g.rhythm : 0; }
void stage_lanes(float apart, float middle) { g.apart = apart; g.middle = middle; }

/* ---- pages ---------------------------------------------------------------- */

static void page(uint32_t what, const char *uri) {
    /* The address of a string of the game's: its beginning and end, and the end of its room. */
    const uint32_t n = (uint32_t)strlen(uri), text = SPARE + 32;
    memcpy(psp_mem_ptr(text, n + 1), uri, n + 1);
    psp_write32(SPARE, SPARE + 4);
    psp_write32(SPARE + 4, text);
    psp_write32(SPARE + 8, text + n);
    psp_write32(SPARE + 12, text + n + 1);
    call(what, psp_read32(WINDOWS), SPARE, 0);
}

void stage_open_page(const char *uri) { page(OPEN_PAGE, uri); }
void stage_hide_menu(void) { if (!g.hidden) page(CLOSE_PAGE, MENU_PAGE); g.hidden = 1; }
void stage_show_menu(void) { if (g.hidden) page(OPEN_PAGE, MENU_PAGE); g.hidden = 0; }

/* ---- there and back --------------------------------------------------------- */

static void fade_menu(void) { call(FADE, psp_read32(WINDOWS) + FADER, 0, 0.5f); }

static int place_of(int song) {
    const uint32_t from = psp_read32(game() + SONGS), to = psp_read32(game() + SONGS + 4);
    for (uint32_t i = 0; from && i < (to - from) / 4; i++) if ((int)psp_read32(psp_read32(from + i * 4) + 8) == song) return (int)i;
    return -1;
}

int stage_play(int song, int difficulty) {
    const int i = game() ? place_of(song) : -1;
    if (i < 0 || (g.where != AT_MENU && g.where != AT_LIST)) return 0;
    g.number = song;
    g.song = i;
    g.level = difficulty;
    g.go = g.stop = g.asked = g.quiet = 0;
    g.rhythm = 0;
    g.step = STAGE_GOING;
    return 1;
}
int stage_try(int song, int difficulty) { return stage_play(song, difficulty) && (g.quiet = 1); }
void stage_go(void) { g.go = 1; }
void stage_stop(void) { if (g.step != STAGE_IDLE) g.stop = 1; }

int stage_settled(void) { return g.since >= SETTLED; }

int stage_home(void) {
    if (g.where != AT_LIST || !stage_settled()) return 0;
    fade_menu();
    flag(NEXT, TO_MENU);
    return 1;
}

/* What "New Game" does, once its page is there and the game has looked for a saved one. */
int stage_new_game(int frames) {
    if (frames < 5 || !game() || psp_read8(game() + 6) & 0x10) return 0;
    call(NEW_GAME, 0, 0, 0);
    return 1;
}

int stage_tutorial(void) {
    if (g.where != AT_MENU || !stage_settled() || g.step != STAGE_IDLE) return 0;
    fade_menu();
    flag(8, TO_TUTORIAL);
    psp_write8(psp_read32(SOUNDS) + 0x38, 0);
    return 1;
}

int stage_any_song(void) {
    const uint32_t from = game() ? psp_read32(game() + SONGS) : 0, to = from ? psp_read32(game() + SONGS + 4) : 0;
    for (uint32_t at = from; at < to; at += 4) if (psp_read32(psp_read32(at) + 0x94)) return (int)psp_read32(psp_read32(at) + 8);
    return 0;
}

/* What the button at the end of the choice does; it counts the plays, of the player's and of the song's. */
static void begin(void) {
    const uint32_t all = psp_read32(psp_read32(game() + PLAYER)) + 0x40, one = psp_read32(psp_read32(game() + SONGS) + (uint32_t)g.song * 4) + ((uint32_t)g.level + 0x28) * 4;
    const uint32_t was[2] = { psp_read32(all), psp_read32(one) };
    call(READY, 0, 0, 0);
    if (g.quiet) { psp_write32(all, was[0]); psp_write32(one, was[1]); }
}

static void walk(void) {
    if (g.where != AT_SONG && g.since < 1 << 20) g.since++;
    if (g.step != STAGE_GOING || g.asked || !stage_settled()) return;
    if (g.where == AT_MENU) {
        if (g.stop) { g.step = STAGE_IDLE; return; }
        fade_menu();
        psp_write32(game() + KIND, 0);
        psp_write8(psp_read32(SOUNDS) + 0x38, 0);
        flag(7, 1);
        g.asked = 1;
    } else if (g.where == AT_LIST) {
        if (g.stop) { g.step = STAGE_IDLE; return; }
        psp_write32(game() + SONG, (uint32_t)g.number);
        psp_write32(game() + LEVEL, (uint32_t)g.level);
        fade_menu();
        begin();
        g.asked = 1;
    }
}

static void arrived(stage_place where) {
    g.where = where;
    g.since = 0;
    g.asked = 0;
    if (where == AT_MENU) g.hidden = 0;
    if (g.step == STAGE_OVER || (g.step != STAGE_IDLE && g.stop)) g.step = STAGE_IDLE;
}

int stage_on_menu(void) { arrived(AT_MENU); return 0; }
int stage_on_list(void) { arrived(AT_LIST); return 0; }

/* For tests: MEGPOID_SONG="<difficulty>", or "<difficulty> <song>", plays it by itself, once. */
static void test_song(void) {
    static int begun, level, song;
    const char *what = begun ? NULL : getenv("MEGPOID_SONG");
    if (!begun) { begun = 1; if (what) begun = 2; if (what) sscanf(what, "%d %d", &level, &song); }
    if (begun == 2 && stage_settled() && stage_play(song ? song : stage_any_song(), level)) begun = 3;
    if (begun == 3 && g.step == STAGE_READY) { stage_go(); begun = 1; }
}

static void sync_volumes(void) {
    const int bgm = settings_get(SET_VOL_BGM) * 10;
    const int se  = settings_get(SET_VOL_SE) * 10;
    const int gse = settings_get(SET_VOL_GAME_SE) * 10;
    const uint32_t gptr = game();
    const uint32_t pptr = gptr ? psp_read32(gptr + PLAYER) : 0;
    const uint32_t player = pptr ? psp_read32(pptr) : 0;
    if (player) {
        psp_write32(player + 0x74u, (uint32_t)bgm);
        psp_write32(player + 0x78u, (uint32_t)se);
        psp_write32(player + 0x7Cu, (uint32_t)gse);
    }
    psp_write32(0x08CDFA00u, psp_f32_to_bits((float)bgm / 100.0f));
    const int active_se = (g.where == AT_SONG) ? gse : se;
    psp_write32(0x08CE1CF8u, psp_f32_to_bits((float)active_se / 100.0f));
}

int stage_on_frame(void) {
    pace_frame();
    { extern void sas_set_diva_sound(int on); sas_set_diva_sound(settings_get(SET_DIVA_SOUND)); }
    sync_volumes();
    test_song();
    unlock_on_frame();
    walk();
    home_frame();
    welcome_frame();
    bench_frame();
    versus_frame();
    ranks_frame();
    scores_frame();
    updater_frame();
    if (g.need_autosave && (g.where == AT_LIST || g.where == AT_MENU) && stage_settled() && g.step == STAGE_IDLE && !bench_running()) {
        g.need_autosave = 0;
        save_autosave();
    }
    return 0;
}

/* ---- the song ------------------------------------------------------------- */

/* For tests: MEGPOID_MOMENTS="<folder> <seconds>" saves a picture there every so many seconds of the music. */
#define MUSIC (0x1B24u + 0x170u)    /* in the rhythm game's object, in milliseconds */
static void save_moments(void) {
    static char dir[1024];
    static double every, next;
    static int begun;
    if (!begun) {
        const char *what = getenv("MEGPOID_MOMENTS");
        begun = 1;
        if (what && sscanf(what, "%1023s %lf", dir, &every) == 2) next = every;
    }
    if (every <= 0 || g.step != STAGE_PLAYING || !g.rhythm) return;
    const double now = psp_bits_to_f32(psp_read32(g.rhythm + MUSIC)) / 1000.0;
    if (now < next) return;
    char path[1100];
    snprintf(path, sizeof path, "%s/%07.3f.ppm", dir, next);
    screen_save(path);
    fprintf(stderr, "moment: %.3f at %.4f\n", next, now);
    while (next <= now) next += every;
}

static void fade_out(void) {
    call(FADE_SOUND, FADED_BY, 0, 1);
    call(FADE_WHITE, 0xFFFFFF, 0, 1);
}

int stage_on_song(void) {
    const uint32_t scene = psp_cpu.r[4], step = psp_read32(scene + SCENE_STEP);
    static uint32_t was;
    g.where = AT_SONG;
    if (step == STEP_RESULT && was != step && g.step == STAGE_IDLE && !psp_read8(scene + SCENE_COOP)) {
        const uint32_t part = call(PART, scene + SCENE_RHYTHM, 0, 0);
        if (part) scores_on_result(part - PART_IN);
    }
    if (step == STEP_RESULT && was != step && !g.quiet && !bench_running()) {
        g.need_autosave = 1;
    }
    was = step;
    if (g.step == STAGE_IDLE || g.step == STAGE_OVER) return 0;
    if (step >= STEP_READY && step <= STEP_PLAYING) {
        const uint32_t part = call(PART, scene + SCENE_RHYTHM, 0, 0);
        g.rhythm = part ? part - PART_IN : 0;
    }
    if (g.stop && step >= STEP_READY && step <= STEP_PLAYING) {
        psp_write8(scene + SCENE_QUIT, 1);
        fade_out();
        psp_write32(scene + SCENE_STEP, STEP_FADING);
        g.step = STAGE_OVER;
        return 1;
    }
    if (step == STEP_READY) {
        if (g.step == STAGE_GOING) g.step = STAGE_READY;
        return !g.go;
    }
    if (step == STEP_PLAYING) { g.step = STAGE_PLAYING; save_moments(); }
    else if (step == STEP_RESULT) {
        fade_out();
        psp_write32(scene + SCENE_STEP, STEP_LEAVING);
        g.step = STAGE_OVER;
        return 1;
    }
    return 0;
}

/* Nobody pauses what others play too. */
int stage_on_pause(void) { return g.step == STAGE_PLAYING; }

/* Whether a song is lost, or done: as many misses as there may be, it goes on here. */
int stage_on_life(void) {
    const uint32_t life = psp_cpu.r[4] + 0x184;
    if ((g.step == STAGE_READY || g.step == STAGE_PLAYING) && psp_bits_to_f32(psp_read32(life)) < 1) psp_write32(life, psp_f32_to_bits(1));
    return 0;
}

/* Where the lanes are: the game sets them 48 pixels apart around the middle of the screen. */
#define LANES 0x08CE1E08u
#define ORDER 0x08C7C478u           /* of the lanes from above, for each number of them */
int stage_on_lanes(void) {
    if (g.step == STAGE_IDLE || g.step == STAGE_OVER) return 0;
    const uint32_t n = psp_read32(psp_cpu.r[4] + 0x37E0);
    const float way = psp_cpu.r[5] & 255 ? -1 : 1;
    for (uint32_t i = 0; i < 4; i++) {
        const float y = i < n ? ((1 - (float)n) * 0.5f + (float)(int32_t)psp_read32(ORDER + n * 16 + i * 4)) * g.apart * way + g.middle : 0;
        for (uint32_t k = 0; k < 2; k++) psp_write32(LANES + i * 16 + k * 8 + 4, psp_f32_to_bits(y));
    }
    return 1;
}
