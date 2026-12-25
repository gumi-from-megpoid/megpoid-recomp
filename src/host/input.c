#include "input.h"
#include "settings.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADS 8
#define STICK_DEADZONE 8000
#define TRIGGER_HELD 12000
#define TRIGGER 100          /* a trigger as if it were a button: this and its axis */

static const uint32_t PSP[IN_COUNT] = { 0x10, 0x40, 0x80, 0x20, 0x2000, 0x4000, 0x8000, 0x1000, 0x100, 0x200, 0x8, 0x1 };
static const char *const NAME[IN_COUNT] = { "up", "down", "left", "right", "circle", "cross", "square", "triangle", "l", "r", "start", "select" };

static const int FIRST[2][IN_COUNT] = {
    { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_A, SDL_SCANCODE_S,
      SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_RETURN, SDL_SCANCODE_BACKSPACE },
    /* By position, as on the PSP: its Circle is the right button of any controller. */
    { SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
      SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
      SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK },
};

static int g_bind[2][IN_COUNT];
static SDL_Gamepad *g_pad[PADS];
static SDL_Gamepad *g_last;              /* the one used last */
#ifdef PORT_PHONE
#define ALONE KIND_TOUCH         /* what there is without a controller */
#else
#define ALONE KIND_KEYBOARD
#endif
static atomic_int g_device = ALONE;
static atomic_uint g_changes;
static int g_capture = -1, g_capture_pad;
static uint32_t g_swallow;               /* buttons that must be let go of before the game sees them */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static input_sign g_sign[5][IN_COUNT];   /* by kind */

/* ---- names ---------------------------------------------------------------- */

static input_kind_t kind_of(SDL_Gamepad *pad) {
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return KIND_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return KIND_NINTENDO;
    default: return KIND_XBOX;           /* what other makers print on theirs */
    }
}

static input_sign text_sign(const char *s) {
    input_sign v = { SIGN_TEXT, "" };
    snprintf(v.text, sizeof v.text, "%s", s);
    return v;
}

static input_sign pad_sign(int b, input_kind_t kind) {
    static const char *const X[3][15] = {   /* by kind, from SDL_GAMEPAD_BUTTON_SOUTH */
        { "", "", "", "", "SHARE", "PS", "OPTIONS", "L3", "R3", "L1", "R1" },
        { "A", "B", "X", "Y", "VIEW", "GUIDE", "MENU", "LS", "RS", "LB", "RB" },
        { "B", "A", "Y", "X", "\xE2\x88\x92", "HOME", "+", "LS", "RS", "L", "R" },
    };
    static const char *const T[3][2] = { { "L2", "R2" }, { "LT", "RT" }, { "ZL", "ZR" } };
    static const input_symbol SHAPE[4] = { SIGN_CROSS, SIGN_CIRCLE, SIGN_SQUARE, SIGN_TRIANGLE };
    if (b < 0) return text_sign("-");
    if (b >= TRIGGER) return text_sign(T[kind][b - TRIGGER == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER]);
    if (kind == KIND_PLAYSTATION && b < 4) return (input_sign){ SHAPE[b], "" };
    if (b < 11) return text_sign(X[kind][b]);
    switch (b) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return (input_sign){ SIGN_UP, "" };
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return (input_sign){ SIGN_DOWN, "" };
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return (input_sign){ SIGN_LEFT, "" };
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return (input_sign){ SIGN_RIGHT, "" };
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return text_sign("PAD");
    case SDL_GAMEPAD_BUTTON_MISC1: return text_sign("MISC");
    default: { char s[12]; snprintf(s, sizeof s, "P%d", b - SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1 + 1); return text_sign(s); }
    }
}

static input_sign key_sign(int code) {
    static const struct { int code; const char *name; } SHORT[] = {
        { SDL_SCANCODE_RETURN, "Enter" }, { SDL_SCANCODE_BACKSPACE, "Bksp" }, { SDL_SCANCODE_ESCAPE, "Esc" }, { SDL_SCANCODE_SPACE, "Space" },
        { SDL_SCANCODE_LSHIFT, "LShift" }, { SDL_SCANCODE_RSHIFT, "RShift" }, { SDL_SCANCODE_LCTRL, "LCtrl" }, { SDL_SCANCODE_RCTRL, "RCtrl" },

#ifdef __APPLE__
        { SDL_SCANCODE_LALT, "LOpt" }, { SDL_SCANCODE_RALT, "ROpt" }, { SDL_SCANCODE_LGUI, "LCmd" }, { SDL_SCANCODE_RGUI, "RCmd" },
#elif defined(_WIN32)
        { SDL_SCANCODE_LALT, "LAlt" }, { SDL_SCANCODE_RALT, "RAlt" }, { SDL_SCANCODE_LGUI, "LWin" }, { SDL_SCANCODE_RGUI, "RWin" },
#else
        { SDL_SCANCODE_LALT, "LAlt" }, { SDL_SCANCODE_RALT, "RAlt" }, { SDL_SCANCODE_LGUI, "LSuper" }, { SDL_SCANCODE_RGUI, "RSuper" },
#endif
        { SDL_SCANCODE_CAPSLOCK, "Caps" }, { SDL_SCANCODE_DELETE, "Del" }, { SDL_SCANCODE_PAGEUP, "PgUp" }, { SDL_SCANCODE_PAGEDOWN, "PgDn" } };
    if (code <= 0) return text_sign("-");
    switch (code) {
    case SDL_SCANCODE_UP: return (input_sign){ SIGN_UP, "" };
    case SDL_SCANCODE_DOWN: return (input_sign){ SIGN_DOWN, "" };
    case SDL_SCANCODE_LEFT: return (input_sign){ SIGN_LEFT, "" };
    case SDL_SCANCODE_RIGHT: return (input_sign){ SIGN_RIGHT, "" };
    }
    for (size_t i = 0; i < SDL_arraysize(SHORT); i++) if (SHORT[i].code == code) return text_sign(SHORT[i].name);
    const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)code, SDL_KMOD_NONE, false));
    if (!strncmp(name, "Keypad ", 7)) name += 7;
    return text_sign(*name ? name : SDL_GetScancodeName((SDL_Scancode)code));
}

input_sign input_sign_touch(input_button b) {
    static const input_symbol SHAPE[8] = { SIGN_UP, SIGN_DOWN, SIGN_LEFT, SIGN_RIGHT, SIGN_CIRCLE, SIGN_CROSS, SIGN_SQUARE, SIGN_TRIANGLE };
    static const char *const TEXT[] = { "L", "R", "START", "SELECT" };
    return b <= IN_TRIANGLE ? (input_sign){ SHAPE[b], "" } : text_sign(TEXT[b - IN_L]);
}

/* The names are asked for from other threads, SDL is not. */
static void rename_all(void) {
    pthread_mutex_lock(&g_lock);
    for (int b = 0; b < IN_COUNT; b++) {
        for (int k = 0; k < 3; k++) g_sign[k][b] = pad_sign(g_bind[1][b], (input_kind_t)k);
        g_sign[KIND_KEYBOARD][b] = key_sign(g_bind[0][b]);
        g_sign[KIND_TOUCH][b] = input_sign_touch((input_button)b);
    }
    pthread_mutex_unlock(&g_lock);
    atomic_fetch_add(&g_changes, 1);
}

input_kind_t input_kind(void) {
    const int chosen = settings_get(SET_ICONS);
    const input_kind_t used = (input_kind_t)atomic_load(&g_device);
    return chosen ? (input_kind_t)(chosen - 1) : used == KIND_TOUCH ? KIND_PLAYSTATION : used;
}

input_sign input_sign_of(input_button b) {
    const input_kind_t k = !settings_get(SET_ICONS) && input_touching() ? KIND_TOUCH : input_kind();
    pthread_mutex_lock(&g_lock);
    const input_sign s = g_sign[k][b];
    pthread_mutex_unlock(&g_lock);
    return s;
}

unsigned input_changes(void) { return atomic_load(&g_changes); }

const char *input_pad_name(void) {
    const char *name = g_last ? SDL_GetGamepadName(g_last) : NULL;
    return name ? name : "";
}

input_kind_t input_pad_kind(void) { return g_last ? kind_of(g_last) : KIND_XBOX; }

/* ---- bindings -------------------------------------------------------------- */

static void save(void) {
    for (int pad = 0; pad < 2; pad++) {
        char all[512] = "";
        int n = 0;
        for (int b = 0; b < IN_COUNT; b++) n += snprintf(all + n, sizeof all - (size_t)n, "%s%s:%d", b ? " " : "", NAME[b], g_bind[pad][b]);
        settings_set_text(pad ? "controller" : "keyboard", all);
    }
}

void input_start(void) {
    memcpy(g_bind, FIRST, sizeof g_bind);
    for (int pad = 0; pad < 2; pad++) {
        char all[512];
        settings_text(pad ? "controller" : "keyboard", all, sizeof all);
        for (char *p = strtok(all, " "); p; p = strtok(NULL, " ")) {
            char *colon = strchr(p, ':');
            if (!colon) continue;
            *colon = 0;
            const int v = atoi(colon + 1);
            const int most = pad ? TRIGGER + SDL_GAMEPAD_AXIS_COUNT : SDL_SCANCODE_COUNT;
            for (int b = 0; b < IN_COUNT; b++) if (!strcmp(NAME[b], p) && v >= -1 && v < most) g_bind[pad][b] = v;
        }
    }
#ifdef PORT_PHONE      /* until a controller is used */
    atomic_store(&g_device, KIND_TOUCH);
#endif
    const char *kind = getenv("MEGPOID_DEVICE");        /* for tests: which device seems to be in use */
    if (kind) atomic_store(&g_device, SDL_clamp(atoi(kind), 0, KIND_TOUCH));
    rename_all();
}

input_sign input_binding(input_button b, int pad) {
    return pad ? pad_sign(g_bind[1][b], input_pad_kind()) : key_sign(g_bind[0][b]);
}

void input_capture(input_button b, int pad) { g_capture = b; g_capture_pad = pad; }
int  input_capturing(void) { return g_capture >= 0; }
void input_capture_stop(void) { g_capture = -1; }

static void bind(int pad, int code) {
    int *all = g_bind[pad];
    const int had = all[g_capture];
    for (int b = 0; b < IN_COUNT; b++) if (all[b] == code) all[b] = had;
    all[g_capture] = code;
    g_capture = -1;
    save();
    rename_all();
}

void input_reset(void) {
    memcpy(g_bind, FIRST, sizeof g_bind);
    save();
    rename_all();
}

/* ---- events ---------------------------------------------------------------- */

static void use(input_kind_t kind) { if (atomic_exchange(&g_device, (int)kind) != (int)kind) atomic_fetch_add(&g_changes, 1); }

void input_touched(void) { use(KIND_TOUCH); }
int  input_touching(void) { return atomic_load(&g_device) == KIND_TOUCH; }

static SDL_Gamepad *pad_of(SDL_JoystickID id) {
    for (int i = 0; i < PADS; i++) if (g_pad[i] && SDL_GetGamepadID(g_pad[i]) == id) return g_pad[i];
    return NULL;
}

/* A button of a controller, triggers among them, was pressed. */
static void pressed(SDL_JoystickID id, int code) {
    SDL_Gamepad *pad = pad_of(id);
    if (!pad) return;
    if (pad != g_last) { g_last = pad; atomic_fetch_add(&g_changes, 1); }
    use(kind_of(pad));
    if (g_capture >= 0 && g_capture_pad) { bind(1, code); g_swallow = ~0u; }
}

void input_event(const SDL_Event *e) {
    static uint8_t pulled[PADS][2];
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        for (int i = 0; i < PADS && !pad_of(e->gdevice.which); i++)
            if (!g_pad[i] && (g_pad[i] = SDL_OpenGamepad(e->gdevice.which))) {
                g_last = g_pad[i];
                use(kind_of(g_last));
                fprintf(stderr, "input: %s\n", input_pad_name());
            }
        return;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (int i = 0; i < PADS; i++)
            if (g_pad[i] && SDL_GetGamepadID(g_pad[i]) == e->gdevice.which) {
                if (g_last == g_pad[i]) g_last = NULL;
                SDL_CloseGamepad(g_pad[i]);
                g_pad[i] = NULL;
            }
        for (int i = 0; i < PADS && !g_last; i++) g_last = g_pad[i];
        use(g_last ? kind_of(g_last) : ALONE);
        return;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: pressed(e->gbutton.which, e->gbutton.button); return;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const int side = e->gaxis.axis - SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
        if (side < 0 || side > 1) return;
        for (int i = 0; i < PADS; i++) {
            if (!g_pad[i] || SDL_GetGamepadID(g_pad[i]) != e->gaxis.which) continue;
            const uint8_t was = pulled[i][side];
            pulled[i][side] = e->gaxis.value > (was ? TRIGGER_HELD / 2 : TRIGGER_HELD);
            if (pulled[i][side] && !was) pressed(e->gaxis.which, TRIGGER + e->gaxis.axis);
        }
        return;
    }
    case SDL_EVENT_KEYMAP_CHANGED: rename_all(); return;
    case SDL_EVENT_KEY_DOWN:
        if (e->key.repeat || e->key.mod & SDL_KMOD_GUI) return;
        if (e->key.scancode == SDL_SCANCODE_AC_BACK || e->key.scancode == SDL_SCANCODE_VOLUMEUP || e->key.scancode == SDL_SCANCODE_VOLUMEDOWN) return;     /* a phone's */
        /* F2 and F11 do the same in every layout. */
        if (e->key.scancode == SDL_SCANCODE_F2 || e->key.scancode == SDL_SCANCODE_F11) return;
        use(KIND_KEYBOARD);
        if (g_capture >= 0) {
            if (!g_capture_pad) { bind(0, e->key.scancode); g_swallow = ~0u; }
            else if (e->key.scancode == SDL_SCANCODE_ESCAPE) { g_capture = -1; g_swallow = ~0u; }
        }
        return;
    default: return;
    }
}

uint32_t input_held_pad(void) {
    uint32_t held = 0;
    for (int i = 0; i < PADS; i++)
        for (int b = 0; g_pad[i] && b < IN_COUNT; b++) {
            const int code = g_bind[1][b];
            if (code >= TRIGGER ? SDL_GetGamepadAxis(g_pad[i], (SDL_GamepadAxis)(code - TRIGGER)) > TRIGGER_HELD
                                : code >= 0 && SDL_GetGamepadButton(g_pad[i], (SDL_GamepadButton)code)) held |= PSP[b];
        }
    return held;
}

uint32_t input_held(uint8_t *stick_x, uint8_t *stick_y) {
    uint32_t held = input_held_pad();
    if (!(SDL_GetModState() & SDL_KMOD_GUI)) {          /* those are shortcuts */
        int keys = 0;
        const bool *down = SDL_GetKeyboardState(&keys);
        for (int b = 0; b < IN_COUNT; b++) if (g_bind[0][b] > 0 && g_bind[0][b] < keys && down[g_bind[0][b]]) held |= PSP[b];
    }
    int64_t furthest = (int64_t)STICK_DEADZONE * STICK_DEADZONE;
    for (int i = 0; i < PADS; i++) {
        if (!g_pad[i]) continue;
        const int x = SDL_GetGamepadAxis(g_pad[i], SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(g_pad[i], SDL_GAMEPAD_AXIS_LEFTY);
        const int64_t far = (int64_t)x * x + (int64_t)y * y;
        if (far > furthest) {
            furthest = far;
            *stick_x = (uint8_t)((x + 32768) >> 8);
            *stick_y = (uint8_t)((y + 32768) >> 8);
        }
    }
    g_swallow &= held;
    return held & ~g_swallow;
}

uint32_t input_bit(input_button b) { return PSP[b]; }

int input_escape(void) {
    for (int b = 0; b < IN_COUNT; b++) if (g_bind[0][b] == SDL_SCANCODE_ESCAPE) return 0;
    return SDL_GetKeyboardState(NULL)[SDL_SCANCODE_ESCAPE];
}

void input_let_go(void) { g_swallow = ~0u; }

uint32_t input_held_plain(void) {
    static const struct { int key, pad; input_button b; } FIXED[] = {
        { SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP, IN_UP }, { SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN, IN_DOWN },
        { SDL_SCANCODE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT, IN_LEFT }, { SDL_SCANCODE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, IN_RIGHT },
        { SDL_SCANCODE_RETURN, SDL_GAMEPAD_BUTTON_EAST, IN_CIRCLE }, { SDL_SCANCODE_ESCAPE, SDL_GAMEPAD_BUTTON_SOUTH, IN_CROSS },
        { SDL_SCANCODE_PAGEUP, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, IN_L }, { SDL_SCANCODE_PAGEDOWN, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, IN_R } };
    uint32_t held = 0;
    const bool *down = SDL_GetKeyboardState(NULL);
    for (size_t i = 0; i < SDL_arraysize(FIXED); i++) {
        if (down[FIXED[i].key]) held |= PSP[FIXED[i].b];
        for (int p = 0; p < PADS; p++) if (g_pad[p] && SDL_GetGamepadButton(g_pad[p], (SDL_GamepadButton)FIXED[i].pad)) held |= PSP[FIXED[i].b];
    }
    return held;
}
