#include "settings.h"
#include "pace.h"
#include "../port/port.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const setting_kind SETTINGS[SET_COUNT] = {
    [SET_RESOLUTION]  = { "resolution", 0, 9 },
    [SET_SUPERSAMPLE] = { "supersample", 0, 2 },
    [SET_MSAA]        = { "msaa", 2, 4 },
    [SET_FPS]         = { "frame_rate", RATE_60, RATES },
    [SET_SMOOTH]      = { "smooth_motion", 1, 2 },
    [SET_VSYNC]       = { "vsync", 1, 2 },
    [SET_FILTER]      = { "texture_filter", 2, 3 },
    [SET_GRAPHICS]    = { "graphics", 1, 2 },
    [SET_ASPECT]         = { "aspect", 0, 3 },
    [SET_FULLSCREEN]     = { "fullscreen", 0, 2 },
    [SET_SHOW_FPS]       = { "show_fps", 0, 2 },
    [SET_ICONS]          = { "button_icons", 0, 5 },
    [SET_DISCORD]        = { "discord", 1, 2 },
    [SET_SCORES]         = { "upload_scores", 0, 2 },
    [SET_LANGUAGE]       = { "language", 0, 2 },
    [SET_DUMP]           = { "dump_textures", 0, 2 },
    [SET_UNLOCK]         = { "unlock_all", 0, 2 },
    [SET_LYRICS]         = { "lyrics", 0, 3 },
    [SET_SUBTITLES]      = { "subtitles", 1, 2 },
    [SET_TOUCH]          = { "touch_buttons", 0, 3 },
    [SET_TOUCH_SIZE]     = { "touch_size", 1, 3 },
    [SET_TOUCH_ALPHA]    = { "touch_opacity", 1, 3 },
    [SET_FT_SHADER]      = { "ft_shader", 0, 2 },
    [SET_DIVA_SOUND]     = { "diva_note_sound", 0, 2 },
    [SET_UPDATE_SILENCE] = { "update_silence", 0, 2 },
    [SET_VOL_BGM]        = { "bgm_volume", 10, 11 },
    [SET_VOL_SE]         = { "se_volume", 10, 11 },
    [SET_VOL_GAME_SE]    = { "game_se_volume", 10, 11 },
    [SET_SONG_FIX]       = { "song_timing_fix", 1, 2 },
};

#define LINES 256
typedef struct { char key[64], value[512]; } line;

static atomic_int g_value[SET_COUNT];
static atomic_uint g_changes;
static int g_chosen[SET_COUNT], g_known[SET_COUNT];
static char g_dir[1024], g_path[1100];
static line g_line[LINES];
static int g_lines;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int within(setting s, int v) { return v < 0 || v >= SETTINGS[s].count ? SETTINGS[s].first : v; }

static setting named(const char *key, size_t n) {
    for (int i = 0; i < SET_COUNT; i++)
        if (strlen(SETTINGS[i].key) == n && !strncmp(SETTINGS[i].key, key, n)) return (setting)i;
    return SET_COUNT;
}

/* Written beside the old one and put in its place, so that a crash never leaves half a file. */
static void save(void) {
    char part[1120];
    make_dir(g_dir);
    snprintf(part, sizeof part, "%s.new", g_path);
    FILE *f = fopen(part, "w");
    if (!f) { fprintf(stderr, "settings: cannot write %s\n", part); return; }
    for (int i = 0; i < SET_COUNT; i++) fprintf(f, "%s=%d\n", SETTINGS[i].key, g_chosen[i]);
    for (int i = 0; i < g_lines; i++) fprintf(f, "%s=%s\n", g_line[i].key, g_line[i].value);
    const int bad = fflush(f) != 0 || ferror(f);
    if (fclose(f) != 0 || bad || replace_file(part, g_path) != 0) fprintf(stderr, "settings: cannot save %s\n", g_path);
}

static line *find(const char *key) {
    for (int i = 0; i < g_lines; i++) if (!strcmp(g_line[i].key, key)) return &g_line[i];
    return NULL;
}

static void keep(const char *key, const char *value) {
    line *l = find(key);
    if (!l && g_lines < LINES) l = &g_line[g_lines++];
    if (!l) return;
    snprintf(l->key, sizeof l->key, "%s", key);
    snprintf(l->value, sizeof l->value, "%s", value);
}

void settings_start(const char *data_dir) {
    char text[640];
    snprintf(g_dir, sizeof g_dir, "%s", data_dir);
    snprintf(g_path, sizeof g_path, "%s/settings.ini", data_dir);
    for (int i = 0; i < SET_COUNT; i++) { g_chosen[i] = SETTINGS[i].first; g_known[i] = 0; }
    FILE *f = fopen(g_path, "r");
    const int existed = f != NULL;
    while (f && fgets(text, sizeof text, f)) {
        text[strcspn(text, "\r\n")] = 0;
        char *eq = strchr(text, '=');
        if (!eq) continue;
        *eq = 0;
        const setting s = named(text, strlen(text));
        if (s < SET_COUNT) { g_chosen[s] = within(s, atoi(eq + 1)); g_known[s] = 1; }
        else keep(text, eq + 1);
    }
    if (f) fclose(f);
    if (!existed) save();
    for (int i = 0; i < SET_COUNT; i++) atomic_store(&g_value[i], g_chosen[i]);
    for (const char *p = getenv("MEGPOID_SET"); p && *p; ) {
        const size_t n = strcspn(p, "= ");
        const setting s = named(p, n);
        if (s < SET_COUNT && p[n] == '=') {
            atomic_store(&g_value[s], within(s, atoi(p + n + 1)));
            g_known[s] = 1;
        } else fprintf(stderr, "settings: no setting \"%.*s\"\n", (int)n, p);
        p += strcspn(p, " ");
        p += strspn(p, " ");
    }
}

int settings_get(setting which) { return atomic_load_explicit(&g_value[which], memory_order_relaxed); }

void settings_set(setting which, int value) {
    value = within(which, value);
    if (atomic_exchange(&g_value[which], value) == value) return;
    atomic_fetch_add(&g_changes, 1);
    pthread_mutex_lock(&g_lock);
    g_chosen[which] = value;
    save();
    pthread_mutex_unlock(&g_lock);
}

int settings_known(setting which) { return g_known[which]; }

void settings_first(setting which, int value) {
    if (g_known[which]) return;
    g_chosen[which] = within(which, value);
    atomic_store(&g_value[which], g_chosen[which]);
}

unsigned settings_changes(void) { return atomic_load(&g_changes); }

void settings_text(const char *key, char *out, int size) {
    pthread_mutex_lock(&g_lock);
    const line *l = find(key);
    snprintf(out, (size_t)size, "%s", l ? l->value : "");
    pthread_mutex_unlock(&g_lock);
}

void settings_set_text(const char *key, const char *value) {
    pthread_mutex_lock(&g_lock);
    line *l = find(key);
    if (*value) keep(key, value);
    else if (l) *l = g_line[--g_lines];
    save();
    pthread_mutex_unlock(&g_lock);
    atomic_fetch_add(&g_changes, 1);
}

const char *settings_data_dir(void) { return g_dir; }
