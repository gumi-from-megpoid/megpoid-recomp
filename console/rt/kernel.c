/* The PSP's threads on a console: one processor, handed over only at firmware calls, as the game itself would see it.
 * It stands in for psprecomp's threadman.c, whose threads are the system's; a console has too few, and too slow ones.
 * A thread has the stack the game gave it for the translated program, and a small one of its own for C. */
#include "gfx.h"
#include "rt.h"
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THREADS    64
#define SEMAS      64
#define FLAGS      64
#define CALLBACKS  32
#ifdef _EE
#define HOST_STACK (16 * 1024)      /* 32 MB is all there is */
#else
#define HOST_STACK (40 * 1024)
#endif
#define UID        0x00040000u
#define BLOCK      256u             /* the system's own at the top of a thread's stack */
#define FOREVER    (~(uint64_t)0)

enum { DORMANT, READY, WAITING };
enum { W_TIME, W_SEMA, W_FLAG, W_END, W_VBLANK, W_SCREEN, W_LIST };

typedef struct {
    psp_cpu_state ctx;
    uint32_t uid, entry, attr, stack, stack_size, exit_status, arglen, argp;
    char name[32];
    int used, state, priority, masked, drop;
    int kind; uint32_t what, need, mode, got, result;       /* a wait */
    uint64_t until, turn;
    uint32_t blank;             /* the vertical blank it saw last */
    uint64_t ran;               /* us it has had without waiting, whoever came in between */
    void *sp;
    uint8_t *host;
} thread;
typedef struct { uint32_t uid; int used, count, most; } sema;
typedef struct { uint32_t uid; int used; uint32_t bits; } flag;
typedef struct { uint32_t uid; int used; uint32_t fn, arg, owner, given; int times; } callback;

static thread g_thread[THREADS], g_boot;
static sema g_sema[SEMAS];
static flag g_flag[FLAGS];
static callback g_cb[CALLBACKS];
static thread *g_now = &g_boot;
static uint32_t g_uid = UID;
static uint64_t g_since;             /* when the running thread began */
static uint64_t g_turn, g_switches, g_parks, g_created, g_started;
static void *g_main_sp;
volatile int rt_quit;
psp_cpu_state *rt_ctx = &g_boot.ctx;
uint32_t rt_block;                   /* the running thread's $k0, and whether a look at the clock is due: for the translated program on a PS2 */
volatile uint32_t rt_due;

/* ---- running ------------------------------------------------------------------- */

static int g_top = 1;                /* above the last thread there is */
static uint64_t g_due;               /* no thread's time is up before this */
static int g_again = 1;              /* whether who should run may be another since preempt() looked */
static thread *best(void) {
    thread *b = NULL;
    for (int i = 0; i < g_top; i++) {
        thread *t = &g_thread[i];
        if (t->used && t->state == READY && (!b || t->priority < b->priority || (t->priority == b->priority && t->turn < b->turn))) b = t;
    }
    return b;
}

#if defined(SCRIPT) && defined(__3DS__) && !defined(QUIET)
static uint64_t g_zone_us[Z_IMPORTS + 256], g_zone_at, g_helper_us[Z_IMPORTS + 256];
static int g_zone;
extern uint64_t svcGetSystemTick(void);
static void *g_zone_of;
extern void *rt_whose(void);
int rt_zone(int z) {
    if (!g_zone_of) g_zone_of = rt_whose();
    const uint64_t now = svcGetSystemTick();
    if (rt_whose() != g_zone_of) {              /* the helper keeps its own account */
        static uint64_t at;
        static int zone;
        const int was = zone;
        g_helper_us[was] += now - at;
        at = now;
        zone = z;
        return was;
    }
    const int was = g_zone;
    g_zone_us[was] += now - g_zone_at;
    g_zone_at = now;
    g_zone = z;
    return was;
}
#endif
#ifdef PROFILE
int rt_zone_now(void) { return g_zone; }
#endif
static void go_to(thread *t) {
    thread *was = g_now;
    if (t == was) return;
    const int zone = rt_zone(Z_KERNEL);
    g_now = t;
    g_again = 1;
    rt_ctx = &t->ctx;
    rt_block = t->ctx.r[PSP_REG_K0];
    g_switches++;
    const uint64_t now = plat_us();
    was->ran += now - g_since;
    g_since = now;
    rt_switch(&was->sp, t->sp);
    rt_zone(zone);
}

static int g_list_waited;
static void wake_due(uint64_t now) {
    (void)g_list_waited;
#if defined(__3DS__) || defined(_EE)
    if (g_thread[0].state == WAITING && g_thread[0].kind == W_SCREEN && plat_vblanks() != rt_vblanks) { g_thread[0].state = READY; g_thread[0].turn = ++g_turn; g_again = 1; }
#endif
#ifdef __3DS__
    if (g_list_waited && !ge_busy) {
        g_list_waited = 0;
        for (int i = 0; i < g_top; i++) if (g_thread[i].used && g_thread[i].state == WAITING && g_thread[i].kind == W_LIST) { g_thread[i].state = READY; g_thread[i].turn = ++g_turn; g_again = 1; }
    }
#endif
    if (now < g_due) return;
    g_due = FOREVER;
    for (int i = 0; i < g_top; i++) {
        thread *t = &g_thread[i];
        if (!t->used || t->state != WAITING) continue;
        if (t->until > now) { if (t->until < g_due) g_due = t->until; }
        else {
            g_again = 1;
            t->state = READY;
            t->turn = ++g_turn;
            t->result = t->kind == W_TIME ? 0 : SCE_KERNEL_ERROR_WAIT_TIMEOUT;
        }
    }
}

static uint64_t next_due(void) {
    uint64_t n = FOREVER;
    for (int i = 0; i < g_top; i++) if (g_thread[i].used && g_thread[i].state == WAITING && g_thread[i].until < n) n = g_thread[i].until;
    return n;
}

/* The running thread does not go on: who does? */
static void give_up(void) {
    for (;;) {
        if (rt_quit) { rt_switch(&g_now->sp, g_main_sp); }
        const uint64_t now = plat_us();
        wake_due(now);
        thread *t = best();
        if (t) { go_to(t); return; }
        const uint64_t due = next_due();
        const int zone = rt_zone(Z_IDLE);
        plat_idle(due == FOREVER ? 10000 : due - now);
        rt_zone(zone);
    }
}

static uint32_t wait(int kind, uint32_t what, uint64_t us) {
    thread *t = g_now;
    t->kind = kind;
    t->what = what;
    t->until = us == FOREVER ? FOREVER : plat_us() + us;
    if (t->until < g_due) g_due = t->until;
    t->state = WAITING;
    g_parks++;
    give_up();
    t->ran = 0;
    return t->result;
}

static void wake(thread *t, uint32_t result) { g_again = 1; t->state = READY; t->result = result; t->turn = ++g_turn; }

#ifdef __3DS__
void rt_wait_list(void) {
    while (ge_busy) {
        if (rt_may_wait()) { g_list_waited = 1; wait(W_LIST, 0, FOREVER); }
        else plat_idle(200);
    }
}
#endif

/* Somebody may outrank the running thread now. */
static void preempt(void) {
    if (g_now->masked || !g_again) return;
    g_again = 0;
    thread *t = best();
    if (!t || g_now->state != READY || t->priority >= g_now->priority) return;
    go_to(t);
}

void rt_poll(void) {
    wake_due(plat_us());
    psp_ge_deliver();
    preempt();
    if (rt_quit) give_up();
}

/* From within long work of C's: threads that rank higher may go on, as they would at any time on a PSP. */
void rt_yield(void) {
    if (!g_now || g_now->masked || rt_quit) return;
    const uint64_t now = plat_us();
    plat_watch(now);
    wake_due(now);
    preempt();
}

/* A loop of the program's that may be waiting for something. The PSP would take the processor from it for a thread
 * that ranks higher; one that has gone on for long lets the others run too. */
#define TICKS 2000
static uint32_t g_count, g_long;     /* calls of the firmware; times a thread went on for too long */
static void rt_look(void) {
    const uint64_t now = plat_us(), ran = g_now->ran + now - g_since;
    plat_watch(now);
    int equal = 0;
    if (ran > 20000 && g_now->state == READY && !g_now->masked) {
        for (int i = 0; i < THREADS; i++) if (&g_thread[i] != g_now && g_thread[i].used && g_thread[i].state == READY && g_thread[i].priority == g_now->priority) equal = 1;
        if (ran > 200000) { g_long++; wait(W_TIME, 0, 50); return; }
        if (equal) { thread *t = g_now; t->turn = ++g_turn; go_to(best()); t->ran = 0; return; }
    }
    rt_poll();
}
void rt_tick_c(void) { rt_ctx->ticks = TICKS; rt_due = 0; rt_look(); }

/* ---- the program ----------------------------------------------------------------- */

#ifdef _EE                                  /* the program has pointers to its code as it is here */
void *rt_code(uint32_t a) { return a ? (void *)(uintptr_t)a : NULL; }
#else
extern const uint32_t jump_table[], jump_shift[];
void *rt_code(uint32_t a) {
    const uint32_t *e = jump_table + (a * 0x9E3779B1u >> jump_shift[0]) * 2;
    for (; e[0]; e += 2) if (e[0] == a) return (void *)(uintptr_t)e[1];
    return NULL;
}
#endif
psp_fn_t psp_lookup(uint32_t a) { return (psp_fn_t)rt_code(a); }

void psp_call_from_host(uint32_t a) {
    void *code = rt_code(a);
    if (!code) { char s[80]; snprintf(s, sizeof s, "no function at %08lX", (unsigned long)a); rt_stop(s); return; }
    const int zone = rt_zone(Z_GAME);
    rt_enter_guest(rt_ctx, code);
    rt_zone(zone);
}
void psp_dispatch(uint32_t a) { psp_call_from_host(a); }
uint32_t rt_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
    uint32_t saved[32], *r = rt_ctx->r;
    memcpy(saved, r, sizeof saved);
    r[PSP_REG_A0] = a0;
    r[PSP_REG_A1] = a1;
    r[PSP_REG_A2] = a2;
    psp_call_from_host(fn);
    r = rt_ctx->r;
    const uint32_t v = r[PSP_REG_V0];
    memcpy(r, saved, sizeof saved);
    return v;
}

#ifdef SCRIPT
static void stacks_left(void) {             /* the least that was left of a thread's own C stack */
    uint32_t least = HOST_STACK; const char *who = "";
    for (int i = 1; i < THREADS; i++) if (g_thread[i].host) { uint32_t n = 0; while (n < HOST_STACK / 2 && g_thread[i].host[n] == 0xA5) n++; if (n < least) { least = n; who = g_thread[i].name; } }
    char s[100]; snprintf(s, sizeof s, "C stacks: at least %u bytes left (%s)", (unsigned)least, who); plat_log(s);
}
#endif
void rt_stop(const char *why) {
    plat_log(why);
    rt_quit = 1;
    if (g_main_sp) rt_switch(&g_now->sp, g_main_sp);
}
void rt_missing(uint32_t a, uint32_t from) { char s[96]; snprintf(s, sizeof s, "stopped: a jump to %08lX, from %08lX here", (unsigned long)a, (unsigned long)from); rt_stop(s); }
void rt_broken(uint32_t a, uint32_t from) { char s[96]; snprintf(s, sizeof s, "stopped: the game's own trap at %08lX, from %08lX here", (unsigned long)a, (unsigned long)from); rt_stop(s); }

/* The firmware functions in the order of the program's own list of them: see console/to_arm.py and to_ee.py. */
typedef struct { uint32_t nid; const char *name; } import;
extern const import game_imports[];         /* game.s */
extern const uint32_t game_import_count;
#define IMPORT game_imports
#define IMPORTS 256                         /* as many as there may be */
static psp_hle_fn g_fn[IMPORTS];
static uint32_t g_calls[IMPORTS];
#define HLE_MAX 420
static struct { uint32_t nid; psp_hle_fn fn; } g_known[HLE_MAX];
static int g_knowns;

void psp_hle_register(uint32_t nid, const char *lib, const char *name, psp_hle_fn fn) {
    (void)lib; (void)name;
    for (int i = 0; i < g_knowns; i++) if (g_known[i].nid == nid) { g_known[i].fn = fn; return; }
    if (g_knowns == HLE_MAX) abort();
    g_known[g_knowns].nid = nid;
    g_known[g_knowns++].fn = fn;
}
void psp_hle_register_unnamed(uint32_t nid, const char *lib, psp_hle_fn fn) { psp_hle_register(nid, lib, NULL, fn); }

static uint32_t g_missing;
static void nothing(void) { psp_ret(0); }
static void link_imports(void) {
    if (game_import_count > IMPORTS) abort();
    for (size_t i = 0; i < game_import_count; i++) {
        g_fn[i] = nothing;
        for (int k = 0; k < g_knowns; k++) if (g_known[k].nid == IMPORT[i].nid) g_fn[i] = g_known[k].fn;
    }
}

void rt_hle_c(uint32_t n) {
    g_calls[n]++;
    if (g_fn[n] == nothing && g_calls[n] == 1) { char s[80]; snprintf(s, sizeof s, "not there: %s", IMPORT[n].name); plat_log(s); g_missing++; }
    if (!(++g_count & 15)) rt_look();
#ifdef TRACE        /* a test: what the program asks of the dialogs and the files */
    static int g_atrac_said;
    static uint32_t begun;
    if (begun < 200) { char s[110]; begun++; snprintf(s, sizeof s, "%s(%08lX, %08lX) in %s from %lX", IMPORT[n].name, (unsigned long)psp_arg(0), (unsigned long)psp_arg(1), g_now->name, (unsigned long)rt_ctx->r[31]); plat_log(s); }
#ifdef _EE
    if (IMPORT[n].name && !strcmp(IMPORT[n].name, "sceKernelCreateCallback") && psp_arg(0) == 0x08C60E88u + 0u - RT_SHIFT) {   /* the program's own "this must not happen" */
        char s[200];
        snprintf(s, sizeof s, "the program gives up: line %lu, %.90s (%.60s, %lu), from %08lX", (unsigned long)rt_ctx->r[7], (const char *)rt_ptr(rt_ctx->r[8]), (const char *)rt_ptr(rt_ctx->r[9]), (unsigned long)rt_ctx->r[10], (unsigned long)*(uint32_t *)rt_ptr(rt_ctx->r[29]));
        plat_log(s);
    }
#endif
    const char *name = IMPORT[n].name;
    if ((strstr(name, "Utility") && !strstr(name, "Update")) || (strstr(name, "sceIo") && !strstr(name, "Async")) || strstr(name, "Atrac") || strstr(name, "Audio")) {
        char s[200], p[60];
        const uint32_t a0 = psp_arg(0), a1 = psp_arg(1);
        const int path = strstr(name, "pen") || strstr(name, "stat");
        g_fn[n]();
        static uint32_t was;
        const int atrac = (strstr(name, "Atrac") || (strstr(name, "EventFlag") && !strstr(name, "Wait") && (!strstr(name, "Poll") || !psp_cpu.r[PSP_REG_V0]))) && g_atrac_said++ < 6000;
        if (psp_cpu.r[PSP_REG_V0] != was || path || atrac) { snprintf(s, sizeof s, "%s(%08lX %s, %08lX) = %08lX", name, (unsigned long)a0, path ? psp_str(a0, p, sizeof p) : "", (unsigned long)a1, (unsigned long)psp_cpu.r[PSP_REG_V0]); plat_log(s); }
        was = psp_cpu.r[PSP_REG_V0];
        if (strstr(name, "etstat")) { snprintf(s, sizeof s, "  its size is %lu", (unsigned long)psp_read32(a1 + 8)); plat_log(s); }
        static uint32_t param;
        if (strstr(name, "SavedataInit")) param = a0;
        if (strstr(name, "SavedataShut")) { char h[128]; psp_io_host_path("ms0:/PSP/SAVEDATA", h, sizeof h); snprintf(s, sizeof s, "savedata mode %lu result %08lX size %lu in %s, game %s save %s", (unsigned long)psp_read32(param + 0x30), (unsigned long)psp_read32(param + 0x1C), (unsigned long)psp_read32(param + 0x7C), h, psp_str(param + 0x3C, p, 14), psp_str(param + 0x4C, p + 16, 20)); plat_log(s); }
        return;
    }
#endif
    const int zone = rt_zone(Z_IMPORTS + (int)n);
    g_fn[n]();
    rt_zone(zone);
}

void psp_hle_call(uint32_t nid) { for (int k = 0; k < g_knowns; k++) if (g_known[k].nid == nid) { g_known[k].fn(); return; } }
void caption_on_movie(void) {}              /* the captions of src/host are not here */

const char *psp_str(uint32_t a, char *d, size_t cap) {
    size_t n = 0;
    if (cap) { while (n + 1 < cap && (d[n] = (char)psp_read8(a + (uint32_t)n))) n++; d[n] = 0; }
    return d;
}

#if defined(SCRIPT) && defined(__3DS__) && !defined(QUIET)
void rt_zones(uint32_t pictures) {          /* since the last time, in us a picture */
    static const char *const NAME[Z_IMPORTS] = { "game", "idle", "kernel", "list", "draw", "texture", "mesh", "begin", "end", "other" };
    static uint64_t was[Z_IMPORTS + 256];
    char s[900];
    int at = snprintf(s, sizeof s, "  zones:");
    rt_zone(g_zone);
    for (int k = 0; k < 16 && at < 360; k++) {
        int b = -1;
        for (int i = 0; i < Z_IMPORTS + (int)IMPORTS; i++) if (g_zone_us[i] - was[i] > (b < 0 ? 0 : g_zone_us[b] - was[b])) b = i;
        if (b < 0) break;
        at += snprintf(s + at, sizeof s - (size_t)at, " %s %lu", b < Z_IMPORTS ? NAME[b] : IMPORT[b - Z_IMPORTS].name, (unsigned long)((g_zone_us[b] - was[b]) / 268 / (pictures ? pictures : 1)));
        was[b] = g_zone_us[b];
    }
    memcpy(was, g_zone_us, sizeof was);
    static uint64_t then[Z_IMPORTS];
    at += snprintf(s + at, sizeof s - (size_t)at, "\n  the helper's:");
    for (int i = Z_LIST; i < Z_OTHER; i++) { at += snprintf(s + at, sizeof s - (size_t)at, " %s %lu", NAME[i], (unsigned long)((g_helper_us[i] - then[i]) / 268 / (pictures ? pictures : 1))); then[i] = g_helper_us[i]; }
    plat_log(s);
}
#endif
void rt_counts(void) {
    char s[128];
#ifdef SCRIPT
    stacks_left();
#endif
    for (int k = 0; k < 24; k++) {
        size_t b = 0;
        for (size_t i = 1; i < IMPORTS; i++) if (g_calls[i] > g_calls[b]) b = i;
        if (!g_calls[b]) break;
        snprintf(s, sizeof s, "%10lu %s", (unsigned long)g_calls[b], IMPORT[b].name);
        plat_log(s);
        g_calls[b] = 0;
    }
    snprintf(s, sizeof s, "switches %lu  threads %lu", (unsigned long)g_switches, (unsigned long)g_started);
    plat_log(s);
}

/* ---- threads --------------------------------------------------------------------- */

static thread *find(uint32_t uid) {
    if (!uid) return g_now;
    for (int i = 0; i < THREADS; i++) if (g_thread[i].used && g_thread[i].uid == uid) return &g_thread[i];
    return NULL;
}

static void ended(thread *t, uint32_t status) {
    t->state = DORMANT;
    t->exit_status = status;
    for (int i = 0; i < THREADS; i++)
        if (g_thread[i].used && g_thread[i].state == WAITING && g_thread[i].kind == W_END && g_thread[i].what == t->uid) wake(&g_thread[i], status);
    for (int i = 0; i < CALLBACKS; i++) if (g_cb[i].used && g_cb[i].owner == t->uid) g_cb[i].times = 0;
}
static void discard(thread *t) {
    if (t->stack) psp_sysmem_release(t->stack);
    t->stack = 0;
    t->used = 0;                /* its C stack is kept for the next one, and may be the one in use now */
}

/* The system's block at the top of a stack, which $k0 points to. */
static void block(thread *t) {
    const uint32_t at = (t->stack + t->stack_size - BLOCK) & ~15u;
    memset(rt_ptr(at), 0, BLOCK);
    psp_write32(at + 0xC0, t->uid);
    psp_write32(at + 0xC8, t->stack);
    t->ctx.r[PSP_REG_K0] = at;
}

static void body(void) {
    thread *t = g_now;
    psp_call_from_host(t->entry);
    ended(t, t->ctx.r[PSP_REG_V0]);
    if (t->drop) discard(t);
    give_up();
}

static void hle_CreateThread(void) {        /* (name, entry, priority, stack size, attr, option) */
    thread *t = NULL;
    for (int i = 0; i < THREADS && !t; i++) if (!g_thread[i].used) t = &g_thread[i];
#ifdef _EE                                  /* the PS2 puts a stopped thread's registers on its stack, 672 bytes */
    const uint32_t size = ((psp_arg(3) + 0xFFu) & ~0xFFu) + 0x400;
#else
    const uint32_t size = (psp_arg(3) + 0xFFu) & ~0xFFu;
#endif
    if (!t || !(t->host || (t->host = malloc(HOST_STACK)))) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
    uint8_t *host = t->host;
#ifdef SCRIPT
    memset(host, 0xA5, HOST_STACK / 2);
#endif
    memset(t, 0, sizeof *t);
    t->host = host;
    if (!(t->stack = psp_sysmem_alloc(size, 1))) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; }
    psp_str(psp_arg(0), t->name, sizeof t->name);
    t->used = 1;
    if (t - g_thread >= g_top) g_top = (int)(t - g_thread) + 1;
    t->uid = g_uid++;
    t->entry = psp_arg(1);
    t->priority = (int)psp_arg(2);
    t->attr = psp_arg(4);
    t->stack_size = size;
    g_created++;
    psp_ret(t->uid);
}

static void hle_StartThread(void) {         /* (thread, length, arguments) */
    thread *t = find(psp_arg(0));
    if (!t || t->state != DORMANT) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    uint32_t top = (t->stack + t->stack_size - BLOCK) & ~15u, n = psp_arg(1), from = psp_arg(2);
    if (n && from) {                        /* the thread has its own copy */
        top = (top - n) & ~15u;
        memmove(rt_ptr(top), rt_ptr(from), n);
        from = top;
    }
    memset(&t->ctx, 0, sizeof t->ctx);
    t->ctx.r[PSP_REG_A0] = n;
    t->ctx.r[PSP_REG_A1] = from;
    t->ctx.r[PSP_REG_SP] = top - 64;
    block(t);
    t->ctx.r[PSP_REG_GP] = psp_cpu.r[PSP_REG_GP];
    t->drop = t->masked = 0;
    t->state = READY;
    g_again = 1;
    t->turn = ++g_turn;
    t->sp = rt_stack_new(t->host + HOST_STACK, body);
    g_started++;
    psp_ret(0);
    preempt();
}

static void leave(int drop) {
    thread *t = g_now;
    ended(t, psp_arg(0));
    if (drop) discard(t);
    give_up();
}
static void hle_ExitThread(void) { leave(g_now->drop); }
static void hle_ExitDeleteThread(void) { leave(1); }
static void hle_DeleteThread(void) {
    thread *t = find(psp_arg(0));
    if (!t || t->state != DORMANT) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    discard(t);
    psp_ret(0);
}
static void terminate(int drop) {
    thread *t = find(psp_arg(0));
    if (!t || t == g_now) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    if (t->state != DORMANT) ended(t, SCE_KERNEL_ERROR_THREAD_TERMINATED);
    if (drop) discard(t);
    psp_ret(0);
}
static void hle_TerminateThread(void) { terminate(0); }
static void hle_TerminateDeleteThread(void) { terminate(1); }

static uint64_t timeout(uint32_t at) { return at ? psp_read32(at) : FOREVER; }
static void deliver(void);

static void hle_WaitThreadEnd(void) {       /* (thread, timeout) */
    thread *t = find(psp_arg(0));
    if (!t || t == g_now) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    psp_ret(t->state == DORMANT ? t->exit_status : wait(W_END, t->uid, timeout(psp_arg(1))));
}
static void hle_GetThreadExitStatus(void) {
    thread *t = find(psp_arg(0));
    if (t && t->state != DORMANT) wait(W_TIME, 0, 50);  /* the game asks this over and over, and the thread may need the processor to end */
    psp_ret(!t ? SCE_KERNEL_ERROR_ILLEGAL_THID : t->state != DORMANT ? 0x800201A4u : t->exit_status);
}
static void hle_GetThreadId(void) { psp_ret(g_now->uid); }
static void hle_ChangeThreadPriority(void) {
    thread *t = find(psp_arg(0));
    if (!t) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    t->priority = (int)psp_arg(1);
    g_again = 1;
    psp_ret(0);
    preempt();
}
static void hle_ChangeCurrentThreadAttr(void) { psp_ret(0); }
static void hle_ReferThreadStatus(void) {   /* (thread, info) */
    thread *t = find(psp_arg(0));
    const uint32_t info = psp_arg(1);
    if (!t) { psp_ret(SCE_KERNEL_ERROR_ILLEGAL_THID); return; }
    if (info) {
        uint32_t w[26] = { 104 };
        memcpy(w + 1, t->name, 32);
        w[9] = t->attr;
        w[10] = t == g_now ? 1 : t->state == READY ? 2 : t->state == WAITING ? 4 : 16;
        w[11] = t->entry; w[12] = t->stack; w[13] = t->stack_size;
        w[15] = w[16] = (uint32_t)t->priority;
        w[20] = t->exit_status;
        psp_mem_write_block(info, w, sizeof w);
    }
    static unsigned polls;                  /* the game asks this in circles to see a thread end */
    if (++polls % 8 == 0) psp_threadman_yield();
    psp_ret(0);
}
static void hle_DelayThread(void) { const uint32_t us = psp_arg(0); wait(W_TIME, 0, us); deliver(); psp_ret(0); }

static void hle_GetSystemTimeWide(void) {
    const uint64_t t = plat_us();
    psp_cpu.r[PSP_REG_V1] = (uint32_t)(t >> 32);
    psp_ret((uint32_t)t);
}

/* ---- semaphores, event flags ------------------------------------------------------- */

#define MAKE(all, n, o) do { for (int i_ = 0; i_ < (n) && !(o); i_++) if (!(all)[i_].used) (o) = &(all)[i_]; \
    if (!(o)) { psp_ret(SCE_KERNEL_ERROR_NO_MEMORY); return; } memset((o), 0, sizeof *(o)); (o)->used = 1; (o)->uid = g_uid++; } while (0)
#define FIND(all, n, o, id) do { for (int i_ = 0; i_ < (n); i_++) if ((all)[i_].used && (all)[i_].uid == (id)) (o) = &(all)[i_]; \
    if (!(o)) { psp_ret(SCE_KERNEL_ERROR_UNKNOWN_UID); return; } } while (0)
static thread *waiter(int kind, uint32_t uid) {     /* the first in line */
    thread *b = NULL;
    for (int i = 0; i < THREADS; i++) {
        thread *t = &g_thread[i];
        if (t->used && t->state == WAITING && t->kind == kind && t->what == uid && (!b || t->turn < b->turn)) b = t;
    }
    return b;
}
static void nobody_waits(int kind, uint32_t uid) { for (thread *t; (t = waiter(kind, uid)); ) wake(t, 0x800201B5u); }     /* deleted */

static void hle_CreateSema(void) {          /* (name, attr, count, most) */
    sema *s = NULL;
    MAKE(g_sema, SEMAS, s);
    s->count = (int)psp_arg(2);
    s->most = (int)psp_arg(3);
    psp_ret(s->uid);
}
static void hle_DeleteSema(void) { sema *s = NULL; FIND(g_sema, SEMAS, s, psp_arg(0)); s->used = 0; nobody_waits(W_SEMA, s->uid); psp_ret(0); }
static void hle_SignalSema(void) {          /* (sema, count) */
    sema *s = NULL;
    FIND(g_sema, SEMAS, s, psp_arg(0));
    s->count += (int)psp_arg(1);
    for (thread *t; (t = waiter(W_SEMA, s->uid)) && s->count >= (int)t->need; ) { s->count -= (int)t->need; wake(t, 0); }
    if (s->count > s->most) s->count = s->most;
    psp_ret(0);
    preempt();
}
static void hle_WaitSema(void) {            /* (sema, count, timeout) */
    sema *s = NULL;
    FIND(g_sema, SEMAS, s, psp_arg(0));
    const int need = (int)psp_arg(1);
    if (s->count >= need) { s->count -= need; psp_ret(0); return; }
    g_now->need = (uint32_t)need;
    g_now->turn = ++g_turn;
    psp_ret(wait(W_SEMA, s->uid, timeout(psp_arg(2))));
}

/* mode: 1 any of the bits rather than all; 0x10 then clear them all; 0x20 clear those */
static int met(flag *f, uint32_t need, uint32_t mode, uint32_t *got) {
    if (!(mode & 1 ? f->bits & need : (f->bits & need) == need)) return 0;
    *got = f->bits;
    if (mode & 0x10) f->bits = 0;
    if (mode & 0x20) f->bits &= ~need;
    return 1;
}
static void hle_CreateEventFlag(void) { flag *f = NULL; MAKE(g_flag, FLAGS, f); f->bits = psp_arg(2); psp_ret(f->uid); }
static void hle_DeleteEventFlag(void) { flag *f = NULL; FIND(g_flag, FLAGS, f, psp_arg(0)); f->used = 0; nobody_waits(W_FLAG, f->uid); psp_ret(0); }
static void hle_SetEventFlag(void) {
    flag *f = NULL;
    FIND(g_flag, FLAGS, f, psp_arg(0));
    f->bits |= psp_arg(1);
    for (int i = 0; i < THREADS; i++) {
        thread *t = &g_thread[i];
        if (t->used && t->state == WAITING && t->kind == W_FLAG && t->what == f->uid && met(f, t->need, t->mode, &t->got)) wake(t, 0);
    }
    psp_ret(0);
    preempt();
}
static void hle_ClearEventFlag(void) { flag *f = NULL; FIND(g_flag, FLAGS, f, psp_arg(0)); f->bits &= psp_arg(1); psp_ret(0); }
static void hle_PollEventFlag(void) {       /* (flag, bits, mode, out) */
    flag *f = NULL;
    uint32_t got = 0;
    FIND(g_flag, FLAGS, f, psp_arg(0));
    const int yes = met(f, psp_arg(1), psp_arg(2), &got);
    if (psp_arg(3)) psp_write32(psp_arg(3), yes ? got : f->bits);
    psp_ret(yes ? 0 : SCE_KERNEL_ERROR_EVF_COND);
}
static void hle_WaitEventFlag(void) {       /* (flag, bits, mode, out, timeout) */
    flag *f = NULL;
    uint32_t got = 0, r = 0;
    const uint32_t out = psp_arg(3);
    FIND(g_flag, FLAGS, f, psp_arg(0));
    if (!met(f, psp_arg(1), psp_arg(2), &got)) {
        thread *t = g_now;
        t->need = psp_arg(1);
        t->mode = psp_arg(2);
        r = wait(W_FLAG, f->uid, timeout(psp_arg(4)));
        got = r ? f->bits : t->got;
    }
    if (out) psp_write32(out, got);
    deliver();
    psp_ret(r);
}

/* ---- callbacks ----------------------------------------------------------------------- */

static void deliver(void) {
    for (int i = 0; i < CALLBACKS; i++) {
        callback *c = &g_cb[i];
        if (!c->used || !c->times || c->owner != g_now->uid) continue;
        const psp_cpu_state saved = psp_cpu;
        psp_cpu.r[PSP_REG_A0] = (uint32_t)c->times;
        psp_cpu.r[PSP_REG_A1] = c->given;
        psp_cpu.r[PSP_REG_A2] = c->arg;
        c->times = 0;
        psp_call_from_host(c->fn);
        const int gone = psp_cpu.r[PSP_REG_V0] != 0;
        psp_cpu = saved;
        if (gone) c->used = 0;
    }
}
static void hle_CreateCallback(void) {      /* (name, function, argument) */
    callback *c = NULL;
    MAKE(g_cb, CALLBACKS, c);
    c->fn = psp_arg(1);
    c->arg = psp_arg(2);
    c->owner = g_now->uid;
    psp_ret(c->uid);
}
static void hle_DeleteCallback(void) { callback *c = NULL; FIND(g_cb, CALLBACKS, c, psp_arg(0)); c->used = 0; psp_ret(0); }
static void hle_NotifyCallback(void) { callback *c = NULL; FIND(g_cb, CALLBACKS, c, psp_arg(0)); c->times++; c->given = psp_arg(1); psp_ret(0); }
static void hle_CheckCallback(void) { deliver(); psp_ret(0); }
int psp_callback_valid(uint32_t uid) { for (int i = 0; i < CALLBACKS; i++) if (g_cb[i].used && g_cb[i].uid == uid) return 1; return 0; }

/* ---- what psprecomp's other parts ask of the scheduler: see its hle.h -------------------- */

void psp_threadman_yield(void) { wait(W_TIME, 0, 50); }
void psp_threadman_sleep_us(uint64_t us) { wait(W_TIME, 0, us); }
int rt_may_wait(void) { return g_now && !g_now->masked && !rt_quit; }
void psp_threadman_delay(uint64_t us) { wait(W_TIME, 0, us); }
void psp_threadman_frame_wait(void) { deliver(); }
void psp_threadman_kick(void) {}
void psp_threadman_set_realtime(int on) { (void)on; }
uint32_t psp_threadman_current(void) { return g_now->uid ? g_now->uid : 1; }
int  psp_threadman_intr_suspend(void) { const int was = !g_now->masked; g_now->masked = 1; return was; }
void psp_threadman_intr_resume(uint32_t was) { g_now->masked = !was; if (was) preempt(); }
int  psp_threadman_intr_disabled(void) { return g_now->masked; }
void psp_sched_note(const char *what, const char *name, uint32_t us) { (void)what; (void)name; (void)us; }

void psp_threadman_init(void) {}
void psp_threadman_register(void) {
    static const struct { uint32_t nid; psp_hle_fn fn; } ALL[] = {
        { 0x446D8DE6, hle_CreateThread }, { 0xF475845D, hle_StartThread }, { 0xAA73C935, hle_ExitThread }, { 0x809CE29B, hle_ExitDeleteThread },
        { 0x616403BA, hle_TerminateThread }, { 0x383F7BCC, hle_TerminateDeleteThread }, { 0x9FA03CD3, hle_DeleteThread },
        { 0xCEADEB47, hle_DelayThread }, { 0x68DA9E36, hle_DelayThread }, { 0x278C0DF5, hle_WaitThreadEnd }, { 0x840E8133, hle_WaitThreadEnd },
        { 0x3B183E26, hle_GetThreadExitStatus }, { 0x293B45B8, hle_GetThreadId }, { 0x71BC9871, hle_ChangeThreadPriority },
        { 0xEA748E31, hle_ChangeCurrentThreadAttr }, { 0x17C1684E, hle_ReferThreadStatus },
        { 0x369ED59D, hle_GetSystemTimeWide }, { 0x82BC5777, hle_GetSystemTimeWide },
        { 0xD6DA4BA1, hle_CreateSema }, { 0x28B6489C, hle_DeleteSema }, { 0x3F53E640, hle_SignalSema }, { 0x4E3A1105, hle_WaitSema },
        { 0x55C20A00, hle_CreateEventFlag }, { 0xEF9E4C70, hle_DeleteEventFlag }, { 0x1FB15A32, hle_SetEventFlag }, { 0x812346E4, hle_ClearEventFlag },
        { 0x328C546A, hle_WaitEventFlag }, { 0x402FCF22, hle_WaitEventFlag }, { 0x30FD48F0, hle_PollEventFlag },
        { 0xE81CAF8F, hle_CreateCallback }, { 0xEDBA5844, hle_DeleteCallback }, { 0xC11BA8C4, hle_NotifyCallback }, { 0x349D6D6C, hle_CheckCallback } };
    for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) psp_hle_register(ALL[i].nid, NULL, NULL, ALL[i].fn);
}

/* ---- the seldom instructions ---------------------------------------------------------------- */

uint32_t rt_div_c(psp_cpu_state *c, int32_t a, int32_t b) {
    if (!b) { c->lo = a < 0 ? 1 : ~0u; c->hi = (uint32_t)a; }
    else if (b == -1) { c->lo = 0u - (uint32_t)a; c->hi = 0; }
    else { c->lo = (uint32_t)(a / b); c->hi = (uint32_t)(a % b); }
    return 0;
}
uint32_t rt_divu_c(psp_cpu_state *c, uint32_t a, uint32_t b) { if (!b) { c->lo = ~0u; c->hi = a; } else { c->lo = a / b; c->hi = a % b; } return 0; }
static uint32_t sum(psp_cpu_state *c, uint64_t add) { const uint64_t v = ((uint64_t)c->hi << 32 | c->lo) + add; c->hi = (uint32_t)(v >> 32); c->lo = (uint32_t)v; return 0; }
uint32_t rt_madd_c(psp_cpu_state *c, int32_t a, int32_t b) { return sum(c, (uint64_t)((int64_t)a * b)); }
uint32_t rt_maddu_c(psp_cpu_state *c, uint32_t a, uint32_t b) { return sum(c, (uint64_t)a * b); }
uint32_t rt_msub_c(psp_cpu_state *c, int32_t a, int32_t b) { return sum(c, 0 - (uint64_t)((int64_t)a * b)); }
uint32_t rt_msubu_c(psp_cpu_state *c, uint32_t a, uint32_t b) { return sum(c, 0 - (uint64_t)a * b); }
static int32_t whole_of(uint32_t bits, int up) {
    union { uint32_t u; float f; } v = { .u = bits };
    const int32_t n = (int32_t)v.f;
    return n + (up ? (float)n < v.f : -((float)n > v.f));
}
uint32_t rt_floor_c(uint32_t v) { return (uint32_t)whole_of(v, 0); }
uint32_t rt_ceil_c(uint32_t v) { return (uint32_t)whole_of(v, 1); }
uint32_t rt_bitrev_c(psp_cpu_state *c, uint32_t v) { (void)c; uint32_t r = 0; for (int i = 0; i < 32; i++, v >>= 1) r = r << 1 | (v & 1); return r; }
static uint32_t whole(uint32_t a) { return psp_read32(a & ~3u); }
uint32_t rt_lwl_c(psp_cpu_state *c, uint32_t old, uint32_t a) { (void)c; const uint32_t s = 24 - 8 * (a & 3); return (old & ((1u << s) - 1)) | whole(a) << s; }
uint32_t rt_lwr_c(psp_cpu_state *c, uint32_t old, uint32_t a) { (void)c; const uint32_t s = 8 * (a & 3); return (s ? old & ~(~0u >> s) : 0) | whole(a) >> s; }
uint32_t rt_swl_c(psp_cpu_state *c, uint32_t v, uint32_t a) { (void)c; const uint32_t s = 24 - 8 * (a & 3); psp_write32(a & ~3u, (s ? whole(a) & ~(~0u >> s) : 0) | v >> s); return v; }
uint32_t rt_swr_c(psp_cpu_state *c, uint32_t v, uint32_t a) { (void)c; const uint32_t s = 8 * (a & 3); psp_write32(a & ~3u, (whole(a) & ((1u << s) - 1)) | v << s); return v; }

void rt_threads(void) {                     /* what every thread is doing, for a look at a hang */
    static uint32_t was[IMPORTS];
    char m[60];
    for (int k = 0; k < (int)IMPORTS; k++) { if (g_calls[k] - was[k] > 200) { snprintf(m, sizeof m, "%8lu %.40s", (unsigned long)(g_calls[k] - was[k]), IMPORT[k].name); plat_log(m); } was[k] = g_calls[k]; }
    snprintf(m, sizeof m, "%lu times too long", (unsigned long)g_long);
    plat_log(m);
    for (int i = 0; i < THREADS; i++) {
        const thread *t = &g_thread[i];
        if (!t->used) continue;
        char s[160];
        snprintf(s, sizeof s, "%c %-20s prio %3d entry %08lX state %d wait %d on %lX need %lX left %ld ms ra %08lX", t == g_now ? '*' : ' ', t->name, t->priority, (unsigned long)t->entry, t->state, t->kind,
                 (unsigned long)t->what, (unsigned long)t->need, t->until == FOREVER ? -1L : (long)((int64_t)(t->until - plat_us()) / 1000), (unsigned long)t->ctx.r[PSP_REG_RA]);
        plat_log(s);
    }
}

/* ---- the start --------------------------------------------------------------------------------- */

extern const uint8_t game_data[], game_data_end[];
extern const uint32_t game_entry, game_heap;
void psp_hle_init(void) {
    psp_sysmem_init(); psp_sysmem_register();
    psp_threadman_init(); psp_threadman_register();
    psp_intrman_init(); psp_intrman_register();
    psp_display_init(); psp_display_register();
    psp_ge_init(); psp_ge_register();
    psp_sas_init(); psp_sas_register();
    psp_io_init(); psp_io_register();
    psp_misc_init(); psp_misc_register();
    psp_sync_init(); psp_sync_register();
    psp_utility_init(); psp_utility_register();
    psp_power_init(); psp_power_register();
}
void firmware_register(void);
void atrac_register(void);
void movie_register(void);
void net_register(void);

/* Every thread that waits for the vertical blank wakes at the same one; the boot thread counts them. */
uint32_t rt_vblanks;
#ifndef _EE
uint32_t rt_seen[2];
#endif
static void hle_GetVcount(void) { psp_ret(rt_vblanks); }
#ifdef _EE
/* The thread that draws. 60 pictures a second if it can; if it often cannot, 30, which are even: better than now this
 * and now that. The game goes by the clock, so it runs as fast at either. */
static thread *g_drawer;
uint32_t rt_pace = 1;                /* refreshes for a picture */
void rt_flipped(void) { g_drawer = g_now; }
static void even(void) {
    static uint32_t late, count, easy;
    static uint64_t from;
    const uint32_t took = (uint32_t)(plat_us() - from), passed = rt_vblanks - g_now->blank;
    if (rt_pace == 1) {
        if (passed && took < 50000) late++;         /* what takes longer than that is a file being read */
        if (++count == 90) { if (late > 15) { rt_pace = 2; easy = 0; } late = count = 0; }
    } else {
        easy = took < 13500 ? easy + 1 : took < 50000 ? 0 : easy;
        if (easy == 150) { rt_pace = 1; late = count = 0; }
    }
    while (rt_vblanks - g_now->blank < rt_pace) wait(W_VBLANK, 0, FOREVER);
    g_now->blank = rt_vblanks;
    from = plat_us();
}
#endif
static void hle_WaitVblank(void) {
#if defined(__3DS__) || defined(_EE)
    /* One that comes too late has had its vertical blank already and goes on at once: a picture that takes a little
     * more than its time is then a little late, and not a whole refresh. */
    rt_poll();
#ifdef _EE
    if (g_now == g_drawer) { even(); deliver(); psp_ret(0); return; }
#endif
    if (g_now->blank == rt_vblanks) wait(W_VBLANK, 0, FOREVER);
    g_now->blank = rt_vblanks;
#else
    wait(W_VBLANK, 0, FOREVER);
#endif
    deliver();
    psp_ret(0);
}
static void vblank_register(void) {
    static const uint32_t ALL[] = { 0x36CDFADE, 0x8EB9EC49, 0x984C27E7, 0x46F186C3 };   /* WaitVblank, ...CB, ...Start, ...StartCB */
    for (int i = 0; i < 4; i++) psp_hle_register(ALL[i], NULL, NULL, hle_WaitVblank);
    psp_hle_register(0x9C6EAAD7, NULL, NULL, hle_GetVcount);
}

/* The game writes the processor's cache back when it has made something for the graphics chip. What is copied or read
 * to a place it need not write back. */
#if defined(__3DS__) || defined(_EE)
static psp_hle_fn g_copy, g_read;
/* The game copies the same pictures to the video memory for every frame, and each copy would have to be looked at again by the
 * renderer. One that is there still is left out. */
#define COPIES 64
static struct { uint32_t to, from, bytes; } g_copied_to[COPIES];
static void copies_forget(uint32_t a, uint32_t n) {         /* somebody writes there, over what was copied; 0, 0: anywhere */
    for (int i = 0; i < COPIES; i++) if (g_copied_to[i].bytes && (!n || (a < g_copied_to[i].to + g_copied_to[i].bytes && g_copied_to[i].to < a + n))) g_copied_to[i].bytes = 0;
}
static void hle_Copy(void) {
    const uint32_t to = psp_arg(0) & PSP_ADDR_MASK, from = psp_arg(1) & PSP_ADDR_MASK, n = psp_arg(2);
    int k = 0;
    while (k < COPIES && !(g_copied_to[k].bytes == n && g_copied_to[k].to == to && g_copied_to[k].from == from)) k++;
    if (n && k < COPIES && !memcmp(rt_ptr(to), rt_ptr(from), n)) { psp_ret(0); return; }       /* all of it: a part of a picture may be all that changed */
    g_copy();
    if (!n) return;
    copies_forget(to, n);
    if (psp_mem_ptr(to, n) && psp_mem_ptr(from, n)) {
        static uint32_t next;
        g_copied_to[next].to = to; g_copied_to[next].from = from; g_copied_to[next].bytes = n;
        next = (next + 1) % COPIES;
    }
    gfx_copied(to, n);
}
static void hle_Read(void) { const uint32_t to = psp_arg(1) & PSP_ADDR_MASK, n = psp_arg(2); g_read(); if (n) { copies_forget(to, n); gfx_touched(to, n); } }
static psp_hle_fn known(uint32_t nid) { for (int k = 0; k < g_knowns; k++) if (g_known[k].nid == nid) return g_known[k].fn; return nothing; }
#endif
static void hle_WritebackRange(void) {
#if defined(__3DS__) || defined(_EE)
    if (psp_arg(1)) copies_forget(psp_arg(0) & PSP_ADDR_MASK, psp_arg(1));
#endif
    gfx_touched(psp_arg(0) & PSP_ADDR_MASK, psp_arg(1)); psp_ret(0); }
static void hle_WritebackAll(void) {
#if defined(__3DS__) || defined(_EE)
    copies_forget(0, 0);
#endif
    gfx_touched(0, 0); psp_ret(0); }
static void cache_register(void) {
#if defined(__3DS__) || defined(_EE)
    g_copy = known(0x617F3FE6);
    g_read = known(0x6A638D83);
    if (g_copy != nothing) psp_hle_register(0x617F3FE6, NULL, NULL, hle_Copy);
    if (g_read != nothing) psp_hle_register(0x6A638D83, NULL, NULL, hle_Read);
#endif
    psp_hle_register(0x3EE30821, NULL, NULL, hle_WritebackRange);
    psp_hle_register(0x34B9FA9E, NULL, NULL, hle_WritebackRange);
    psp_hle_register(0x79D1C3FA, NULL, NULL, hle_WritebackAll);
    psp_hle_register(0xB435DEC5, NULL, NULL, hle_WritebackAll);
}

static void first(void) {
#ifdef TRACE
    plat_log("the game starts");
#endif
    psp_call_from_host(game_entry);         /* makes the game's main thread, and returns */
#ifdef TRACE
    plat_log("the entry has returned");
#endif
    for (;;) {                              /* the vertical blank */
#if defined(__3DS__) || defined(_EE)
        while (plat_vblanks() == rt_vblanks) wait(W_SCREEN, 0, FOREVER);
        rt_vblanks = plat_vblanks();
#else
        psp_display_wait_vblank();
        rt_vblanks++;
#endif
        for (int i = 0; i < THREADS; i++) if (g_thread[i].used && g_thread[i].state == WAITING && g_thread[i].kind == W_VBLANK) wake(&g_thread[i], 0);
        psp_intr_tick();
        psp_ge_deliver();
    }
}

void rt_start(const char *data) {
#ifndef _EE                                 /* there it is loaded to its place */
    memcpy(rt_ptr(RT_DATA), game_data, (size_t)(game_data_end - game_data));
#endif
    memset(rt_ptr(RT_DATA + (uint32_t)(game_data_end - game_data)), 0, game_heap - RT_DATA - (uint32_t)(game_data_end - game_data));
    psp_hle_init();
    psp_io_set_root(data);      /* the Memory Stick is data/ms */
    firmware_register();
    psp_threadman_register();                   /* again: some of that file's stand on psprecomp's threads */
    psp_hle_register(0x3B183E26, NULL, NULL, hle_GetThreadExitStatus);
    atrac_register();
    movie_register();
    net_register();
    vblank_register();
    cache_register();
    link_imports();
    psp_display_set_refresh_rate(60000.0 / 1001);
#ifdef _EE                                  /* what the program before this one left there is not the game's */
#ifndef DIRT
#define DIRT 0                              /* DIRT=<word>: a test of what the game takes from memory that it never set */
#endif
    for (uint32_t *w = rt_ptr((game_heap + 0xFFFu) & ~0xFFFu), *e = rt_ptr(RT_HIGH); w < e; w++) *w = DIRT;
#endif
    psp_sysmem_set_range((game_heap + 0xFFFu) & ~0xFFFu, RT_HIGH);

    thread *t = &g_thread[0];               /* the boot thread, which goes first and is the vertical blank after */
    t->host = malloc(HOST_STACK);
    t->used = 1;
    t->uid = g_uid++;
    t->priority = 1;
    t->state = READY;
    t->stack_size = 0x2000;
    t->stack = psp_sysmem_alloc(t->stack_size, 1);
    block(t);
    t->ctx.r[PSP_REG_SP] = t->ctx.r[PSP_REG_K0] - 64;
    t->sp = rt_stack_new(t->host + HOST_STACK, first);
    strcpy(t->name, "boot");
    g_now = t;
    rt_ctx = &t->ctx;
    rt_block = t->ctx.r[PSP_REG_K0];
    rt_switch(&g_main_sp, t->sp);
}
