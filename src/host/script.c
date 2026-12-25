#include "script.h"
#include "screen.h"
#include "../port/port.h"

#include <psprecomp/hle.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PRESSES 4096
static struct { double from, to; uint32_t buttons; } g_press[MAX_PRESSES];
static int g_presses;
static double g_every, g_next;
static char g_dir[1100];

static uint32_t button(const char *name, size_t n) {
    static const struct { const char *name; uint32_t bit; } B[] = {
        { "select", 0x1 }, { "start", 0x8 }, { "up", 0x10 }, { "right", 0x20 }, { "down", 0x40 },
        { "left", 0x80 }, { "l", 0x100 }, { "r", 0x200 }, { "triangle", 0x1000 },
        { "circle", 0x2000 }, { "cross", 0x4000 }, { "square", 0x8000 },
        { "language", SCRIPT_LANGUAGE } };
    for (size_t i = 0; i < sizeof B / sizeof *B; i++)
        if (strlen(B[i].name) == n && !strncmp(B[i].name, name, n)) return B[i].bit;
    fprintf(stderr, "script: no button \"%.*s\"\n", (int)n, name);
    return 0;
}

void script_start(const char *data_dir) {
    const char *p = getenv("MEGPOID_KEYS"), *shots = getenv("MEGPOID_SHOTS");
    while (p && *p && g_presses < MAX_PRESSES) {
        char *end;
        const double from = strtod(p, &end);
        double to = from + 0.1;
        if (end == p) break;
        if (*end == '-') to = strtod(end + 1, &end);
        uint32_t b = 0;
        while (*end == ':' || *end == '+') {
            const size_t n = strcspn(++end, "+ ");
            b |= button(end, n);
            end += n;
        }
        g_press[g_presses].from = from;
        g_press[g_presses].to = to;
        g_press[g_presses++].buttons = b;
        p = end + strspn(end, " ");
    }
    if (shots && (g_every = strtod(shots, NULL)) > 0) {
        snprintf(g_dir, sizeof g_dir, "%s/shots", data_dir);
        make_dir(g_dir);
        const char *from = strchr(shots, '@');       /* 0.1@20: ten a second, from the 20th on */
        g_next = from ? strtod(from + 1, NULL) : g_every;
    }
}

uint32_t script_command(uint32_t add) {
    static uint32_t waiting;
    const uint32_t now = waiting;
    waiting = add ? waiting | add : 0;
    return now;
}

uint32_t script_buttons(double seconds) {
    uint32_t b = 0;
    for (int i = 0; i < g_presses; i++)
        if (seconds >= g_press[i].from && seconds < g_press[i].to) b |= g_press[i].buttons;
    static uint32_t was;
    if (b & ~was & SCRIPT_LANGUAGE) script_command(SCRIPT_LANGUAGE);
    was = b;
    return b & ~SCRIPT_LANGUAGE;
}

void script_shoot(double seconds) {
    if (g_every <= 0 || seconds < g_next) return;
    char path[1200];
    snprintf(path, sizeof path, "%s/%07.2f.ppm", g_dir, g_next);
    screen_save(path);
    g_next += g_every;
}

const char *script_typed(void) {
    static const char *left;
    static char now[256];
    static int begun;
    if (!begun) { left = getenv("MEGPOID_TYPE"); begun = 1; }
    if (!left) return NULL;
    const size_t n = strcspn(left, "|");
    snprintf(now, sizeof now, "%.*s", (int)n, left);
    left = left[n] ? left + n + 1 : NULL;
    return now;
}
