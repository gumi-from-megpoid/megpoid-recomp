/* Host for the Megpoid the Music# recompilation.
 *
 *   megpoid [<decrypted elf> <disc dir> [<data dir> [seconds]]]
 *   megpoid --setup         the page of the setup first, in a program that came without the game (src/setup)
 *
 * With nothing given they are looked for beside the program, and then where the player's data are: a folder
 * "game" with prepared.elf and disc in it.
 *
 * <disc dir> holds PSP_GAME; <data dir> receives what the game writes (saves go to ms/). With
 * [seconds] the run ends itself; 0 runs until the window is closed. Every run ends with a report
 * on stderr and the last frame in <data dir>/last_frame.ppm.
 *
 * Systems want the window on the process's first thread, so the game boots on another. */

#include "audio.h"
#include "discord.h"
#include "firmware.h"
#include "input.h"
#include "caption.h"
#include "link.h"
#include "lyric.h"
#include "menu.h"
#include "mods.h"
#include "osk.h"
#include "pace.h"
#include "save.h"
#include "preempt.h"
#include "screen.h"
#include "scroll.h"
#include "script.h"
#include "scores.h"
#include "settings.h"
#include "text.h"
#include "updater.h"
#include "window.h"
#include "../port/net.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/render.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MEGPOID_PLAYER
#include "code.h"
#include "../setup/job.h"
#else
void psp_recomp_register(void);   /* in the generated megpoid_register.c */
#endif

#define TITLE            "Megpoid the Music#"
#define RAM_BASE         0x08800000u   /* what a PSP gives to games */
#define RAM_END          0x0A000000u
#define LOADER_RESERVED  0x00001000u   /* psp_module_start keeps its thread block at RAM_BASE */
#define MODULE_SPAN      0x01800000u
#define START_STACK_SIZE 0x00040000u
#define HOST_STACK_SIZE  (64u << 20)   /* guest calls nest as host calls */
#define AUDIO_LEAD_US    46000u

static int g_gpu;                    /* the GPU draws */
static const char *g_elf, *g_disc, *g_data;
static atomic_int g_failed;            /* why the game stopped by itself, as an exit code */
static atomic_uint g_missed_address;

static void report(const char *why) {
    fprintf(stderr, "\n==== report: %s ====\n", why);
    fprintf(stderr, "vblanks %llu  flips %llu  ge commands %llu  vertices %llu  pixels %llu\n",
            (unsigned long long)screen_refreshes(), (unsigned long long)screen_flips(),
            (unsigned long long)psp_ge_command_count(), (unsigned long long)psp_ge_vertex_count(),
            (unsigned long long)psp_ge_pixels());
    fprintf(stderr, "threads created %llu started %llu  audio blocks %llu  bytes read %llu\n",
            (unsigned long long)psp_threadman_created(), (unsigned long long)psp_threadman_started(),
            (unsigned long long)psp_audio_blocks(), (unsigned long long)psp_io_bytes_read());
    fprintf(stderr, "bad memory accesses %llu  dispatch misses %llu  unimplemented firmware calls %llu\n",
            (unsigned long long)psp_mem_bad_access, (unsigned long long)psp_dispatch_misses(),
            (unsigned long long)psp_hle_unimplemented_calls());
    psp_ge_dump_stats(stderr);
    psp_threadman_dump(stderr);
    psp_hle_dump_counts(stderr, 80);
    psp_hle_dump_recent(stderr);
    char path[1100];
    snprintf(path, sizeof path, "%s/last_frame.ppm", g_data);
    if (screen_save(path) == 0) fprintf(stderr, "captured %s\n", path);
    else fprintf(stderr, "no frame to capture\n");
}

/* The main thread owns the window, so a failure on a guest thread is left for it to report. */
static void stop_guest(int code) {
    atomic_store(&g_failed, code);
    for (;;) sleep_seconds(1);
}

static void on_dispatch_miss(uint32_t addr) {
    atomic_store(&g_missed_address, addr);
    stop_guest(3);
}

static uint32_t rd32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Where the module ends, over all its segments. psp_module_load looks at the first alone, and
 * Megpoid's .bss is a segment of its own past that: sized by the first, the heap would cover it. */
static uint32_t module_end(const char *path) {
    uint8_t eh[52], ph[32];
    uint32_t end = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fread(eh, 1, sizeof eh, f) == sizeof eh) {
        const uint32_t phoff = rd32(eh + 28), entsize = eh[42] | eh[43] << 8, count = eh[44] | eh[45] << 8;
        for (uint32_t i = 0; i < count; i++) {
            if (fseek(f, (long)(phoff + i * entsize), SEEK_SET) || fread(ph, 1, sizeof ph, f) != sizeof ph) break;
            if (rd32(ph) != 1) continue;   /* PT_LOAD */
            if (i > 0 && rd32(ph + 16))
                fprintf(stderr, "megpoid: segment %u has data the loader does not place\n", i);
            const uint32_t stop = rd32(ph + 8) + rd32(ph + 20);
            if (stop > end) end = stop;
        }
    }
    fclose(f);
    return end;
}

static void *guest_main(void *arg) {
    (void)arg;
    psp_module m;
    if (psp_mem_init() != 0 || psp_module_load(g_elf, MODULE_SPAN, &m) != 0) stop_guest(1);
    const uint32_t end = module_end(g_elf);
    if (end > m.mem_end) m.mem_end = end;
    /* The game's own startup code runs its constructors. What the loader takes for a table of them
     * is data. */
    m.ctors = 0;

    psp_cpu_reset();
    psp_hle_init();                    /* makes this the scheduler's boot thread */
    firmware_register();
    scroll_open();
    atrac_register();
    screen_register(g_gpu);
    osk_start();
    save_start();
    if (g_gpu) psp_render_select("gl");   /* its name for any hardware renderer */
    psp_threadman_set_realtime(1);
    psp_set_miss_handler(on_dispatch_miss);

    /* A module linked below RAM has memory of its own; one linked in RAM ends where the heap starts. */
    const uint32_t heap = m.mem_end > RAM_BASE ? (m.mem_end + 0xFFFu) & ~0xFFFu : RAM_BASE + LOADER_RESERVED;
    psp_sysmem_set_range(heap, RAM_END);
    const uint32_t stack = psp_sysmem_alloc(START_STACK_SIZE, 1);
    if (!stack) stop_guest(1);
    m.stack_top = stack + START_STACK_SIZE - 16;

    psp_io_set_root(g_data);
    psp_io_set_disc_root(g_disc);
#ifdef MEGPOID_PLAYER
    if (code_start(g_elf)) stop_guest(1);
#else
    psp_recomp_register();
#endif
    psp_audio_set_sink(audio_submit);
    psp_audio_set_lead(AUDIO_LEAD_US);
    psp_ge_set_async(1);

    fprintf(stderr, "module 0x%08X..0x%08X  entry 0x%08X  gp 0x%08X  %u functions\n",
            m.base, m.mem_end, m.entry, m.gp, psp_dispatch_count());
    fprintf(stderr, "module_start returned 0x%08X\n", psp_module_start(&m));

    /* The game's own threads go on. This one is the vblank interrupt from here. */
    for (;;) {
        pace_wait();
        psp_intr_tick();
    }
    return NULL;
}

/* The game's own language for those whose system speaks it, and English for everybody else. */
static void first_language(void) {
    int n = 0;
    SDL_Locale **all = SDL_GetPreferredLocales(&n);
    const char *own = getenv("MEGPOID_LOCALE");         /* for tests */
    if (!own) own = all && n > 0 ? all[0]->language : "en";
    settings_first(SET_LANGUAGE, strncmp(own, "ja", 2) != 0);
    SDL_free(all);
}

static int is_there(const char *path) { return SDL_GetPathInfo(path, NULL); }

/* The game's files, for a program that was started by itself. */
/* 0 if they are there, 1 if the setup is to make them, which it does at g_elf and g_disc; -1 if not. */
static int find_game(void) {
    static char elf[2200], disc[2200];
    const char *const in[] = { port_resources(), port_data_dir() };
    for (int i = 0; i < 2; i++) {
        snprintf(elf, sizeof elf, "%s/game/prepared.elf", in[i]);
        snprintf(disc, sizeof disc, "%s/game/disc", in[i]);
        if (is_there(elf) && is_there(disc)) { g_elf = elf; g_disc = disc; return 0; }
    }
#ifdef MEGPOID_PLAYER
    g_elf = elf;
    g_disc = disc;
    return 1;
#endif
    char text[4600];
    snprintf(text, sizeof text, "Game files not found. Copy the folder \"game\" (prepared.elf and disc) to:\n\n%s", in[1]);
    fprintf(stderr, "%s\n", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, text, NULL);
    return -1;
}

int main(int argc, char **argv) {
    int setup = argc == 2 && !strcmp(argv[1], "--setup");
    if (argc == 2 && !setup) {
        fprintf(stderr, "usage: %s [<decrypted elf> <disc dir> [<data dir> [seconds]]]\n", argv[0]);
        return 2;
    }
    if (argc > 2) { g_elf = argv[1]; g_disc = argv[2]; }
    else {
        const int found = find_game();
        if (found < 0) return 1;
        setup |= found;
    }
    g_data = argc > 3 ? argv[3] : port_data_dir();
    const char *limit = argc > 4 ? argv[4] : getenv("MEGPOID_SECONDS");
    const double seconds = limit ? strtod(limit, NULL) : 0;
#ifdef PORT_PHONE       /* where nobody sees what a program prints */
    char log[2200];
    snprintf(log, sizeof log, "%s/log.txt", g_data);
    if (!freopen(log, "w", stderr)) SDL_Log("no log: %s", log);
#endif
    setvbuf(stderr, NULL, _IONBF, 0);

    char ms[2200];
    snprintf(ms, sizeof ms, "%s/ms", g_data);
    make_dir(g_data);
    make_dir(ms);
    net_start();

    settings_start(g_data);
    first_language();
    text_start();
    input_start();
    const char *renderer = getenv("MEGPOID_RENDERER");
    const int window = window_open(TITLE, 2, renderer && !strcmp(renderer, "software"));
    if (window < 0) return 1;
    g_gpu = window == 1;
    screen_uses(g_gpu);
    script_start(g_data);
#ifdef MEGPOID_PLAYER
    job_start_in(g_data);
    if (setup && !window_setup()) { job_stop(); return 0; }
#else
    (void)setup;
#endif
    g_disc = mods_start(g_disc);
    lyric_start(g_disc);
    caption_start(g_disc);
    audio_start();
    discord_start();
    scores_start();
    updater_start();

    pthread_t guest;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, HOST_STACK_SIZE);
    if (pthread_create(&guest, &attr, guest_main, NULL) != 0) { fprintf(stderr, "no thread for the game\n"); return 1; }

    const double start = now_seconds();
    char why[64] = "window closed";
    int code = 0;
    double ran = 0;
    while (window_step(script_buttons(ran))) {
        ran = now_seconds() - start;
        preempt_watch(ran);
        script_shoot(ran);
        if ((code = atomic_load(&g_failed))) {
            if (code == 3) snprintf(why, sizeof why, "jump to unknown address 0x%08X", atomic_load(&g_missed_address));
            else snprintf(why, sizeof why, "the game could not start");
            break;
        }
        if (psp_exit_requested()) { snprintf(why, sizeof why, "the game asked to exit"); break; }
        if (seconds > 0 && ran >= seconds) { snprintf(why, sizeof why, "time limit"); break; }
    }
    link_bye();
    if (code != 1) report(why);
    fflush(NULL);
#if defined(MEGPOID_PLAYER) && !defined(PORT_PHONE)
    if (menu_quit() == MENU_SETUP) {
        char own[2300];
        if (port_program(own, sizeof own)) SDL_CreateProcess((const char *const[]){ own, "--setup", NULL }, false);
    }
#endif
    _Exit(code);   /* guest threads are still running and have nothing to clean up */
}
