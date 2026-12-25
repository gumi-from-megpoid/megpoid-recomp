/* See page.h. */
#include "page.h"
#include "job.h"
#include "../host/look.h"
#include "../host/render.h"
#include "../host/text.h"
#include "../host/window.h"
#include "../port/port.h"

#include <SDL3/SDL.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* In units (look.h) from the left and top of the page's middle 960 by 544. */
enum { X = 120, W = 720, Y = 84, H = 420, TEXT_X = X + 34, TEXT_W = W - 68, BUTTON_W = 440, BUTTON_H = 42, BUTTON_GAP = 12, FOOT = 26, BAR_Y = 330 };

typedef enum { DO_PLAY, DO_ISO, DO_CODE, DO_3DS, DO_PS2, DO_STOP, DO_SKIP, DO_BACK, DO_SHOW, DO_QUIT } act;
static const both NAME[] = {
    [DO_PLAY] = { "Play", "ゲームを始める" }, [DO_ISO] = { "Choose the disc image", "ディスクイメージを選ぶ" }, [DO_CODE] = { "Recompile the game", "ゲームを再コンパイル" },
    [DO_3DS] = { "Build the 3DS version", "3DS版を作成" }, [DO_PS2] = { "Build the PS2 version", "PS2版を作成" }, [DO_STOP] = { "Stop", "中止" },
    [DO_SKIP] = { "Play without waiting", "待たずに始める" }, [DO_BACK] = { "Back", "戻る" }, [DO_SHOW] = { "Show the folder", "フォルダを開く" }, [DO_QUIT] = { "Quit", "終了" },
};

static enum { HOME, WORKING, TOLD } g_at;
static int g_open, g_quit, g_dirty = 1, g_row;
static act g_act[8];
static int g_acts;
static const char *g_tell;              /* English\nJapanese; NULL for one that was made for a console */
static look_page g_page;

/* What was chosen in a dialog of the system's, which may answer on any thread. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int waiting, answered; act what; char path[4096]; } g_choice;

void setup_open(void) { g_open = 1; g_at = HOME; g_row = 0; g_dirty = 1; }
int  setup_is_open(void) { return g_open; }
int  setup_quit(void) { return g_quit; }

static void list(void) {
    g_acts = 0;
#define ADD(a) g_act[g_acts++] = (a)
    job_kind kind;
    switch (g_at) {
    case HOME: {
        const int have = job_have_game();
        if (have) ADD(DO_PLAY);
        ADD(DO_ISO);
        if (have && job_can(JOB_CODE) && !job_have_code()) ADD(DO_CODE);
        if (have && job_can(JOB_3DS)) ADD(DO_3DS);
        if (have && job_can(JOB_PS2)) ADD(DO_PS2);
#ifndef PORT_PHONE
        ADD(DO_QUIT);
#endif
        break;
    }
    case WORKING:
        job_now(&kind, NULL);
        ADD(kind == JOB_CODE ? DO_SKIP : DO_STOP);
        break;
    case TOLD:
        if (!g_tell) ADD(DO_SHOW);
        ADD(DO_BACK);
        break;
    }
    if (g_row >= g_acts) g_row = 0;
}

static void go(int at) { g_at = at; g_row = 0; g_dirty = 1; list(); }
static void say_it(const char *what) { g_tell = what; go(TOLD); }
static void start(job_kind kind, const char *path) { job_do(kind, path); go(WORKING); }

/* ---- choosing --------------------------------------------------------------- */

static void answer(act what, const char *path) {
    pthread_mutex_lock(&g_lock);
    g_choice.answered = 1;
    g_choice.what = what;
    snprintf(g_choice.path, sizeof g_choice.path, "%s", path ? path : "");
    pthread_mutex_unlock(&g_lock);
}

#ifdef PORT_IOS
static void picked(const char *path) { answer(DO_ISO, path); }
#endif
static void SDLCALL chosen(void *what, const char *const *files, int filter) {
    (void)filter;
    if (!files) fprintf(stderr, "setup: %s\n", SDL_GetError());
    answer((act)(intptr_t)what, files ? files[0] : NULL);
}

static void choose(act what, SDL_Window *window) {
    const char *own = getenv(what == DO_ISO ? "MEGPOID_ISO" : "MEGPOID_TO");       /* for tests */
    if (own) { answer(what, own); g_choice.waiting = 1; return; }
    pthread_mutex_lock(&g_lock);
    const int waiting = g_choice.waiting;
    g_choice.waiting = 1;
    pthread_mutex_unlock(&g_lock);
    if (waiting) return;
#ifdef PORT_IOS
    pick_file(window, picked);
#else
    static const SDL_DialogFileFilter ISO[] = { { "ISO", "iso;ISO;img;bin" }, { "*", "*" } };
    if (what == DO_ISO) SDL_ShowOpenFileDialog(chosen, (void *)(intptr_t)what, window, ISO, 2, NULL, false);
    else SDL_ShowOpenFolderDialog(chosen, (void *)(intptr_t)what, window, SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS), false);
#endif
}

static void take_choice(void) {
    static char path[4096 + 64];
    pthread_mutex_lock(&g_lock);
    const int answered = g_choice.answered;
    const act what = g_choice.what;
    if (answered) { g_choice.answered = g_choice.waiting = 0; snprintf(path, sizeof path, "%s", g_choice.path); }
    pthread_mutex_unlock(&g_lock);
    if (!answered || !*path || g_at != HOME) return;
    if (what == DO_ISO) { start(JOB_DISC, path); return; }
    /* A folder of its own in the one chosen, so that nothing of the player's is in the way. */
    snprintf(path + strlen(path), 64, "/Megpoid the Music# %s", what == DO_3DS ? "3DS" : "PS2");
    start(what == DO_3DS ? JOB_3DS : JOB_PS2, path);
}

int setup_event(const SDL_Event *e) {
    if (!g_open || e->type != SDL_EVENT_DROP_FILE) return 0;
    if (g_at == HOME && e->drop.data) answer(DO_ISO, e->drop.data);
    return 1;
}

static void act_on(act a, SDL_Window *window) {
    g_dirty = 1;
    switch (a) {
    case DO_PLAY: g_open = 0; break;
    case DO_ISO: case DO_3DS: case DO_PS2: choose(a, window); break;
    case DO_CODE: start(JOB_CODE, ""); break;
    case DO_STOP: job_stop(); go(HOME); break;
    case DO_SKIP: job_stop(); g_open = 0; break;
    case DO_SHOW: window_open_folder(job_result()); break;
    case DO_BACK: go(HOME); break;
    case DO_QUIT: g_quit = 1; break;
    }
}

/* ---- using it ---------------------------------------------------------------- */

static SDL_Window *g_window;

void setup_step(uint32_t held, void *window) {
    static uint32_t was = ~0u;
    if (!g_open) return;
    g_window = window;
    if (!g_acts) list();
    take_choice();
    if (g_at == WORKING) {
        job_kind kind;
        const job_state s = job_now(&kind, NULL);
#ifdef PORT_IOS
        if (s != JOB_RUNNING && kind == JOB_DISC) pick_done();
#endif
        if (s == JOB_FAILED) say_it(job_error());
        else if (s == JOB_DONE && kind == JOB_DISC && job_can(JOB_CODE)) start(JOB_CODE, "");
        else if (s == JOB_DONE && kind <= JOB_CODE) g_open = 0;                /* and the game starts */
        else if (s == JOB_DONE) say_it(NULL);
        else if (s == JOB_STOPPED) go(HOME);
    }
    const uint32_t press = held & ~was;
    was = held;
    if (!press || !g_open) return;
    g_dirty = 1;
    const int by = g_acts > 4 ? 2 : 1;
    if (press & input_bit(IN_UP) && g_row >= by) g_row -= by;
    if (press & input_bit(IN_DOWN) && g_row + by < g_acts) g_row += by;
    if (press & input_bit(IN_LEFT) && by > 1) g_row &= ~1;
    if (press & input_bit(IN_RIGHT) && by > 1 && (g_row | 1) < g_acts) g_row |= 1;
    if (press & input_bit(IN_CIRCLE)) act_on(g_act[g_row], g_window);
    else if (press & input_bit(IN_CROSS) && g_at == TOLD) act_on(DO_BACK, g_window);
}

/* One below the other, or in two columns if there are many. */
static CGRect button(int i) {
    const int columns = g_acts > 4 ? 2 : 1, rows = (g_acts + columns - 1) / columns, w = columns > 1 ? (TEXT_W - 24) / 2 : BUTTON_W;
    return CGRectMake(columns > 1 ? TEXT_X + i % 2 * (w + 24) : 480 - w / 2.0, Y + H - FOOT - (rows - i / columns) * (BUTTON_H + BUTTON_GAP) + BUTTON_GAP, w, BUTTON_H);
}

void setup_mouse(float x, float y, int pressed) {
    if (!g_open || !g_page.unit) return;
    const double u = (x - g_page.x) / g_page.unit - (g_page.w - 960) / 2, v = (y - g_page.y) / g_page.unit - (g_page.h - 544) / 2;
    for (int i = 0; i < g_acts; i++) {
        if (!CGRectContainsPoint(button(i), CGPointMake(u, v))) continue;
        if (i != g_row) { g_row = i; g_dirty = 1; }
        if (pressed) act_on(g_act[i], g_window);
        return;
    }
}

/* ---- drawing it ---------------------------------------------------------------- */

static const char *part_of(const char *two) {
    const char *second = strchr(two, '\n');
    return !second ? two : text_english() ? str_part(two, (size_t)(second - two)) : second + 1;
}

static void draw_page(CGContextRef c, const look_page *p) {
    static const both STEP[JOBS] = { { "Taking the game from the disc image…", "ディスクイメージからゲームを取り出しています…" }, { "Recompiling the game for this computer…", "このコンピューター向けにゲームを再コンパイルしています…" },
                                     { "Building the 3DS version…", "3DS版を作成しています…" }, { "Building the PS2 version…", "PS2版を作成しています…" } };
    static const look_hint HINT[] = { { IN_UP, IN_DOWN, { "Choose", "選択" } }, { IN_CIRCLE, IN_COUNT, { "OK", "決定" } }, { IN_COUNT, IN_COUNT, { "", "" } } };
    look_lamps(c, p->w, p->h, LOOK_LIME);
    look_bar(c, p->w, "Megpoid the Music#", HINT);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, (p->w - 960) / 2, (p->h - 544) / 2);
    look_panel(c, X, Y, W, H);
    CGFloat y = Y + 42;
    if (g_at == HOME && !job_have_game()) {
        put(c, look_say((both){ "Set up the game", "ゲームの準備" }), TEXT_X, y, 25, ART_BOLD, WHITE, AT_LEFT, TEXT_W);
        look_line(c, TEXT_X, y + 11, TEXT_W);
        put_lines(c, look_say((both){ "This program comes without the game. It needs an image (ISO) of your own disc of Megpoid the Music# for the PSP, ULJM-06226, and makes the game of it here. It takes about 330 MB, and nothing is sent anywhere.",
                                      "このプログラムにゲームは含まれていません。お持ちのPSP用ソフト「メグッポイド・ザ・ミュージック♯」（ULJM-06226）のディスクイメージ（ISO）から、この端末の中でゲームを作成します。約330MBの空き容量が必要です。データが外部に送信されることはありません。" }),
                  TEXT_X, y + 46, 18, WHITE, TEXT_W, 7);
    } else if (g_at == HOME) {
        put(c, look_say((both){ "The game is ready", "ゲームの準備ができています" }), TEXT_X, y, 25, ART_BOLD, WHITE, AT_LEFT, TEXT_W);
        look_line(c, TEXT_X, y + 11, TEXT_W);
        if (job_can(JOB_3DS) || job_can(JOB_PS2))
            put_lines(c, look_say((both){ "Versions for the consoles are made of your disc as well, in a folder you choose. They are for you alone: do not pass them on.",
                                          "ゲーム機用のバージョンも、選んだフォルダに作成できます。個人で使用し、他の人に渡さないでください。" }), TEXT_X, y + 40, 16, WHITE, TEXT_W, 3);
    } else if (g_at == WORKING) {
        job_kind kind;
        double part;
        job_now(&kind, &part);
        put(c, look_say(STEP[kind]), TEXT_X, y, 23, ART_BOLD, WHITE, AT_LEFT, TEXT_W);
        look_line(c, TEXT_X, y + 11, TEXT_W);
        if (kind == JOB_CODE) put_lines(c, look_say((both){ "This happens once, and takes a few minutes. You can also play right away: the game then runs in a way that uses a little more of the processor, and this can be done later.",
                                                            "初回のみ、数分かかります。待たずに始めることもできます。その場合は処理の負荷が少し高い方法で動作し、再コンパイルは後からでも行えます。" }), TEXT_X, y + 46, 18, WHITE, TEXT_W, 5);
        box(c, TEXT_X, BAR_Y, TEXT_W, 26, 13, LOOK_SHADE);
        box(c, TEXT_X + 3, BAR_Y + 3, fmax(20, (TEXT_W - 6) * part), 20, 10, LOOK_LIME);
        put(c, str("%d%%", (int)(part * 100)), 480, BAR_Y + 19, 16, ART_BOLD, WHITE, AT_MIDDLE, 80);
    } else {
        put(c, look_say(g_tell ? (both){ "That did not work", "完了できませんでした" } : (both){ "Done", "完了しました" }), TEXT_X, y, 25, ART_BOLD, WHITE, AT_LEFT, TEXT_W);
        look_line(c, TEXT_X, y + 11, TEXT_W);
        put_lines(c, g_tell ? part_of(g_tell) : str(look_say((both){ "It is in this folder, with a text that says how to start it:  %s", "次のフォルダにあります。起動方法は同じフォルダの説明をご覧ください：  %s" }), job_result()),
                  TEXT_X, y + 46, 18, WHITE, TEXT_W, 8);
    }
    for (int i = 0; i < g_acts; i++) {
        const CGRect r = button(i);
        look_button(c, look_say(NAME[g_act[i]]), r.origin.x, r.origin.y, r.size.width - 5, r.size.height, i == g_row);
    }
    CGContextRestoreGState(c);
}

void setup_draw(int w, int h) {
    static int was_w, was_h, shown, percent, english;
    static unsigned inputs;
    if (!g_open) { if (shown) window_overlay(OVERLAY_MENU, NULL, 0, 0, 0, 0); shown = 0; return; }
    double part = 0;
    if (g_at == WORKING) job_now(NULL, &part);
    if (shown && !g_dirty && w == was_w && h == was_h && percent == (int)(part * 100) && english == text_english() && inputs == input_changes()) return;
    shown = 1; g_dirty = 0; was_w = w; was_h = h; percent = (int)(part * 100); english = text_english(); inputs = input_changes();
    void *pool = pool_in();
    look_canvas k;
    g_page = look_whole(w, h);
    if (look_begin(&k, g_page.unit, g_page.w, g_page.h)) { draw_page(k.c, &g_page); look_end(&k, OVERLAY_MENU, g_page.x, g_page.y); }
    pool_out(pool);
}
