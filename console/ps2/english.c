/* See english.h. */
#include "english.h"
#include "../rt/rt.h"
#include <malloc.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <pthread.h>
#include "settings.h"

/* ---- the text: the other versions' own, with what it needs of them */
int rt_english;
int settings_get(setting which) { return which == SET_LANGUAGE ? rt_english : 0; }
float art_text_width(const char *sjis, int bytes, int cap) { (void)sjis; (void)bytes; (void)cap; return 0; }     /* of letters drawn larger */
static void call_game(uint32_t routine);
#define MEGPOID_CONSOLE
#define psp_call_from_host call_game
#define pthread_mutex_lock(lock) ((void)(lock))         /* one thread at a time is here: see rt_hook_c */
#define pthread_mutex_unlock(lock) ((void)(lock))
#include "../../src/host/text.c"
#undef psp_call_from_host

extern const uint32_t game_hooks[], game_at[];          /* game.s: where each hooked routine goes on; and, on a PS2, where some of the PSP's are here */
#ifdef __3DS__
static void call_game(uint32_t routine) { psp_call_from_host(routine); }
#else
static void call_game(uint32_t routine) {
    if (routine == STRING_PRINT) psp_cpu.r[5] -= RT_SHIFT;
    for (const uint32_t *a = game_at; *a; a += 2) if (*a == routine) { psp_call_from_host(a[1]); return; }
    rt_stop("a routine of the game's is not there");
}
#endif

/* The program is about to run one of its text routines: gives where it goes on, or 0 if there is nothing left to do.
 * No other thread runs meanwhile. The order is that of HOOKS in console/to_ee.py. */
uint32_t rt_hook_c(uint32_t n) {
    static int (*const HOOK[])(void) = { text_on_print, text_on_print, text_on_measure, text_on_clear, text_on_destroy, text_on_pictured };
    const int was = psp_threadman_intr_suspend();
    const int done = HOOK[n]();
    psp_threadman_intr_resume((uint32_t)was);
    return done ? 0 : game_hooks[n];
}

void english_frame(void) {
    const int was = psp_threadman_intr_suspend();
    text_frame();
    psp_threadman_intr_resume((uint32_t)was);
}

/* ---- the pictures */
typedef struct { uint32_t sum, all, bytes, at, unit; } swap;
extern const uint8_t game_pieces[];         /* pictures.s, by console/tools/pictures.c */
extern const swap game_swaps[];
extern const uint32_t game_swap_count;

void *english_picture(const void *px, uint32_t bytes) {
    if (!rt_english) return NULL;
    for (uint32_t n = 256; n <= 65536; n *= 2) {        /* the game may take a picture for a larger one, or a part of it */
        if (n * 4 < bytes || n > bytes * 4) continue;
        const uint32_t sum = look(px, n, 32);
        for (uint32_t i = 0; i < game_swap_count; i++) {
            const swap *s = &game_swaps[i];
            if (s->sum != sum || s->bytes != n || s->all != look(px, n, ~0u)) continue;
            const uint32_t size = n > bytes ? n : bytes;
            uint8_t *const out = memalign(64, size);
            if (!out) return NULL;
            memcpy(out, px, size);
            const uint8_t *p = game_pieces + s->at;
            for (uint8_t *o = out, *e = out + n; o < e; ) {
                const uint32_t k = *p++, many = (k & 63) + 1;
                if (k < 0x80) { o += (k << 8 | *p++) * s->unit; continue; }
                if (k & 0x40) { memcpy(o, p, many * s->unit); p += many * s->unit; o += many * s->unit; continue; }
                for (uint32_t q = 0; q < many; q++, o += s->unit) memcpy(o, p, s->unit);
                p += s->unit;
            }
            return out;
        }
    }
    return NULL;
}
