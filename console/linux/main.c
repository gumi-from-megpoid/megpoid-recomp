/* The test bench: the console version of the game as a program for Linux on ARM, for qemu-arm. It draws nothing but
 * tells what it was asked to.   main <disc> <data> <seconds> [time:button ...] */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include <psprecomp/hle.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

static double g_seconds;
static char **g_key;
static int g_keys;
static uint64_t g_start;
uint64_t plat_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
void plat_log(const char *s) { fprintf(stderr, "%s\n", s); }
void plat_idle(uint64_t us) {
    alarm(10);                      /* a hang shows where it is */
    static const struct { const char *n; uint32_t b; } B[] = { { "start", 8 }, { "circle", 0x2000 }, { "cross", 0x4000 }, { "up", 0x10 }, { "down", 0x40 }, { "left", 0x80 }, { "right", 0x20 }, { "triangle", 0x1000 }, { "square", 0x8000 } };
    const double t = (double)(plat_us() - g_start) / 1e6;
    uint32_t b = 0;
    for (int i = 0; i < g_keys; i++) {
        const double at = atof(g_key[i]);
        const char *n = strchr(g_key[i], ':');
        if (n && t >= at && t < at + 0.1) for (size_t k = 0; k < sizeof B / sizeof *B; k++) if (!strcmp(n + 1, B[k].n)) b |= B[k].b;
    }
    psp_ctrl_set(b, 128, 128);
    if (t > g_seconds) rt_stop("time is up");
    usleep(us > 2000 ? 2000 : (useconds_t)us);
}

/* ---- what is drawn: every distinct kind, and how often */
static struct { uint32_t key[8]; uint32_t n, v; } g_kind[4096];
static int g_kinds;
static uint32_t g_flips;
int gfx_init(void) { return 0; }
void gfx_draw(int prim, uint32_t count, const void *v, const void *x) {
    (void)v; (void)x;
    const uint32_t *r = ge.reg, tex = r[GE_TME] & 1 && !(r[GE_CLEAR] & 1);
    const uint32_t k[8] = { (uint32_t)prim | (r[GE_CLEAR] & 1) << 4 | (r[GE_CLEAR] & 0x700), r[GE_VTYPE],
        tex ? r[GE_TPSM] | (r[GE_TMODE] & 1) << 4 | (r[GE_TSIZE0] & 0xF0F) << 8 | (r[GE_TFUNC] & 0x107) << 20 : ~0u, tex ? r[GE_TWRAP] | r[GE_TFLT] << 12 | (r[GE_CMODE] & 3) << 24 | r[GE_TMAP] << 26 : 0,
        (r[GE_ABE] & 1) ? r[GE_ALPHA] | 1u << 31 : 0, (r[GE_ATE] & 1 ? r[GE_ATST] : 0) , (r[GE_ZTE] & 1) | (r[GE_ZTST] & 7) << 4 | (r[GE_ZMSK] & 1) << 8 | (r[GE_BCE] & 1) << 9 | (r[GE_LTE] & 1) << 10 | (r[GE_FGE] & 1) << 11 | (r[GE_STE] & 1) << 12 | (r[GE_SHADE] & 1) << 13 | (r[GE_CTST + 0] & 3) << 14 | (r[0x27] & 1) << 16, r[GE_FBP] };
    int i = 0;
    while (i < g_kinds && memcmp(g_kind[i].key, k, sizeof k)) i++;
    if (i == g_kinds) { if (g_kinds == 4096) return; g_kinds++; memcpy(g_kind[i].key, k, sizeof k); }
    g_kind[i].n++;
    g_kind[i].v += count;
}
void gfx_copy(uint32_t f, uint32_t fs, uint32_t t, uint32_t ts, uint32_t w, uint32_t h, uint32_t bpp) { static int n; if (n++ < 5) fprintf(stderr, "copy %08X/%u to %08X/%u, %ux%u, %u bytes\n", f, fs, t, ts, w, h, bpp); }
void gfx_finish(void) {}
void gfx_flip(uint32_t a, uint32_t s, int f) { static uint32_t last; if (a != last) { g_flips++; if (g_flips < 4) fprintf(stderr, "flip %08X %u %d at %.2f\n", a, s, f, (double)(plat_us() - g_start) / 1e6); } last = a; }
void gfx_touched(uint32_t a, uint32_t s) { (void)a; (void)s; }
void gfx_movie(uint32_t a, const void *p) { (void)a; (void)p; }

void rt_counts(void);
static void fault(int sig, siginfo_t *s, void *u) {
    const mcontext_t *m = &((ucontext_t *)u)->uc_mcontext;
    fprintf(stderr, "signal %d at %p: pc %08lX lr %08lX sp %08lX r0 %08lX r1 %08lX r2 %08lX r11 %08lX r12 %08lX\n", sig, s->si_addr, m->arm_pc, m->arm_lr, m->arm_sp, m->arm_r0, m->arm_r1, m->arm_r2, m->arm_fp, m->arm_ip);
    rt_counts();
    rt_threads();
    _exit(3);
}

static void on_audio(int slot, const int16_t *p, uint32_t n, int stereo, uint32_t l, uint32_t r) { (void)slot; (void)p; (void)n; (void)stereo; (void)l; (void)r; }
extern uint32_t ge_commands, ge_prims, ge_vertices, ge_lists;
void rt_counts(void);

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    static uint8_t alt[65536];
    sigaltstack(&(stack_t){ .ss_sp = alt, .ss_size = sizeof alt }, NULL);
    struct sigaction a = { .sa_sigaction = fault, .sa_flags = SA_SIGINFO | SA_ONSTACK };
    sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL); sigaction(SIGILL, &a, NULL); sigaction(SIGALRM, &a, NULL);
    const uintptr_t low = RT_DATA & ~0xFFFu;
    if (mmap((void *)low, RT_END - low, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("memory"); return 1; }
    psp_io_set_disc_root(argv[1]);
    psp_audio_set_sink(on_audio);
    psp_audio_set_lead(40000);
    g_seconds = atof(argv[3]);
    g_key = argv + 4;
    g_keys = argc - 4;
    g_start = plat_us();
    rt_start(argv[2]);
    fprintf(stderr, "flips %u, vblanks %u, lists %u, commands %u, primitives %u, vertices %u\n", g_flips, rt_vblanks, ge_lists, ge_commands, ge_prims, ge_vertices);
    rt_counts();
    rt_threads();
    if (getenv("KINDS")) for (int i = 0; i < g_kinds; i++) {
        for (int k = 0; k < 8; k++) printf("%08X ", g_kind[i].key[k]);
        printf("%u %u\n", g_kind[i].n, g_kind[i].v);
    }
    return 0;
}
