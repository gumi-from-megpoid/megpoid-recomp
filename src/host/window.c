#include "window.h"
#include "bench.h"
#include "art.h"
#include "input.h"
#include "menu.h"
#include "dialog.h"
#include "lobby.h"
#include "osk.h"
#include "osk_panel.h"
#include "ranks.h"
#include "pace.h"
#include "render.h"
#include "screen.h"
#include "script.h"
#include "settings.h"
#include "state.h"
#include "text.h"
#include "touch.h"
#include "../port/port.h"
#ifdef MEGPOID_PLAYER
#include "../setup/page.h"
#endif

#include <psprecomp/hle.h>

#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W SCREEN_W
#define H SCREEN_H
#define FRAME_NS (1000000000ull / 60)
#define PAUSE_NS 120000000ull          /* how long Start is held to pause a song, */
#define BACK_NS  100000000ull          /* and what a phone's Back stands for */

static SDL_Window *g_window;
static int g_gpu;                    /* else SDL shows what the software renderer drew */
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture, *g_over[OVERLAYS];
static SDL_FRect g_over_at[OVERLAYS];
static uint64_t g_next_frame;
static int g_back;

#ifdef PORT_PHONE
#define WHOLE_SCREEN SDL_WINDOW_FULLSCREEN
#else
#define WHOLE_SCREEN 0
#endif

static int open_gpu(const char *title, int scale) {
    const int hidden = getenv("MEGPOID_HIDDEN") != NULL;
    g_window = SDL_CreateWindow(title, W * scale, H * scale,
                                render_window_flags() | WHOLE_SCREEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!g_window) return -1;
    SDL_SetWindowMinimumSize(g_window, W, H);
    int w = W * scale * 2, h = H * scale * 2;
    if (!hidden) SDL_GetWindowSizeInPixels(g_window, &w, &h);
    const char *size = getenv("MEGPOID_SIZE");      /* for tests, with a hidden window: 1920x1080 */
    if (hidden && size) sscanf(size, "%dx%d", &w, &h);
    if (render_open(g_window, hidden, w, h) == 0) return 0;
    SDL_DestroyWindow(g_window);
    g_window = NULL;
    return -1;
}

int window_open(const char *title, int scale, int software) {
    SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");       /* it goes back in the game, not out of it */
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");        /* and a swipe over the edge in a song does not leave it at once */
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");           /* heard with the iPhone's ringer off, too */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) goto failed;
    if (!software) {
        if (open_gpu(title, scale) == 0) return g_gpu = 1;
        fprintf(stderr, "window: the GPU cannot be used: this is the software renderer\n");
    }
    if (!SDL_CreateWindowAndRenderer(title, W * scale, H * scale,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                     &g_window, &g_renderer)) goto failed;
    /* screen_read gives 0xAABBGGRR; the alpha is the GE's stencil, not transparency. */
    g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_XBGR8888, SDL_TEXTUREACCESS_STREAMING, W, H);
    if (!g_texture) goto failed;
    return 0;
failed:
    fprintf(stderr, "window: %s\n", SDL_GetError());
    return -1;
}

void window_overlay(int slot, const uint32_t *px, int x, int y, int w, int h) {
    if (g_gpu) { render_overlay(slot, px, x, y, w, h); return; }
    if (g_over[slot]) SDL_DestroyTexture(g_over[slot]);
    g_over[slot] = px ? SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h) : NULL;
    if (!g_over[slot]) return;
    SDL_UpdateTexture(g_over[slot], NULL, px, w * 4);
    SDL_SetTextureBlendMode(g_over[slot], SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    g_over_at[slot] = (SDL_FRect){ (float)x, (float)y, (float)w, (float)h };
}

void window_open_folder(const char *path) {
    char full[1100], url[4096];
    if (full_path(path, full, sizeof full)) return;
#ifdef PORT_IOS                 /* the app Files */
#define FOLDER_URL "shareddocuments://%s"
#else
#define FOLDER_URL "file://%s"
#endif
    size_t n = (size_t)snprintf(url, sizeof url, FOLDER_URL, *full == '/' ? "" : "/");     /* C:/... */
    for (const char *p = full; *p && n < sizeof url - 4; p++)
        n += (size_t)snprintf(url + n, sizeof url - n, SDL_isalnum(*p) || strchr("/-_.~:", *p) ? "%c" : "%%%02X", (uint8_t)*p);
    if (!SDL_OpenURL(url)) fprintf(stderr, "window: %s\n", SDL_GetError());
}

const char *window_renderer(void) {
    return g_gpu ? render_device() : "Software";
}

float window_refresh(void) {
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
    return m && m->refresh_rate > 0 ? m->refresh_rate : 60;
}

static void size_now(int *w, int *h);
static atomic_uint g_lost;
static atomic_int g_unseen;
unsigned window_lost(int *now) { *now = atomic_load(&g_unseen); return atomic_load(&g_lost); }
static void look_if_seen(void) {
    const int unseen = !getenv("MEGPOID_HIDDEN") && SDL_GetWindowFlags(g_window) & (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN);
    if (atomic_exchange(&g_unseen, unseen) < unseen) atomic_fetch_add(&g_lost, 1);
}

void window_screen(int *w, int *h) {
    size_now(w, h);
    const SDL_DisplayMode *m = getenv("MEGPOID_HIDDEN") ? NULL : SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(g_window));
    if (!m) return;
    *w = SDL_max(*w, (int)((float)m->w * m->pixel_density));
    *h = SDL_max(*h, (int)((float)m->h * m->pixel_density));
}

static void size_now(int *w, int *h) {
    if (g_gpu && getenv("MEGPOID_HIDDEN")) {
        *w = W * 4; *h = H * 4;
        const char *size = getenv("MEGPOID_SIZE");
        if (size) sscanf(size, "%dx%d", w, h);
    } else if (!SDL_GetWindowSizeInPixels(g_window, w, h)) { *w = W; *h = H; }
}

/* The software renderer's frame, by SDL. */
static void show_software(int w, int h) {
    static uint32_t px[W * H];
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    if (screen_read(px) == 0) {
        const int aspect = settings_get(SET_ASPECT);
        const int fw = aspect == 1 ? w : aspect == 2 ? SDL_min(w, h * 4 / 3) : SDL_min(w, h * W / H);
        const int fh = aspect == 1 ? h : aspect == 2 ? SDL_min(h, w * 3 / 4) : SDL_min(h, w * H / W);
        const SDL_FRect to = { (float)((w - fw) / 2), (float)((h - fh) / 2), (float)fw, (float)fh };
        SDL_UpdateTexture(g_texture, NULL, px, W * 4);
        SDL_RenderTexture(g_renderer, g_texture, NULL, &to);
    }
    for (int i = 0; i < OVERLAYS; i++) if (g_over[i]) SDL_RenderTexture(g_renderer, g_over[i], NULL, &g_over_at[i]);
    SDL_RenderPresent(g_renderer);
}

/* Things that follow from the settings. */
static void apply(int w, int h) {
    static int full = 0;
    if (settings_get(SET_FULLSCREEN) != full) {
        full = settings_get(SET_FULLSCREEN);
        if (!getenv("MEGPOID_HIDDEN")) SDL_SetWindowFullscreen(g_window, full != 0);
    }
    const int fixed = settings_get(SET_RESOLUTION), twice = settings_get(SET_SUPERSAMPLE) ? 2 : 1;
    const float shown = SDL_min((float)w / W, (float)h / H);
    art_scale(SDL_max(shown, (float)(fixed * twice)));
}

/* Escape, and a phone's own Back: a song is paused, and anywhere else it is the game's button for that. */
static uint32_t back(void) {
    static uint64_t since;
    const uint64_t now = SDL_GetTicksNS();
    if (g_back) { g_back = 0; since = now; }
    return input_escape() || (since && now - since < BACK_NS) ? input_bit(state_read().playing ? IN_START : IN_CROSS) : 0;
}

/* What a prompt of the system's is shown on: an NSWindow, NULL if hidden; elsewhere SDL's window. */
static void *prompt_window(void) {
#if defined(__APPLE__) && !defined(PORT_IOS)
    return getenv("MEGPOID_HIDDEN") ? NULL : SDL_GetPointerProperty(SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
#else
    return g_window;
#endif
}

static void mouse(float x, float y, int pressed) {
    const float d = SDL_GetWindowPixelDensity(g_window);
    x *= d;
    y *= d;
    if (osk_mouse(x, y, pressed)) return;
    if (dialog_is_open()) dialog_mouse(x, y, pressed);
    else if (menu_is_open()) menu_mouse(x, y, pressed);
    else if (ranks_is_open()) ranks_mouse(x, y, pressed);
    else lobby_mouse(x, y, pressed);
}

static void wheel(float up) { if (menu_is_open()) menu_wheel(up); else if (ranks_is_open()) ranks_wheel(up); else lobby_wheel(up); }

/* A finger drawn over the settings scrolls them. */
static void drag(const SDL_Event *e, int h) {
    static float moved;
    if (e->type == SDL_EVENT_FINGER_DOWN) moved = 0;
    if (e->type != SDL_EVENT_FINGER_MOTION || (!menu_is_open() && !lobby_is_open() && !ranks_is_open())) return;
    moved += e->tfinger.dy * (float)h;
    const float row = (float)h * 32 / 544;
    for (; moved > row; moved -= row) wheel(1);
    for (; moved < -row; moved += row) wheel(-1);
}

static atomic_int g_hidden;

void window_wait_shown(void) { while (atomic_load(&g_hidden)) SDL_Delay(20); }

/* A phone shows something else: a song waits for the player, and then the whole game does. */
static bool SDLCALL on_away(void *arg, SDL_Event *e) {
    (void)arg;
    if (e->type == SDL_EVENT_DID_ENTER_BACKGROUND) atomic_store(&g_hidden, 1);
    if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND || e->type == SDL_EVENT_TERMINATING) atomic_store(&g_hidden, 0);
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND && state_read().playing) {
        psp_ctrl_set(input_bit(IN_START), 128, 128);
        SDL_Delay((Uint32)(PAUSE_NS / 1000000));
        psp_ctrl_set(0, 128, 128);
    }
    return true;
}

#ifdef MEGPOID_PLAYER
int window_setup(void) {
    int w = 0, h = 0;
    setup_open();
    const double start = now_seconds();
    while (setup_is_open()) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (setup_event(&e)) continue;
            const float d = SDL_GetWindowPixelDensity(g_window);
            switch (e.type) {
            case SDL_EVENT_QUIT: return 0;
            case SDL_EVENT_KEY_DOWN: if (e.key.scancode == SDL_SCANCODE_F2 && !e.key.repeat) script_command(SCRIPT_LANGUAGE); break;
            case SDL_EVENT_MOUSE_MOTION: setup_mouse(e.motion.x * d, e.motion.y * d, 0); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: if (e.button.button == SDL_BUTTON_LEFT) setup_mouse(e.button.x * d, e.button.y * d, 1); break;
            }
            input_event(&e);
        }
        uint8_t ax, ay;
        const uint32_t held = input_held(&ax, &ay) | input_held_plain() | (input_escape() ? input_bit(IN_CROSS) : 0) | script_buttons(now_seconds() - start);
        if (script_command(0) & SCRIPT_LANGUAGE) text_switch();
        setup_step(held, g_window);
        if (setup_quit()) return 0;
        int nw, nh;
        size_now(&nw, &nh);
        if ((nw != w || nh != h) && g_gpu) render_resized(nw, nh);
        w = nw;
        h = nh;
        apply(w, h);
        setup_draw(w, h);
        script_shoot(now_seconds() - start);
        if (!g_gpu) show_software(w, h);
        SDL_Delay(16);
    }
    setup_draw(w, h);                   /* takes itself away */
    input_let_go();
    return 1;
}
#endif

int window_step(uint32_t scripted_buttons) {
    SDL_Event e;
    static int w, h;
    static uint64_t started;
    const uint64_t now = SDL_GetTicksNS();
    if (!started) { started = now; SDL_AddEventWatch(on_away, NULL); }
    const int covered = lobby_is_open() || ranks_is_open() || menu_is_open() || dialog_is_open() || osk_is_open();
    while (SDL_PollEvent(&e)) {
        if (osk_event(&e) || touch_event(&e, covered)) continue;
        drag(&e, h);
        switch (e.type) {
        case SDL_EVENT_QUIT: return 0;
        case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat || osk_is_open()) break;
            if (e.key.scancode == SDL_SCANCODE_AC_BACK) g_back = 1;
            if (e.key.scancode == SDL_SCANCODE_F11) settings_set(SET_FULLSCREEN, !settings_get(SET_FULLSCREEN));
            if (e.key.scancode == SDL_SCANCODE_F2) script_command(SCRIPT_LANGUAGE);
            break;
        /* The window's own button does it too. */
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: if (!settings_get(SET_FULLSCREEN) && now - started > 2000000000ull) settings_set(SET_FULLSCREEN, 1); break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: if (settings_get(SET_FULLSCREEN) && now - started > 2000000000ull) settings_set(SET_FULLSCREEN, 0); break;
        case SDL_EVENT_MOUSE_MOTION: mouse(e.motion.x, e.motion.y, 0); break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: if (e.button.button == SDL_BUTTON_LEFT) mouse(e.button.x, e.button.y, 1); break;
        case SDL_EVENT_MOUSE_WHEEL: wheel(e.wheel.y); break;
        }
        input_event(&e);
    }
    look_if_seen();
    pace_display(window_refresh());
    const int did = script_command(0);
    if (did & SCRIPT_LANGUAGE) { text_switch(); menu_notice("Language: English", "言語：日本語"); }

    uint8_t ax = 128, ay = 128;
    uint32_t held = input_held(&ax, &ay) | touch_held() | scripted_buttons | (osk_is_open() ? 0 : back());
    const uint32_t really = held | input_held_plain();
    bench_step_main();
    if (!menu_is_open() || dialog_is_open() || osk_is_open()) menu_step(~0u);        /* what is held then is not for it */
    else {
        menu_step(really);
        if (!menu_is_open()) input_let_go();
        held = 0;
        ax = ay = 128;
    }
    if (osk_is_open() || dialog_is_open()) lobby_step(~0u);
    else {
        const int over = lobby_is_open();
        lobby_step(over ? really : held);
        if (over) { held = 0; ax = ay = 128; }
    }
    if (osk_is_open() || dialog_is_open()) ranks_step(~0u);
    else if (ranks_is_open()) { ranks_step(really); held = 0; ax = ay = 128; }
    /* What closed a dialog is not the game's until it is let go of. */
    static uint32_t used;
    const int asked = dialog_is_open();
    dialog_step(dialog_is_open() ? really : held);      /* the button that has just opened it is held, whoever it was for */
    if (asked || dialog_is_open()) { used = ~0u; ax = ay = 128; }
    used &= held;
    held &= ~used;
    osk_step(prompt_window(), input_held_pad());
    if (osk_is_open()) { held = 0; ax = ay = 128; }
    psp_ctrl_set(held, ax, ay);
    if (menu_quit()) return 0;

    if (now >= g_next_frame) {
        int nw, nh;
        size_now(&nw, &nh);
        if (nw != w || nh != h) {
            w = nw;
            h = nh;
            if (g_gpu) render_resized(w, h);
        }
        apply(w, h);
        menu_draw(w, h);
        lobby_draw(w, h);
        ranks_draw(w, h);
        dialog_draw(w, h);
        osk_draw(w, h);
        touch_draw(g_window, w, h, lobby_is_open() || ranks_is_open() || menu_is_open() || dialog_is_open() || osk_is_open());
        if (!g_gpu) show_software(w, h);
        g_next_frame = now + FRAME_NS;
    }
    SDL_Delay(1);   /* the buttons are read about a thousand times a second */
    return 1;
}
