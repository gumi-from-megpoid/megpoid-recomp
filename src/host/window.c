#include "window.h"
#include "art.h"
#include "input.h"
#include "menu.h"
#include "render.h"
#include "screen.h"
#include "script.h"
#include "settings.h"
#include "state.h"
#include "text.h"

#include <psprecomp/hle.h>

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#define W SCREEN_W
#define H SCREEN_H
#define FRAME_NS (1000000000ull / 60)
#define PAUSE_NS 120000000ull          /* how long Start is held to pause a song */

static SDL_Window *g_window;
static int g_metal;                    /* else SDL shows what the software renderer drew */
static SDL_Renderer *g_renderer;
static SDL_Texture *g_texture, *g_over[OVERLAYS];
static SDL_FRect g_over_at[OVERLAYS];
static uint64_t g_next_frame, g_pause_until;

static int open_metal(const char *title, int scale) {
#ifdef __APPLE__
    const int hidden = getenv("MEGPOID_HIDDEN") != NULL;
    g_window = SDL_CreateWindow(title, W * scale, H * scale,
                                SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!g_window) return -1;
    SDL_SetWindowMinimumSize(g_window, W, H);
    SDL_MetalView view = SDL_Metal_CreateView(g_window);
    void *layer = view ? SDL_Metal_GetLayer(view) : NULL;
    int w = W * scale * 2, h = H * scale * 2;
    if (!hidden) SDL_GetWindowSizeInPixels(g_window, &w, &h);
    const char *size = getenv("MEGPOID_SIZE");      /* for tests, with a hidden window: 1920x1080 */
    if (hidden && size) sscanf(size, "%dx%d", &w, &h);
    if (layer && render_open(layer, hidden, w, h) == 0) return 0;
    if (view) SDL_Metal_DestroyView(view);
    SDL_DestroyWindow(g_window);
    g_window = NULL;
#else
    (void)title; (void)scale;
#endif
    return -1;
}

int window_open(const char *title, int scale, int software) {
    SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) goto failed;
    if (!software) {
        if (open_metal(title, scale) == 0) return g_metal = 1;
        fprintf(stderr, "window: no Metal: using the software renderer\n");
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
#ifdef __APPLE__
    if (g_metal) { render_overlay(slot, px, x, y, w, h); return; }
#endif
    if (g_over[slot]) SDL_DestroyTexture(g_over[slot]);
    g_over[slot] = px ? SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h) : NULL;
    if (!g_over[slot]) return;
    SDL_UpdateTexture(g_over[slot], NULL, px, w * 4);
    SDL_SetTextureBlendMode(g_over[slot], SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    g_over_at[slot] = (SDL_FRect){ (float)x, (float)y, (float)w, (float)h };
}

void window_open_folder(const char *path) {
    char full[1100], url[4096] = "file://";
    size_t n = strlen(url);
    if (!realpath(path, full)) return;
    for (const char *p = full; *p && n < sizeof url - 4; p++)
        n += (size_t)snprintf(url + n, sizeof url - n, SDL_isalnum(*p) || strchr("/-_.~", *p) ? "%c" : "%%%02X", (uint8_t)*p);
    if (!SDL_OpenURL(url)) fprintf(stderr, "window: %s\n", SDL_GetError());
}

const char *window_renderer(void) {
    static char name[96];
#ifdef __APPLE__
    if (g_metal) { snprintf(name, sizeof name, "Metal, %s", render_device()); return name; }
#endif
    snprintf(name, sizeof name, "Software");
    return name;
}

float window_refresh(void) {
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
    return m && m->refresh_rate > 0 ? m->refresh_rate : 60;
}

static void size_now(int *w, int *h) {
    if (g_metal && getenv("MEGPOID_HIDDEN")) {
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
        const int fill = settings_get(SET_ASPECT), fw = fill ? w : SDL_min(w, h * W / H), fh = fill ? h : SDL_min(h, w * H / W);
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

static void toggle_menu(void) {
    /* A song waits for nobody: it is paused the way the player would. */
    if (!menu_is_open() && state_read().playing) g_pause_until = SDL_GetTicksNS() + PAUSE_NS;
    menu_toggle();
    input_let_go();
}

int window_step(uint32_t scripted_buttons) {
    SDL_Event e;
    static int w, h;
    static uint64_t started;
    const uint64_t now = SDL_GetTicksNS();
    if (!started) started = now;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT: return 0;
        case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat) break;
            if (e.key.scancode == SDL_SCANCODE_F11) settings_set(SET_FULLSCREEN, !settings_get(SET_FULLSCREEN));
            if (e.key.scancode == SDL_SCANCODE_F2) script_command(SCRIPT_LANGUAGE);
            break;
        /* The window's own button does it too. */
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: if (!settings_get(SET_FULLSCREEN) && now - started > 2000000000ull) settings_set(SET_FULLSCREEN, 1); break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: if (settings_get(SET_FULLSCREEN) && now - started > 2000000000ull) settings_set(SET_FULLSCREEN, 0); break;
        case SDL_EVENT_MOUSE_MOTION: { const float d = SDL_GetWindowPixelDensity(g_window); menu_mouse(e.motion.x * d, e.motion.y * d, 0); break; }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button == SDL_BUTTON_LEFT) { const float d = SDL_GetWindowPixelDensity(g_window); menu_mouse(e.button.x * d, e.button.y * d, 1); }
            break;
        case SDL_EVENT_MOUSE_WHEEL: menu_wheel(e.wheel.y); break;
        }
        if (input_event(&e)) toggle_menu();
    }
    const int did = script_command(0);
    if (did & SCRIPT_LANGUAGE) { text_switch(); menu_notice("Language: English", "言語：日本語"); }
    if (did & SCRIPT_MENU) toggle_menu();

    uint8_t ax = 128, ay = 128;
    uint32_t held = input_held(&ax, &ay) | scripted_buttons;
    if (menu_is_open()) {
        menu_step(held | input_held_plain());
        if (!menu_is_open()) input_let_go();
        held = 0;
        ax = ay = 128;
    }
    if (now < g_pause_until) held = input_bit(IN_START);
    psp_ctrl_set(held, ax, ay);
    if (menu_quit()) return 0;

    if (now >= g_next_frame) {
        int nw, nh;
        size_now(&nw, &nh);
        if (nw != w || nh != h) {
            w = nw;
            h = nh;
#ifdef __APPLE__
            if (g_metal) render_resized(w, h);
#endif
        }
        apply(w, h);
        menu_draw(w, h);
        if (!g_metal) show_software(w, h);
        g_next_frame = now + FRAME_NS;
    }
    SDL_Delay(1);   /* the buttons are read about a thousand times a second */
    return 1;
}
