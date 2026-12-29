/* The game on a 3DS: memory, clock, buttons, sound and the lower screen.
 * Everything is in sdmc:/3ds/Megpoid the Music#/: disc/ is the game's, data/ is the player's. */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include "ahead.h"
#include "gfx3ds.h"
#include "lower.h"
#include "../ps2/english.h"
#ifdef HARDWARE
#include "link/chain.h"
#endif
#include <3ds.h>
#include <3ds/allocator/mappable.h>
#include <malloc.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FOLDER "sdmc:/3ds/Megpoid the Music#"
#ifdef HARDWARE                             /* a test on a real console (tests/3ds_hw.py): away from the player's own files */
#define MINE FOLDER "/test"
#else
#define MINE FOLDER
#endif
#define GUEST_LOW  (RT_DATA & ~0xFFFu)
#define HEAP_AT    RT_END
#define HEAP_SIZE  (7u * 1024 * 1024)

/* The program's data and heap have to be at the addresses they have on the PSP, which on the 3DS are free for use:
 * its heap is from 0x08000000 up. C's heap comes behind, and the graphics chip gets the rest. */
extern char *fake_heap_start, *fake_heap_end;
extern u32 __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;
u32 __stacksize__ = 128 * 1024;
static Result g_memory;
void __system_allocateHeaps(void) {
    u32 at;
    s64 used = 0, most = 0;
    Handle limit = 0;
    svcGetResourceLimit(&limit, CUR_PROCESS_HANDLE);
    ResourceLimitType kind = RESLIMIT_COMMIT;
    svcGetResourceLimitCurrentValues(&used, limit, &kind, 1);
    svcGetResourceLimitLimitValues(&most, limit, &kind, 1);
    svcCloseHandle(limit);
    Result r = svcControlMemory(&at, GUEST_LOW, 0, RT_END - GUEST_LOW, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE);
    if (R_SUCCEEDED(r)) r = svcControlMemory(&at, HEAP_AT, 0, HEAP_SIZE, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE);
    __ctru_heap = HEAP_AT;
    __ctru_heap_size = HEAP_SIZE;
    const u32 rest = (u32)(most - used) - (RT_END - GUEST_LOW) - HEAP_SIZE - 0x100000;
    __ctru_linear_heap_size = (rest > 40u << 20 ? 40u << 20 : rest) & ~0xFFFu;
    if (R_SUCCEEDED(r)) r = svcControlMemory(&__ctru_linear_heap, 0, 0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR, MEMPERM_READ | MEMPERM_WRITE);
    if (R_FAILED(r)) svcBreak(USERBREAK_PANIC);
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
    g_memory = r;
    fake_heap_start = (char *)HEAP_AT;
    fake_heap_end = (char *)HEAP_AT + HEAP_SIZE;
}

/* ---- the platform's part of rt.h */
int timespec_get(struct timespec *t, int base) {    /* the C library here is without it */
    static uint64_t since;
    if (!since) since = (uint64_t)time(NULL) * 1000000u - plat_us();
    const uint64_t now = since + plat_us();
    t->tv_sec = (time_t)(now / 1000000u);
    t->tv_nsec = (long)(now % 1000000u) * 1000;
    return base;
}
static FILE *g_log;
uint64_t plat_us(void) {                    /* the processor's counter, at 268.1 MHz whatever its speed */
    const uint64_t t = svcGetSystemTick(), k = 4100985529u;        /* 2^40 / 268.111856: no division, it is asked all the time */
    return ((t >> 32) * k + ((t & 0xFFFFFFFFu) * k >> 32)) >> 8;
}
void plat_log(const char *s) {
    if (g_log) { fprintf(g_log, "%s\n", s); fflush(g_log); }
    svcOutputDebugString(s, (s32)strlen(s));
}
static uint64_t g_idle;
#ifdef SCRIPT
static uint64_t g_shown, g_told;
#endif
void plat_watch(uint64_t now) {
#ifdef SCRIPT
    if (g_shown && now - g_shown > 3000000 && now - g_told > 3000000) { g_told = now; rt_threads(); }
#endif
    (void)now;
}
void plat_idle(uint64_t us) {
    plat_watch(plat_us());
    const uint64_t from = plat_us();
    gfx_rest((s64)(us < 20000 ? us : 20000) * 1000);
    g_idle += plat_us() - from;
}

/* ---- the helper: a thread on another processor that reads the display lists. An original 3DS lends a program most of its
 * second one, if it asks; a New 3DS has one more that is free. */
#ifdef HARDWARE
static volatile uint32_t g_alive;
/* A fault in a test: noted, and back to the link. Only where the console hands faults to programs; Luma3DS shows its own page otherwise. */
static ERRF_ExceptionData g_fault;
static u8 g_fault_stack[16 * 1024] __attribute__((aligned(8)));
static void fault(ERRF_ExceptionInfo *e, CpuRegisters *r) {
    char s[300];
    snprintf(s, sizeof s, "a fault of kind %d at %08lX, from %08lX, address %08lX, state %08lX %08lX, sp %08lX; r0 %08lX %08lX %08lX %08lX %08lX, r10 %08lX %08lX %08lX", e->type, r->pc, r->lr, e->far, e->fsr, e->fpexc, r->sp, r->r[0], r->r[1], r->r[2], r->r[3], r->r[4], r->r[10], r->r[11], r->r[12]);
    plat_log(s);
    chain_to(AGENT, NULL);
    exit(1);
}
#define FAULTS() threadOnException(fault, g_fault_stack + sizeof g_fault_stack, &g_fault)
#else
#define FAULTS() ((void)0)
#endif
static Thread g_helper;
static LightEvent g_job;
static volatile int g_leave;
uint64_t g_helper_us;
static void helper(void *none) {
    (void)none;
    FAULTS();
    for (;;) {
        LightEvent_Wait(&g_job);
        if (g_leave) return;
        const uint64_t from = plat_us();
        ge_work();
        g_helper_us += plat_us() - from;
        __dmb();
        ge_busy = 0;
        gfx_wake();
    }
}
void plat_help(void) { LightEvent_Signal(&g_job); }
void *rt_whose(void) { return getThreadLocalStorage(); }
static void helper_start(void) {
    bool is_new = false;
    s32 priority = 0x30;
    char s[80];
    u32 lent = 0;
#ifdef SCRIPT
    if (!access(MINE "/alone", F_OK)) return;
#endif
    LightEvent_Init(&g_job, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    APT_CheckNew3DS(&is_new);
    if (is_new) g_helper = threadCreate(helper, NULL, 64 * 1024, priority, 2, false);
    if (!g_helper) {
        static const u8 SHARE[] = { 80, 70, 60, 50 };           /* with less it is better done without */
        for (size_t i = 0; i < sizeof SHARE && !lent; i++) if (R_SUCCEEDED(APT_SetAppCpuTimeLimit(SHARE[i]))) lent = SHARE[i];
        if (lent) g_helper = threadCreate(helper, NULL, 64 * 1024, priority, 1, false);
    }
    ge_helped = g_helper != NULL;
    snprintf(s, sizeof s, "%s 3DS, %s", is_new ? "a New" : "an original", g_helper ? lent ? "the second processor helps" : "the third processor helps" : "one processor does it all");
    plat_log(s);
}
static void helper_stop(void) {
    if (!g_helper) return;
    g_leave = 1;
    LightEvent_Signal(&g_job);
    threadJoin(g_helper, 1000000000);
    threadFree(g_helper);
}

/* ---- how fast it was: every ten seconds noted, and written to the log at the end, as writing takes time itself */
#define SPEEDS 512
#ifdef SCRIPT
#define SPAN 5000000
#else
#define SPAN 10000000
#endif
static struct { uint16_t at, pictures, refreshes, busy, helper, chip, fine; } g_speed[SPEEDS];      /* the times in 1/100 ms for each picture */
static uint32_t g_speeds;
static void speed(void) {
    static uint64_t last, idle, helped;
    static uint32_t frames, blanks, n;
    static float chip;
    const uint64_t now = plat_us();
    chip += gfx_chip_ms();
    n++;
    if (now - last < SPAN) return;
    const uint32_t f = gfx_count.frames - frames, each = f ? f : 1;
    if (last && g_speeds < SPEEDS) {
        g_speed[g_speeds].at = (uint16_t)(now / 1000000);
        g_speed[g_speeds].pictures = (uint16_t)f;
        g_speed[g_speeds].refreshes = (uint16_t)(plat_vblanks() - blanks);
        g_speed[g_speeds].busy = (uint16_t)((now - last - (g_idle - idle)) / each / 10);
        g_speed[g_speeds].helper = (uint16_t)((g_helper_us - helped) / each / 10);
        g_speed[g_speeds].chip = (uint16_t)(chip / (float)n * 100);
        g_speed[g_speeds++].fine = (uint16_t)gfx_fineness();
    }
    last = now;
    idle = g_idle;
    helped = g_helper_us;
    frames = gfx_count.frames;
    blanks = plat_vblanks();
    chip = 0;
    n = 0;
}
static void speeds(void) {
    if (!g_log) return;
    fprintf(g_log, "speed, every %d s: pictures of refreshes, then ms a picture of the processor, its helper and the graphics chip, and the fineness 0-2\n", SPAN / 1000000);
    for (uint32_t i = 0; i < g_speeds; i++) fprintf(g_log, "%5u s: %3u of %3u, %.1f %.1f %.1f, %u\n", g_speed[i].at, g_speed[i].pictures, g_speed[i].refreshes,
        g_speed[i].busy / 100.0, g_speed[i].helper / 100.0, g_speed[i].chip / 100.0, g_speed[i].fine);
}

/* Out of the processor's cache, to where the other chips see it. Asking the kernel takes 0.03 ms on an original 3DS; asking the
 * sound or the graphics service to do it 0.9 and 0.4, as they are programs of their own. */
static void flush(const void *p, u32 bytes) { if (R_FAILED(svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)p, bytes))) GSPGPU_FlushDataCache(p, bytes); }

/* ---- the lower screen: drawn by a thread that has the time nothing else wants, so the game is never kept waiting */
static Thread g_lower;
static LightEvent g_look;
static LightLock g_views;
static lower_view g_view;
static volatile int g_wanted;       /* pictures that it is behind */
static volatile bool g_lower_leave;
static s32 g_priority;
static void lower_show(area d) {
    u8 *to = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    const u32 from = (u32)d.x * LOWER_H * 3, n = (u32)d.w * LOWER_H * 3;
    memcpy(to + from, draw_canvas + from, n);
    flush(to + from, n);
}
static void lower_thread(void *none) {
    (void)none;
    FAULTS();
    for (;;) {
        LightEvent_Wait(&g_look);
        if (g_lower_leave) return;
        LightLock_Lock(&g_views);
        const lower_view v = g_view;
        LightLock_Unlock(&g_views);
        g_wanted = 0;
        const area d = lower_draw(&v);
        if (d.w) lower_show(d);
    }
}
static void lower_start(void) {
    u8 language = CFG_LANGUAGE_EN;
    if (R_SUCCEEDED(cfguInit())) { CFGU_GetSystemLanguage(&language); cfguExit(); }
    rt_english = language != CFG_LANGUAGE_JP;           /* only a Japanese console starts in Japanese */
    {
        char asp[8] = "";
        FILE *af = fopen("data/aspect", "rb");
        if (af) { fread(asp, 1, sizeof asp - 1, af); fclose(af); }
        gfx_aspect = !strncmp(asp, "4:3", 3);
    }
#ifdef SCRIPT
    if (!access(MINE "/english", F_OK)) rt_english = 1;
    if (!access(MINE "/japanese", F_OK)) rt_english = 0;
#endif
    gfxSetScreenFormat(GFX_BOTTOM, GSP_BGR8_OES);       /* a message's console may have changed it */
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    gfxScreenSwapBuffers(GFX_BOTTOM, false);
    lower_state s;
    memset(&s, 0, sizeof s);
    g_view = (lower_view){ .s = s, .english = rt_english, .down = -1 };
    lower_show(lower_draw(&g_view));
    LightEvent_Init(&g_look, RESET_ONESHOT);
    LightLock_Init(&g_views);
    svcGetThreadPriority(&g_priority, CUR_THREAD_HANDLE);
    g_lower = threadCreate(lower_thread, NULL, 16 * 1024, g_priority + 1, -2, false);
}
static void lower_stop(void) {
    if (!g_lower) return;
    g_lower_leave = true;
    LightEvent_Signal(&g_look);
    threadJoin(g_lower, 1000000000);
    threadFree(g_lower);
}
static uint32_t lower_buttons(int touched, int x, int y, uint32_t held) {
    static lower_view last;
    static int raised;
    lower_state s;
    lower_view v;
    memset(&v, 0, sizeof v);
    if (!g_lower) return 0;
    lower_look(&s);
    v.english = rt_english;
    const uint32_t add = lower_touch(&s, touched, x, y, held, &v);
    if (memcmp(&v, &last, sizeof v)) {
        last = v;
        LightLock_Lock(&g_views);
        g_view = v;
        LightLock_Unlock(&g_views);
        if (!g_wanted) g_wanted = 1;
        LightEvent_Signal(&g_look);
    }
    /* Where the game leaves no time at all, it gets some after a while. */
    if (g_wanted) g_wanted++;
    if (g_wanted > 6 && !raised) { raised = 1; svcSetThreadPriority(threadGetHandle(g_lower), g_priority - 1); }
    else if (!g_wanted && raised) { raised = 0; svcSetThreadPriority(threadGetHandle(g_lower), g_priority + 1); }
    return add;
}

static void buttons(void) {
    static const struct { u32 key; uint32_t button; } MAP[] = {     /* by place: A is where the circle is */
        { KEY_A, 0x2000 }, { KEY_B, 0x4000 }, { KEY_X, 0x1000 }, { KEY_Y, 0x8000 }, { KEY_DUP, 0x10 }, { KEY_DDOWN, 0x40 }, { KEY_DLEFT, 0x80 }, { KEY_DRIGHT, 0x20 },
        { KEY_L | KEY_ZL, 0x100 }, { KEY_R | KEY_ZR, 0x200 }, { KEY_START, 8 }, { KEY_SELECT, 1 },
        { KEY_CSTICK_RIGHT, 0x2000 }, { KEY_CSTICK_DOWN, 0x4000 }, { KEY_CSTICK_UP, 0x1000 }, { KEY_CSTICK_LEFT, 0x8000 } };      /* a New 3DS's small stick: the signs, as they lie */
    hidScanInput();
    const u32 held = hidKeysHeld();
    uint32_t b = 0;
    for (size_t i = 0; i < sizeof MAP / sizeof *MAP; i++) if (held & MAP[i].key) b |= MAP[i].button;
    circlePosition c;
    hidCircleRead(&c);
    int x = 128 + c.dx * 128 / 150, y = 128 - c.dy * 128 / 150;
    x = x < 0 ? 0 : x > 255 ? 255 : x;
    y = y < 0 ? 0 : y > 255 ? 255 : y;
    touchPosition touch = { 0, 0 };
    int touched = (held & KEY_TOUCH) != 0;
    if (touched) hidTouchRead(&touch);
#ifdef SCRIPT                               /* a test: "seconds:button" lines in script.txt */
    static struct { float at; uint32_t b; } S[128];
    static int n = -1;
    if (n < 0) {
        FILE *f = fopen(MINE "/script.txt", "r");
        unsigned v;
        n = 0;
        while (f && n < 128 && fscanf(f, "%f %x", &S[n].at, &v) == 2) S[n++].b = v;
        if (f) fclose(f);
    }
    static uint64_t start;
    if (!start) start = plat_us();
    const float t = (float)(plat_us() - start) / 1e6f;
    for (int i = 0; i < n; i++) if (t >= S[i].at && t < S[i].at + 0.1f && !(S[i].b >> 28)) b |= S[i].b & 0xFFFFFF;
    for (int i = 0; i < n; i++) if (t >= S[i].at && t < S[i].at + 0.1f && S[i].b >> 28 == 1) { touched = 1; touch.px = S[i].b >> 12 & 0xFFF; touch.py = S[i].b & 0xFFF; }
    static int all = -1;                    /* a file of that name: see lower_look.c */
    if (all < 0) { FILE *f = fopen(MINE "/all", "r"); all = f != NULL; if (f) fclose(f); }
    uint32_t lower_test(void);
    if (all) b |= lower_test();
    for (int i = 0; i < n; i++) if (S[i].b == 0x40000000 && t >= S[i].at) rt_stop("the script ends");
    for (int i = 0; i < n; i++) if (S[i].b >> 28 == 2 && t >= S[i].at) gfx_fixed = (int)(S[i].b & 3);
    for (int i = 0; i < n; i++) if (S[i].b >> 28 == 3 && t >= S[i].at) gfx_slider = (float)(S[i].b & 15) / 10;
    for (int i = 0; i < n; i++) if (S[i].b >> 31 && t >= S[i].at) {     /* the screen, to a file */
        char name[80];
        uint32_t bytes;
        const void *p = gfx_shot(&bytes);
        snprintf(name, sizeof name, MINE "/shot%02d.bin", i);
        FILE *f = fopen(name, "wb");
        if (f) { fwrite(p, 1, bytes, f); fclose(f); }
        snprintf(name, sizeof name, MINE "/shot%02dlow.bin", i);
        if ((f = fopen(name, "wb"))) { fwrite(gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL), 1, LOWER_W * LOWER_H * 3, f); fclose(f); }
        S[i].b = 0;
    }
#endif
    static int switched, switched_aspect;
    if ((b & 0x301) == 0x301) { if (!switched) rt_english = !rt_english; switched = 1; b &= ~0x301u; }      /* L, R and SELECT, as on a PS2 */
    else switched = 0;
    if ((b & 0x340) == 0x340) {
        if (!switched_aspect) {
            gfx_aspect = !gfx_aspect;
            FILE *af = fopen("data/aspect", "wb");
            if (af) { fputs(gfx_aspect ? "4:3" : "wide", af); fclose(af); }
        }
        switched_aspect = 1;
        b &= ~0x340u;
    } else switched_aspect = 0;
    b |= lower_buttons(touched, touch.px, touch.py, b | (x < 64 ? 0x80u : x > 191 ? 0x20u : 0) | (y < 64 ? 0x10u : y > 191 ? 0x40u : 0));
    if (b & B_LANGUAGE) { rt_english = !rt_english; b &= ~B_LANGUAGE; }
    psp_ctrl_set(b, (uint8_t)x, (uint8_t)y);
}

extern uint32_t ge_commands;
void gfx_shown(void) {
    /* HOME takes the graphics chip away, which must not happen while the helper gives it work */
    static int put_off;
    if (!ge_busy || ++put_off > 2) {
        while (ge_busy) svcSleepThread(100000);
        put_off = 0;
        if (!aptMainLoop()) rt_stop("closed");
    }
    buttons();
    speed();
#ifdef HARDWARE
    g_alive++;
#endif
#ifdef SCRIPT
    static uint64_t last;
    static gfx_counts was;
    static uint32_t cmds;
    static uint64_t idle;
    const uint64_t now = plat_us();
    g_shown = now;
#ifndef QUIET                               /* that takes time too: MORE=-DQUIET for the true speed */
    if (now - last >= 1000000) {
        char s[200];
        snprintf(s, sizeof s, "%.1f s: %lu pictures, busy %lu us each, %lu prims, %lu vertices, %lu GE commands, %lu textures made, %lu KB of them, ring %lu KB, dropped %lu, linear free %lu KB, C heap %u KB", (double)now / 1e6,
                 (unsigned long)(gfx_count.frames - was.frames), (unsigned long)((now - last - (g_idle - idle)) / (gfx_count.frames - was.frames + 1)), (unsigned long)(gfx_count.prims - was.prims), (unsigned long)(gfx_count.vertices - was.vertices), (unsigned long)(ge_commands - cmds),
                 (unsigned long)(gfx_count.converted - was.converted), (unsigned long)gfx_count.textures / 1024, (unsigned long)gfx_count.ring / 1024, (unsigned long)gfx_count.dropped, (unsigned long)linearSpaceFree() / 1024, (unsigned)mallinfo().uordblks / 1024);
        plat_log(s);
        void rt_zones(uint32_t);
        rt_zones(gfx_count.frames - was.frames);
        static uint64_t helped;
        snprintf(s, sizeof s, "  helper %lu us, the chip %.1f ms, its memory free %lu KB", (unsigned long)((g_helper_us - helped) / (gfx_count.frames - was.frames + 1)), (double)gfx_chip_ms(), (unsigned long)vramSpaceFree() / 1024);
        helped = g_helper_us;
        plat_log(s);
        last = now;
        idle = g_idle;
        was = gfx_count;
        cmds = ge_commands;
    }
#else
    (void)last; (void)was; (void)cmds; (void)idle;
#endif
#endif
}

static int16_t *g_pcm;
#ifdef COSTS
#include <time.h>
static void took(const char *what, uint64_t from) { char s[90]; snprintf(s, sizeof s, "takes %.1f us: %s", (double)(svcGetSystemTick() - from) / 268.1 / 100, what); plat_log(s); }
#define TAKES(what) do { plat_log("now " #what); const uint64_t from = svcGetSystemTick(); for (int i = 0; i < 100; i++) { what; } took(#what, from); } while (0)
static void costs(void) {                   /* what the console wants for a few things */
    static uint8_t mem[8192];
    struct timespec ts;
    lower_state l;
    float mix[12] = { 1, 1 };
    TAKES(svcGetSystemTick());
    TAKES(timespec_get(&ts, TIME_UTC));
    TAKES(DSP_FlushDataCache(g_pcm, 4096));
    TAKES(GSPGPU_FlushDataCache(g_pcm, 4096));
    TAKES(svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)g_pcm, 4096));
    { char s[60]; snprintf(s, sizeof s, "svcFlushProcessDataCache says %lX", svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)g_pcm, 4096)); plat_log(s); }
    TAKES(memcpy(g_pcm, mem, 4096));
    TAKES(memcpy(mem, mem + 4096, 4096));
    TAKES(ndspChnSetMix(9, mix));
    TAKES(hidScanInput());
    TAKES(aptMainLoop());
    TAKES(lower_look(&l));
}
#endif
#ifdef PROFILE
/* Where the translated program spends its time: a thread above all others looks a thousand times a second where it was last. The
 * counts go to profile.bin: the address of the program here, then for each 8 bytes of it a count; tests/profile.py reads it. */
extern const char game_text[];
#define PLACES (6u * 1024 * 1024 / 8)
static uint16_t *g_places;
static uint32_t g_others[16];
static volatile int g_enough;
static Thread g_sampler;
int rt_zone_now(void);
static void sampler(void *none) {
    (void)none;
    while (!g_enough) {
        svcSleepThread(1000000);
        const int z = rt_zone_now();
        const uint32_t at = (rt_ctx->pc - (uint32_t)(uintptr_t)game_text) / 8;
        if (gfx_count.prims < 1000) continue;
        if (!z && at < PLACES) g_places[at]++; else g_others[z & 15]++;
    }
}
static void sampler_start(void) { g_places = calloc(PLACES, 2); if (g_places) g_sampler = threadCreate(sampler, NULL, 4096, 0x18, 0, false); }
static void sampler_stop(void) {
    if (!g_sampler) return;
    g_enough = 1;
    threadJoin(g_sampler, 1000000000);
    FILE *f = fopen(MINE "/profile.bin", "wb");
    const uint32_t from = (uint32_t)(uintptr_t)game_text;
    if (f) { fwrite(&from, 4, 1, f); fwrite(g_places, 2, PLACES, f); fclose(f); }
}
#endif

#ifdef HARDWARE
/* A test that hangs must not need somebody at the console: without a picture for half a minute it leaves. */
static void watchdog(void *none) {
    (void)none;
    for (uint32_t was = 0, still = 0;; ) {
        svcSleepThread(1000000000);
        still = g_alive == was ? still + 1 : 0;
        was = g_alive;
        if (still < 30) continue;
        plat_log("the watchdog: no picture for 30 seconds");
        chain_to(AGENT, NULL);
        exit(1);
    }
}
#endif

/* ---- sound: a voice of the sound chip for each of the game's outputs */
#define VOICES 10
#define BLOCKS 12
#define SAMPLES 2048
static ndspWaveBuf g_wave[VOICES][BLOCKS];
static uint8_t g_next[VOICES], g_setup[VOICES];
static int g_sound;
static void on_audio(int slot, const int16_t *p, uint32_t n, int stereo, uint32_t vl, uint32_t vr) {
    if (!g_sound || slot < 0 || slot >= VOICES) return;
    if (!g_setup[slot]) {
        ndspChnReset(slot);
        ndspChnSetInterp(slot, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(slot, 44100);
        ndspChnSetFormat(slot, NDSP_FORMAT_STEREO_PCM16);
        g_setup[slot] = 1;
    }
    float mix[12] = { (float)vl / 32768.0f, (float)vr / 32768.0f };
    ndspChnSetMix(slot, mix);
    while (n) {
        ndspWaveBuf *w = &g_wave[slot][g_next[slot]];
        if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) return;    /* too far ahead: this much is lost */
        const uint32_t k = n < SAMPLES ? n : SAMPLES;
        int16_t *to = g_pcm + (slot * BLOCKS + g_next[slot]) * SAMPLES * 2;
        if (stereo) memcpy(to, p, k * 4);
        else for (uint32_t i = 0; i < k; i++) to[i * 2] = to[i * 2 + 1] = p[i];
        flush(to, k * 4);
        memset(w, 0, sizeof *w);
        w->data_pcm16 = to;
        w->nsamples = k;
        ndspChnWaveBufAdd(slot, w);
        g_next[slot] = (uint8_t)((g_next[slot] + 1) % BLOCKS);
        p += k * (stereo ? 2 : 1);
        n -= k;
    }
}

static void say(const char *text) {         /* before the game has begun */
    consoleInit(GFX_BOTTOM, NULL);
    printf("\n%s\n\nPress START to leave.\n", text);
    while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gspWaitForVBlank(); }
}

void rt_counts(void);
int main(void) {
    osSetSpeedupEnable(true);               /* a New 3DS: 804 MHz and its larger cache */
    mkdir(FOLDER, 0777);
    mkdir(MINE, 0777);
    mkdir(MINE "/data", 0777);
    g_log = fopen(MINE "/log.txt", "w");
    FAULTS();
    if (gfx_init()) { plat_log("the graphics would not start"); return 1; }
    struct stat st;
    if (stat(FOLDER "/disc/PSP_GAME/USRDIR/DATA.ZIP", &st)) {
        say("The game's files are not on the card.\n\nCopy the folder\n \"3ds/Megpoid the Music#\"\nwith all that is in it.");
        gfxExit();
        return 1;
    }
    g_sound = R_SUCCEEDED(ndspInit()) && (g_pcm = linearAlloc(VOICES * BLOCKS * SAMPLES * 4)) != NULL;
    if (g_sound) ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    else plat_log("no sound: sdmc:/3ds/dspfirm.cdc is not there (DSP1 makes it)");
    psp_io_set_disc_root(FOLDER "/disc");
    psp_audio_set_sink(on_audio);
    psp_audio_set_lead(60000);
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    if (is_new) irrstInit();                /* its small stick, ZL and ZR */
#ifdef HARDWARE
    threadCreate(watchdog, NULL, 8192, 0x18, -2, true);
#endif
    ahead_start();
    helper_start();
    lower_start();
#ifdef COSTS
    costs();
#endif
#ifdef PROFILE
    sampler_start();
#endif
    rt_start(MINE "/data");
#ifdef PROFILE
    sampler_stop();
#endif
    ahead_stop();
    lower_stop();
    helper_stop();
    if (is_new) irrstExit();
    rt_counts();
    speeds();
    if (g_sound) ndspExit();
    if (g_log) fclose(g_log);
    gfxExit();
#ifdef HARDWARE
    chain_to(AGENT, NULL);
#endif
    return 0;
}
