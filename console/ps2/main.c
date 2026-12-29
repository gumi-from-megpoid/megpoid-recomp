/* The game on a PS2: modules for its second processor, clock, controllers, sound, files.
 * The game is where this program was started from: a disc, a USB drive's folder or a computer (host:). What the player
 * makes goes to the first memory card. */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include "ps2.h"
#include "english.h"
#include "gumi_icon.h"
#define NEWLIB_PORT_AWARE
#include <audsrv.h>
#include <dirent.h>
#include <fcntl.h>
#include <fileXio_rpc.h>
#include <iopcontrol.h>
#include <kernel.h>
#include <libcdvd.h>
#include <libpad.h>
#include <loadfile.h>
#include <malloc.h>
#include "rt.h"
#if defined(TRACE) || defined(PROFILE)
#define WATCH
#endif
#include <osd_config.h>
#include <psprecomp/hle.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef SCRIPT                               /* the emulator of tests/ps2.sh has a folder, but no memory card for these modules */
#define CARD "host:MEGPOID"
#else
#define CARD "mc0:/MEGP-39010"        /* the serial number on the disc, SYSTEM.CNF: PCSX2 hides others in some cards */
#endif
#ifdef MC                                   /* a test build that saves to the memory card all the same: tests/pcsx2.sh */
#define SAVES "mc0:/MEGP-39010"
#else
#define SAVES CARD
#endif

/* ---- the clock: the processor's counter, at 294.912 MHz */
uint64_t plat_us(void) {                    /* 125 / 36864 of the processor's count, in 32 bits: this is asked all the time */
    static uint32_t last, rest;
    static uint64_t us;
    uint32_t now;
    __asm__ volatile("mfc0 %0, $9" : "=r"(now));
    uint32_t d = now - last;
    last = now;
    while (d > 0x1000000u) { d -= 0x1000000u; rest += 0x1000000u % 36864u * 125u; us += 0x1000000u / 36864u * 125u + rest / 36864u; rest %= 36864u; }
    rest += d * 125u;
    us += rest / 36864u;
    rest %= 36864u;
    return us;
}
int timespec_get(struct timespec *t, int base) {
    static uint64_t since;
    if (!since) since = (uint64_t)time(NULL) * 1000000u - plat_us();
    const uint64_t now = since + plat_us();
    t->tv_sec = (time_t)(now / 1000000u);
    t->tv_nsec = (long)(now % 1000000u) * 1000;
    return base;
}
extern void *_gp;
#define T1_COUNT (*(volatile uint32_t *)0x10000800)
#define T1_MODE  (*(volatile uint32_t *)0x10000810)
#define T1_COMP  (*(volatile uint32_t *)0x10000820)
#ifdef WATCH        /* where the program is, about once a second, whatever it does */
static volatile uint32_t g_beat, g_profile, g_ticks;
static uint16_t g_hits[0x500000 >> 6];        /* PROFILE=<second>: where the program is, every 2 ms from then on, by 64 bytes */
static int g_beats, g_main;
#endif
static int g_sound, g_sound_wake;
#ifdef LINK
static int g_dog;
static volatile uint32_t g_at_[2], g_irq[8][2], g_irqs;      /* how far the sound's and the reading thread are; where the timer came in */
#define PHASE(i, n) (g_at_[i] = (n))
static volatile uint32_t g_dog_ticks;       /* of 2 ms, since a picture was shown */
#endif
#ifndef PHASE
#define PHASE(i, n) ((void)0)
#endif
static int on_timer(int cause) {            /* every 2 ms the translated program is to look at the clock */
    (void)cause;
#ifdef WATCH
    g_ticks++;
#ifdef PROFILE
    if (g_profile) iSignalSema(g_beats);
#endif
    if (++g_beat >= 400u) { g_beat = 0; iSignalSema(g_beats); }
#endif
    static unsigned sounds;
    if (g_sound && !(++sounds & 1)) iSignalSema(g_sound_wake);
#ifdef LINK
    static unsigned dogs;
    uint32_t sr_, pc_; __asm__ volatile("mfc0 %0, $12\n mfc0 %1, $14" : "=r"(sr_), "=r"(pc_));
    if (g_dog_ticks < 50) { const uint32_t i_ = g_irqs++ & 7; g_irq[i_][0] = sr_; g_irq[i_][1] = pc_; }
    g_dog_ticks++;
    if (!(++dogs & 511) || g_dog_ticks == 25) iSignalSema(g_dog);
#endif
    rt_due = 1;
    T1_MODE |= 0x400;
    __asm__ volatile("sync.l; ei");
    return 0;
}

/* What the compiler asks for in place of the locked instructions that the processor has not: nobody else is there. */
unsigned __atomic_exchange_4(volatile void *p, unsigned v, int order) { (void)order; const unsigned was = *(volatile unsigned *)p; *(volatile unsigned *)p = v; return was; }
unsigned __atomic_fetch_or_4(volatile void *p, unsigned v, int order) { (void)order; const unsigned was = *(volatile unsigned *)p; *(volatile unsigned *)p = was | v; return was; }

static int g_log = -1;
void plat_log(const char *s) {
    printf("%s\n", s);
#if defined(SCRIPT) && !defined(LINK)        /* LINK: the real thing, by ps2link; writing a file there takes a tenth of a second */
    if (g_log < 0) { mkdir(CARD, 0777); g_log = open(CARD "/log.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666); }
    if (g_log >= 0) { write(g_log, s, strlen(s)); write(g_log, "\n", 1); }
                                                 // Play! keeps what is written to itself until the file is closed
    static int lines;
    if (g_log >= 0 && (++lines < 24 || !(lines & 31))) { close(g_log); g_log = open(CARD "/log.txt", O_RDWR); lseek(g_log, 0, SEEK_END); }
#endif
}
#ifdef SCRIPT
static uint64_t g_shown, g_told, g_idle;
static uint32_t g_lates[16][3], g_late_n;
#endif
void plat_watch(uint64_t now) {                 /* every few milliseconds */
#ifdef SCRIPT
    if (g_shown && now - g_shown > 3000000 && now - g_told > 5000000) { g_told = now; rt_threads(); }
#endif
    (void)now;
}
void plat_idle(uint64_t us) {
    const uint64_t from = plat_us();
    plat_watch(from);
    const uint32_t blanks = plat_vblanks();
    while (plat_us() - from < (us < 2000 ? us : 2000) && plat_vblanks() == blanks) {}
#ifdef SCRIPT
    g_idle += plat_us() - from;
#endif
}

/* What is on the disc, by opening it: quicker than asking the driver, which not everything that plays the part of a PS2 can. */
int __real_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st) {
    if (!strncmp(path, "mc", 2)) {              /* the memory card's says yes to what is not there */
        if (__real_stat(path, st)) return -1;
        if (S_ISDIR(st->st_mode)) { DIR *d = opendir(path); if (d) closedir(d); return d ? 0 : -1; }
        const int f = open(path, O_RDONLY);
        if (f >= 0) close(f);
        return f >= 0 ? 0 : -1;
    }
    if (strncmp(path, "cdfs:", 5)) return __real_stat(path, st);
    memset(st, 0, sizeof *st);
    const int f = open(path, O_RDONLY);
    if (f >= 0) { st->st_mode = S_IFREG | 0444; st->st_size = lseek(f, 0, SEEK_END); close(f); return 0; }
    DIR *d = opendir(path);
    if (!d) return -1;
    closedir(d);
    st->st_mode = S_IFDIR | 0555;
    return 0;
}

/* A memory card's files cannot be given another name: a copy is made. The old one goes when the new one is whole. */
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to) {
    if (strncmp(from, "mc", 2)) return __real_rename(from, to);
    enum { SIZE = 32768 };
    char *b = memalign(64, SIZE);
    const int in = b ? open(from, O_RDONLY) : -1, out = in >= 0 ? open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    int n = -1;
    if (out >= 0) while ((n = read(in, b, SIZE)) > 0) if (write(out, b, n) != n) { n = -1; break; }
    if (in >= 0) close(in);
    if (out >= 0 && close(out) < 0) n = -1;     /* 3 is as good as 0 to it */
    free(b);
    if (n) { if (out >= 0) unlink(to); return -1; }
    unlink(from);
    return 0;
}

/* The C library asks this of a file at its first read, to choose a buffer; Play! cannot answer it for the disc. */
int __wrap__fstat(int f, struct stat *st) {
    memset(st, 0, sizeof *st);
    st->st_mode = f < 3 ? S_IFCHR : S_IFREG;
#ifdef LINK
    st->st_blksize = f < 3 ? 1024 : 131072;
    return 0;
#endif
    st->st_blksize = f < 3 ? 1024 : 16384;      /* every read is a trip to the other processor, and mostly to the disc */
    return 0;
}

/* The C library as it is built here never asks for a file's best size, and takes a kilobyte at a time, however much is wanted: a trip to the other processor and to the disc for each.
   A file gets a buffer of a sensible size instead, and what is larger than that goes straight to its place. */
#define BUFFER 8192
void __real___smakebuf_r(struct _reent *r, FILE *f);
void __wrap___smakebuf_r(struct _reent *r, FILE *f) {
    unsigned char *const b = f->_file >= 3 && !(f->_flags & __SNBF) ? malloc(BUFFER) : NULL;
    if (!b) { __real___smakebuf_r(r, f); return; }
    f->_flags |= __SMBF | __SNPT;
    f->_bf._base = f->_p = b; f->_bf._size = BUFFER;
}
static size_t take(void *to, size_t n, FILE *f) {
    size_t got = 0;
    if (n >= BUFFER && (f->_flags & __SRD) && !(f->_flags & (__SRW | __SEOF | __SERR))) {
        if (f->_r > 0) { got = (size_t)f->_r < n ? (size_t)f->_r : n; if (fread(to, 1, got, f) != got) return 0; }
        while (n - got >= BUFFER) {
            const int now = f->_read(_REENT, f->_cookie, (char *)to + got, (int)(n - got));
            if (now <= 0) return got;
            got += (size_t)now;
        }
    }
    return got < n ? got + fread((char *)to + got, 1, n - got, f) : got;
}

/* Reading is a thread's of its own: a disc takes a tenth of a second to find a place, and the sound is not to stop. */
static struct { void *to; size_t n, got; FILE *f; volatile int done; int go, whence; long at; } g_read;      /* without a place to read to it is a seek */
static int g_reading;
/* The language last chosen is kept on the memory card, which takes long: the thread that reads does it when it has nothing to read. */
#define LANGUAGE SAVES "/LANGUAGE"
#define ASPECT   SAVES "/ASPECT"
static volatile int g_keep, g_keep_aspect;
static void keep_language(void) {
    g_keep = 0;
    mkdir(SAVES, 0777);
    const int f = open(LANGUAGE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (f >= 0) { write(f, rt_english ? "en" : "ja", 2); close(f); }
}
static void keep_aspect(void) {
    g_keep_aspect = 0;
    mkdir(SAVES, 0777);
    const int f = open(ASPECT, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (f >= 0) { write(f, gfx_wide ? "16:9" : "4:3", gfx_wide ? 4 : 3); close(f); }
}
/* A song's music is read in pieces of one size, one behind the other, each when it is almost too late. So when a second
 * such piece has been asked for the next is read right after it, and is here when the game wants it. The file is then
 * further on than the game knows, by what is kept. */
static struct { uint8_t *b; FILE *f; long at; size_t have; volatile int busy; } g_ahead;
static struct { FILE *f; long end; size_t n; } g_last;
static long place(FILE *f) { return g_ahead.f == f ? g_ahead.at : ftell(f); }
static size_t serve(void *to, size_t n, FILE *f) {
    if (g_ahead.f != f) return take(to, n, f);
    const size_t k = n < g_ahead.have ? n : g_ahead.have;
    memcpy(to, g_ahead.b, k);
    g_ahead.f = NULL;
    if (k < g_ahead.have) fseek(f, g_ahead.at + (long)k, SEEK_SET);
    return k < n ? k + take((uint8_t *)to + k, n - k, f) : k;
}
static int look_for(FILE *f, long at, int whence) {
    if (g_ahead.f == f) {
        if (whence == SEEK_CUR) { at += g_ahead.at; whence = SEEK_SET; }
        if (whence == SEEK_SET && at == g_ahead.at) return 0;       /* the game says before each piece where it is */
        g_ahead.f = NULL;
    }
    return fseek(f, at, whence);
}
long rt_tell(FILE *f) {
    while (g_ahead.busy) {}
    return place(f);
}
void rt_closing(FILE *f) {
    while (g_ahead.busy) {}                 /* the thread that reads ranks higher */
    if (g_ahead.f == f) g_ahead.f = NULL;
    if (g_last.f == f) g_last.f = NULL;
}
static void reader(void *x) {
    (void)x;
    for (;;) {
        PHASE(1, 0);
        while (g_read.done) { if (g_keep) keep_language(); else if (g_keep_aspect) keep_aspect(); else WaitSema(g_read.go); }
        PHASE(1, 1);
        FILE *const f = g_read.f;
        const size_t n = g_read.n;
        if (!g_read.to) { g_read.got = (size_t)look_for(f, g_read.at, g_read.whence); g_read.done = 1; continue; }
        const long at = place(f);
        g_read.got = serve(g_read.to, n, f);
        const int more = n >= 16384 && n <= 65536 && g_read.got == n && g_last.f == f && g_last.end == at && g_last.n == n && (g_ahead.b || (g_ahead.b = memalign(64, 65536)));
        g_last.f = f; g_last.end = at + (long)n; g_last.n = n;
        g_ahead.busy = more;
        g_read.done = 1;
        if (more) {
            g_ahead.have = take(g_ahead.b, n, f);
            g_ahead.at = at + (long)n;
            g_ahead.f = f;
            g_ahead.busy = 0;
        }
    }
}
size_t rt_read(void *to, size_t n, FILE *f) {
#ifdef READS
    const uint32_t from__ = (uint32_t)(plat_us() / 1000); const long at__ = place(f);
#endif
    if (!g_read.go || !rt_may_wait()) { while (g_ahead.busy) {} return serve(to, n, f); }
    while (g_reading) psp_threadman_sleep_us(500);
    g_reading = 1;
#ifdef LINK
    static uint32_t bytes, us, reads; const uint32_t from_ = (uint32_t)plat_us();
#endif
    g_read.to = to; g_read.n = n; g_read.f = f; __asm__ volatile("" : : : "memory"); g_read.done = 0;
    SignalSema(g_read.go);                  /* it ranks higher, and is done already if there was something left to give */
    while (!g_read.done) psp_threadman_sleep_us(300);
    const size_t got = g_read.got;
#ifdef READS                                 /* a test: every read, where and how long */
    { char l_[100]; snprintf(l_, sizeof l_, "R %u %p %ld %u: %u ms", (unsigned)from__, (void *)f, at__, (unsigned)n, (unsigned)(plat_us() / 1000) - (unsigned)from__); plat_log(l_); }
#endif
#ifdef LINK
    us += (uint32_t)plat_us() - from_; bytes += got; reads++; { static unsigned by[8], all; by[n < 64 ? 0 : n < 1024 ? 1 : n < 4096 ? 2 : n < 8192 ? 3 : n < 16384 ? 4 : n < 65536 ? 5 : n < 262144 ? 6 : 7]++; if (!(++all & 63)) printf("\nREADS %u: <64 %u <1K %u <4K %u <8K %u <16K %u <64K %u <256K %u more %u\n", all, by[0], by[1], by[2], by[3], by[4], by[5], by[6], by[7]); }
    if (us > 3000000) { char s[80]; snprintf(s, sizeof s, "read %u KB, %u reads, %u ms", (unsigned)bytes / 1024, (unsigned)reads, (unsigned)us / 1000); plat_log(s); bytes = us = reads = 0; }
#endif
    g_reading = 0;
    return got;
}
int rt_seek(FILE *f, long at, int whence) {
    if (!g_read.go || !rt_may_wait()) { while (g_ahead.busy) {} return look_for(f, at, whence); }
    while (g_reading) psp_threadman_sleep_us(500);
    g_reading = 1;
    g_read.to = NULL; g_read.f = f; g_read.at = at; g_read.whence = whence; __asm__ volatile("" : : : "memory"); g_read.done = 0;
    SignalSema(g_read.go);
    while (!g_read.done) psp_threadman_sleep_us(300);
    const int bad = (int)g_read.got;
    g_reading = 0;
    return bad;
}

/* ---- the controllers: the PSP's buttons have the places and the numbers they have here */
static uint8_t g_pad[2][256] __attribute__((aligned(64)));
static int g_pads;
#ifdef SCRIPT
static int g_shot;
static void keep(const void *p, uint32_t n) { write(g_shot, p, n); }
int rt_dump_at;                             /* a frame to be written down whole for tests/ps2_frame.c: its number and 1 */
void rt_dump(const void *state, uint32_t n, uint32_t pc) {
    static uint32_t head[4] __attribute__((aligned(64)));
    char name[64];
    snprintf(name, sizeof name, CARD "/frame%02d.bin", rt_dump_at - 1);
    const int f = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    head[0] = 0x454D5246; head[1] = n; head[2] = pc; head[3] = 0x00A00000;
    write(f, head, 16);
    write(f, state, n);
    for (uint32_t a = head[3]; a < 0x02000000; a += 0x100000) write(f, (const void *)a, 0x100000);
    close(f);
    rt_dump_at = -rt_dump_at;
}
static void shot(int i) {
    char name[64];
    snprintf(name, sizeof name, CARD "/shot%02d.bin", i);
    g_shot = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    gfx_shot(keep);
    close(g_shot);
}
/* The frames of an earlier test (frameNN.bin beside the log), each drawn again and again: what it takes, and what comes
 * of it. Several numbers at once would be of use only for the real thing; here the emulator's have to do. */
void ge_again(uint32_t pc);
static void bench(void) {
    static uint32_t head[4] __attribute__((aligned(64)));
    static ge_state was;
    const uint32_t low = 0x00A3F900u;       /* C's own is below */
    for (int i = 0; i < 100; i++) {
        char name[64], s[200];
        snprintf(name, sizeof name, CARD "/frame%02d.bin", i);
        const int f = open(name, O_RDONLY);
        if (f < 0) continue;
        read(f, head, 16);
        read(f, &was, sizeof was);
        lseek(f, 16 + (int)sizeof was + (int)(low - head[3]), SEEK_SET);
        for (uint32_t a = low; a < 0x02000000; a += 0x100000) read(f, (void *)a, 0x02000000 - a < 0x100000 ? 0x02000000 - a : 0x100000);
        close(f);
        gfx_touched(0, 0);
        uint32_t cpu = 0, gs = 0, most = 0;
        gfx_counts c = { 0 };
        for (int k = 0; k < 20; k++) {
            ge = was;
            ge.dirty = D_ALL;
            gfx_idle();
            if (k == 8) { cpu = gs = most = 0; c = gfx_count; }
            const uint64_t t0 = plat_us(), waited = gfx_waited;
            ge_again(head[2]);
            gfx_flip(0, 0, 0);
            const uint64_t t1 = plat_us();
            gfx_idle();
            const uint32_t t = (uint32_t)(t1 - t0), g = (uint32_t)(plat_us() - t1);
            cpu += t - (uint32_t)(gfx_waited - waited); gs += g;
            if (t - (uint32_t)(gfx_waited - waited) > most) most = t - (uint32_t)(gfx_waited - waited);
        }
        snprintf(s, sizeof s, "frame %2d: processor %5u us, at most %5u; then the graphics %5u; %u draws, %u vertices, %u batches cut, %u textures sent, chain %u KB", i, (unsigned)cpu / 12, (unsigned)most, (unsigned)gs / 12,
                 (unsigned)(gfx_count.prims - c.prims) / 12, (unsigned)(gfx_count.vertices - c.vertices) / 12, (unsigned)(gfx_count.cut - c.cut) / 12, (unsigned)(gfx_count.converted - c.converted), (unsigned)gfx_count.ring / 1024);
        plat_log(s);
        shot(i);
    }
    plat_log("threads 0");
    close(g_log);
    SleepThread();
}
static uint32_t script(void) {              /* a test: "seconds:button" lines in script.txt */
    static struct { float at; uint32_t b; } S[128];
    static int n = -1;
    static uint64_t start;
    if (n < 0) {
        FILE *f = fopen(CARD "/script.txt", "r");
        char line[64];
        n = 0;
        while (f && n < 128 && fgets(line, sizeof line, f)) { char *e; S[n].at = strtof(line, &e); S[n++].b = strtoul(e, NULL, 16); }
        if (f) fclose(f);
        start = plat_us();
    }
    const float t = (float)(plat_us() - start) / 1e6f;
    if (rt_dump_at < 0) { shot(-rt_dump_at - 1); rt_dump_at = 0; }
    uint32_t b = 0;
    for (int i = 0; i < n; i++) if (t >= S[i].at && t < S[i].at + 0.1f && !(S[i].b >> 31)) b |= S[i].b & 0xFFFFFF;
    for (int i = 0; i < n; i++) if (S[i].b == 0x40000000 && t >= S[i].at) rt_stop("the script ends");
    for (int i = 0; i < n; i++) if (S[i].b >> 31 && t >= S[i].at) {
        if (S[i].b == 0xFFFFFFFE) { if (rt_dump_at) continue; rt_dump_at = i + 1; }
        else shot(i);
        S[i].b = 0;
    }
    return b;
}
#endif
static void buttons(void) {
    uint32_t b = 0;
    uint8_t x = 128, y = 128;
    uint32_t other = 0, toggle_aspect = 0;                     /* the other language: the right stick pressed, or select with L and R; L2+R2+SELECT toggles 4:3/16:9 */
    for (int i = 0; i < g_pads; i++) {
        static int analog[2];
        struct padButtonStatus s;
        const int st = padGetState(i, 0);
        if (st == PAD_STATE_DISCONN || st == PAD_STATE_FINDPAD) analog[i] = 0;     /* the request itself makes it busy for a while too */
        if (st != PAD_STATE_STABLE && st != PAD_STATE_FINDCTP1) continue;
        if (!analog[i]) analog[i] = padSetMainMode(i, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_UNLOCK);
        if (!padRead(i, 0, &s)) continue;
        const uint32_t h = 0xFFFFu ^ s.btns;
        if ((h & 0x301) == 0x301) toggle_aspect = 1;
        other |= h & 4;
        b |= (h & 0xF0F9) | (h & 0x500 ? 0x100 : 0) | (h & 0xA00 ? 0x200 : 0);
        if (s.mode >> 4 == 7 && (s.ljoy_h < 100 || s.ljoy_h > 156 || s.ljoy_v < 100 || s.ljoy_v > 156)) { x = s.ljoy_h; y = s.ljoy_v; }
    }
#ifdef SCRIPT
    { const uint32_t s = script(); b |= s & ~4u; other |= s & 4; }
#endif
    static int held_aspect;
    if (toggle_aspect && !held_aspect) {
        gfx_set_wide(!gfx_wide);
        g_keep_aspect = 1;
        SignalSema(g_read.go);
        b &= ~0x301u;
    }
    held_aspect = toggle_aspect != 0;
    if (!toggle_aspect && (b & 0x301) == 0x301) { other = 1; b &= ~0x301u; }
    static int held;
    if (other && !held) {
        rt_english = !rt_english;
        gfx_language();
        g_keep = 1;
        SignalSema(g_read.go);
    }
    held = other != 0;
    psp_ctrl_set(b, x, y);
}

extern uint32_t ge_commands;
extern volatile uint32_t g_sound_late, g_sound_lost, g_sound_out;
void gfx_shown(void) {
#ifdef LINK
    g_dog_ticks = 0;
#ifdef HANG
    if (plat_us() > 15000000) for (;;) {}
#endif
#endif
    buttons();
#ifdef LIFE                                 /* a test that nobody plays: the player's life, of 100, is found by the numbers behind it, and kept at 40 */
    {
        static const uint32_t SIGN[] = { 0x42200000, 0x42A00000, 0x41980000, 0, 0x3E800000, 0x3E800000, 0x3E4CCCCD, 0x3E4CCCCD };
        static uint32_t *life, *at = (uint32_t *)0x00A40000;
        if (life && memcmp(life + 2, SIGN, sizeof SIGN)) life = NULL;
        for (int k = 0; !life && k < 0x10000; k++, at++) { if ((uint32_t)at >= 0x01DF0000) at = (uint32_t *)0x00A40000; if (at[2] == SIGN[0] && !memcmp(at + 2, SIGN, sizeof SIGN)) { life = at; printf("\nLIFE at %p\n", (void *)at); } }
        if (life && *(float *)life > 0 && *(float *)life < 40) *(float *)life = 40;
    }
#endif
#ifdef SLOW                                 /* a test: as if the processor needed so many microseconds more for each picture */
    if (plat_us() > 45000000) { const uint64_t from_ = plat_us(); while (plat_us() - from_ < SLOW) {} }
#endif
#ifdef SCRIPT
    static uint64_t last, idle, waited;
    static gfx_counts was;
    static uint32_t most, over;             /* the busiest picture of the second, and how many took longer than a refresh */
    static uint64_t before, idle_before, waited_before;
    const uint64_t now = plat_us();
    g_shown = now;
    const uint32_t took = (uint32_t)(now - before - (g_idle - idle_before) - (gfx_waited - waited_before));
    before = now; idle_before = g_idle; waited_before = gfx_waited;
    if (took > most) most = took;
    if (took > 16683) over++;
#ifdef LINK
    if (now - last >= 5000000) {            /* a line on its way to the computer holds the game up for some 40 ms */
#else
    if (now - last >= 1000000) {
#endif
        char s[340];
        const uint32_t n = gfx_count.frames - was.frames;
        snprintf(s, sizeof s, "%.1f s: %u pictures, busy %u us each, at most %u, %u too long, pace %u, sound late %u lost %u left out %u, waited %u, %u prims, %u vertices, %u textures sent, chain %u KB, dropped %u, in parts %u, C heap %u KB", (double)now / 1e6, (unsigned)n,
                 (unsigned)((now - last - (g_idle - idle) - (gfx_waited - waited)) / (n + 1)), (unsigned)most, (unsigned)over, (unsigned)rt_pace, (unsigned)g_sound_late, (unsigned)g_sound_lost, (unsigned)g_sound_out, (unsigned)((gfx_waited - waited) / (n + 1)), (unsigned)(gfx_count.prims - was.prims), (unsigned)(gfx_count.vertices - was.vertices),
                 (unsigned)(gfx_count.converted - was.converted), (unsigned)gfx_count.ring / 1024, (unsigned)gfx_count.dropped, (unsigned)gfx_count.spilled, (unsigned)mallinfo().uordblks / 1024);
        plat_log(s);
        { int k = snprintf(s, sizeof s, "late (output:ms gap@ms):"); static uint32_t told_; if (g_late_n - told_ > 16) told_ = g_late_n - 16; for (; told_ != g_late_n && k < (int)sizeof s - 40; told_++) { const uint32_t *l = g_lates[told_ & 15]; k += snprintf(s + k, sizeof s - (size_t)k, " %u:%u@%u", (unsigned)l[0], (unsigned)l[1], (unsigned)l[2]); } if (k > 30) plat_log(s); }
        last = now;
        idle = g_idle;
        waited = gfx_waited;
        was = gfx_count;
        most = over = 0;
    }
#endif
}

/* ---- sound: the game's outputs added up here, and sent as one.
 * The sound chip takes 48000 samples a second, by the same crystal as the processor's counter: exactly the game's 44100
 * by the game's clock. So they are made 48000 here, evenly; audsrv's own way of doing that is a little off (470 samples
 * for 470.4), and what then is too much would have to be left out, which is heard as a change of pitch.
 * A thread of its own does it, which goes before all others: whatever the game is at, the sound does not wait, and while
 * the other processor is asked something the game goes on. */
#define RING 16384u                         /* samples: 0.37 s */
#define PART 256u                           /* of the chip's samples */
#define QUEUE (1536 * 4)                    /* 32 ms, in bytes, are with the sound chip; the game is LEAD ahead of that */
#define LEAD  50000u                        /* microseconds */
#define AHEAD (int32_t)(LEAD * 441 / 10000 + 512 + PART)
#define EVEN  15414067                      /* 44100 / 48000 in 2^24ths */
static int32_t g_mix[RING * 2];
static int g_sound, g_sound_wake;
static volatile uint32_t g_sent;            /* samples of the game's that are used up */
static uint32_t g_at[16];                   /* where each output goes on */
volatile uint32_t g_sound_late, g_sound_lost, g_sound_out;        /* blocks, blocks, samples */
static void on_audio(int slot, const int16_t *p, uint32_t n, int stereo, uint32_t vl, uint32_t vr) {
    if (!g_sound || slot < 0 || slot >= 16) return;
#ifdef SCRIPT                               /* which output, by how many milliseconds */
    { const int32_t gap = (int32_t)(g_sent - g_at[slot]); if (gap > 0) { uint32_t *l = g_lates[g_late_n++ & 15]; l[0] = (uint32_t)slot; l[1] = (uint32_t)gap / 44; l[2] = g_sent / 44; } }
#endif
    if ((int32_t)(g_at[slot] - g_sent) < 0) { g_at[slot] = g_sent + PART; g_sound_late++; }     /* it begins, or came too late */
    if (g_at[slot] + n - g_sent > RING - PART) { g_sound_lost++; return; }                      /* too far ahead */
    while (n) {                             /* some at a time: the thread below may come in between, but not within */
        const uint32_t k = n < 64 ? n : 64;
        DIntr();
        uint32_t at = g_at[slot];
        if ((int32_t)(at - g_sent) < 0) at = g_sent;
        for (uint32_t i = 0; i < k; i++, at++) {
            int32_t *m = g_mix + (at % RING) * 2;
            const int l = *p++, r = stereo ? *p++ : l;
            m[0] += l * (int32_t)vl >> 15;
            m[1] += r * (int32_t)vr >> 15;
        }
        g_at[slot] = at;
        EIntr();
        n -= k;
    }
}
static int16_t clip16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static uint32_t g_step = EVEN;
static void sound_part(int16_t *o) {
    static uint32_t part;                   /* of the way from one sample to the next, in 2^24ths */
    uint32_t at = g_sent;
    /* what little the clocks differ all the same (the game's blocks are counted in whole microseconds) is taken up by at
     * most 1 part in 4000, slowly: a 230th of a semitone */
    int32_t most = -1;
    for (int i = 0; i < 16; i++) { const int32_t d = (int32_t)(g_at[i] - at); if (d > most) most = d; }
    /* After a time in which the sound chip took nothing the game is far ahead, and would stay it: what is heard would be
     * late. If it has been that for a third of a second, that much is left out, at once. */
    static int32_t least = 0x7FFFFFFF;
    static int parts;
    if (most < least) least = most;
    if (++parts == 64) {
        if (least - AHEAD > 1000) g_sound_out += (uint32_t)(least - AHEAD);
        for (int32_t out = least - AHEAD > 1000 ? least - AHEAD : 0; out > 0; out--, at++) { int32_t *z = g_mix + (at % RING) * 2; z[0] = z[1] = 0; }
        parts = 0;
        least = 0x7FFFFFFF;
    }
    int32_t more = 0;
    if (most > 0) { more = (most - AHEAD) / 8; if (more > 250) more = 250; if (more < -250) more = -250; }
    const uint32_t to = (uint32_t)(EVEN + EVEN / 1000 * more / 1000);
    g_step += (uint32_t)((int32_t)(to - g_step) / 16);
    for (uint32_t i = 0; i < PART * 2; i += 2) {
        const int32_t *a = g_mix + (at % RING) * 2, *b = g_mix + ((at + 1) % RING) * 2;
        const int32_t t = (int32_t)(part >> 10);        /* 14 bits */
        const int32_t l0 = clip16(a[0]), r0 = clip16(a[1]), l1 = clip16(b[0]), r1 = clip16(b[1]);
        o[i] = (int16_t)(l0 + ((l1 - l0) * t >> 14));
        o[i + 1] = (int16_t)(r0 + ((r1 - r0) * t >> 14));
        part += g_step;
        if (part >> 24) { part &= 0xFFFFFF; int32_t *z = g_mix + (at % RING) * 2; z[0] = z[1] = 0; at++; }
    }
    g_sent = at;
}
static uint8_t g_loud[8192] __attribute__((aligned(16)));
static void sounder(void *x) {
    static int16_t part[PART * 2] __attribute__((aligned(64)));
    int empty = 0;
    (void)x;
    for (;;) {
        PHASE(0, 0);
        WaitSema(g_sound_wake);
        PHASE(0, 1);
        const int room = audsrv_available();
        PHASE(0, 2);
        if (room > empty) empty = room;
        for (int more = QUEUE - (empty - room); more >= (int)sizeof part; more -= (int)sizeof part) {
            sound_part(part);
#ifdef SOUND                                    /* SOUND=<second>: ten seconds of it in a file */
            static int f = -1;
            const uint32_t now = g_sent / 44100;
            if (now >= SOUND && now < SOUND + 10) { if (f < 0) f = open("host:sound.pcm", O_WRONLY | O_CREAT | O_TRUNC, 0666); write(f, part, sizeof part); }
            else if (f >= 0) { close(f); f = -1; }
#endif
            PHASE(0, 3);
            audsrv_play_audio((const char *)part, sizeof part);
            PHASE(0, 4);
        }
    }
}

/* ---- the second processor's modules, which are in this program: see irx.s */
#define MODULE(n) extern uint8_t n##_irx[], n##_irx_end[]
MODULE(iomanX); MODULE(fileXio); MODULE(sio2man); MODULE(padman); MODULE(mcman); MODULE(mcserv); MODULE(cdfs); MODULE(libsd); MODULE(audsrv);
MODULE(usbd); MODULE(bdm); MODULE(bdmfs_fatfs); MODULE(usbmass_bd);
static int load(const char *name, void *from, void *end) {
    int result = 0;
    const int id = SifExecModuleBuffer(from, (uint32_t)((uint8_t *)end - (uint8_t *)from), 0, NULL, &result);
    if (id < 0 || result == 1) { printf("module %s: %d, %d\n", name, id, result); return -1; }
    return 0;
}
#define LOAD(n) load(#n, n##_irx, n##_irx_end)

#ifdef LINK
/* A test on the real thing, by ps2link. If no picture has been shown for a while, it tells where every thread is: the
 * kernel's table of them is found by the sound's thread, of which it is known what is in it. Then, as at the end, all is
 * stopped: ps2link could not start again under a timer and threads that go on. */
typedef struct { uint32_t prev, next, status, pc, sp, gp; uint16_t now, first; uint32_t wait, sema, wakeups, attr, option, entry, argc, argv, bottom, size, root, heap; } tcb;
static volatile int g_faults;
static int g_dog, g_sound_thread, g_main_thread, g_read_thread;
static void link_end(void) {
    T1_MODE = 0;
    DisableIntc(INTC_TIM1);
    DisableIntc(INTC_VBLANK_S);
    TerminateThread(g_sound_thread);
    TerminateThread(g_read_thread);
    /* at most a second; then what hangs is reset, or the next start would hang too */
    uint32_t c0, c1; __asm__ volatile("mfc0 %0, $9" : "=r"(c0));
    do __asm__ volatile("mfc0 %0, $9" : "=r"(c1)); while ((!(*(volatile uint32_t *)0x12001000 & 2) || *(volatile uint32_t *)0x10009000 & 0x100) && c1 - c0 < 295000000u);
    if (c1 - c0 >= 295000000u) {
        *(volatile uint32_t *)0x1000F590 = *(volatile uint32_t *)0x1000F520 | 0x10000;
        *(volatile uint32_t *)0x10009000 = 0;
        *(volatile uint32_t *)0x1000F590 = *(volatile uint32_t *)0x1000F520 & ~0x10000u;
        __asm__ volatile("sync.p\n cfc2 $8, $28\n ori $8, $8, 0x0200\n ctc2 $8, $28\n sync.p" : : : "$8");
        *(volatile uint32_t *)0x10003C10 = 1;
        *(volatile uint32_t *)0x10003000 = 1;
        *(volatile uint64_t *)0x12001000 = 0x200;
        __asm__ volatile("sync.l");
        printf("the graphics did not end and were reset\n");
    }
}
/* A mistake the processor stops at: which, where, and all registers; then that thread sleeps, and the dog tells. */
uint64_t g_fault[40] __attribute__((aligned(64)));
uint8_t g_fault_stack[4096] __attribute__((aligned(64)));
extern void fault_entry(void);
__asm__(".text\n .set push\n .set noat\n .set noreorder\n .align 6\n .globl fault_entry\n .ent fault_entry\nfault_entry:\n"
        " lui $26, %hi(g_fault)\n addiu $26, $26, %lo(g_fault)\n"
        " .irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,27,28,29,30,31\n sd $\\n, \\n*8($26)\n .endr\n"
        " mfc0 $8, $14\n sd $8, 256($26)\n mfc0 $8, $13\n sd $8, 264($26)\n mfc0 $8, $8\n sd $8, 272($26)\n mfc0 $8, $12\n sd $8, 280($26)\n"
        " lui $8, %hi(fault_told)\n addiu $8, $8, %lo(fault_told)\n mtc0 $8, $14\n sync.p\n"
        " lui $29, %hi(g_fault_stack + 4000)\n addiu $29, $29, %lo(g_fault_stack + 4000)\n lui $28, %hi(_gp)\n addiu $28, $28, %lo(_gp)\n nop\n eret\n nop\n .end fault_entry\n .set pop");
void __attribute__((used)) fault_told(void) { __asm__ volatile("addiu $29, $29, -96"); g_faults = 1; SignalSema(g_dog); for (;;) SleepThread(); }
static void faults(void) {
    for (int i = 1; i < 4; i++) SetVTLBRefillHandler(i, fault_entry);
    for (int i = 4; i < 8; i++) SetVCommonHandler(i, fault_entry);
    for (int i = 10; i < 14; i++) SetVCommonHandler(i, fault_entry);
    FlushCache(0); FlushCache(2);
}
/* the link drops what comes too fast */
#define say(...) do { for (int twice_ = 0; twice_ < 2; twice_++) { printf(__VA_ARGS__); uint32_t c0_, c1_; __asm__ volatile("mfc0 %0, $9" : "=r"(c0_)); do __asm__ volatile("mfc0 %0, $9" : "=r"(c1_)); while (c1_ - c0_ < 6000000u); } } while (0)
static void dog(void *x) {
    static uint32_t regs[168];
    char s[200];
    (void)x;
    for (;;) {
        WaitSema(g_dog);
        if (g_dog_ticks >= 25 && g_dog_ticks < 40) {        /* 50 ms without a picture: at what? */
            static uint32_t place, told; static tcb m;
            if (g_irqs - told < 750) continue;
            told = g_irqs;
            ee_kmode_enter();
            for (uint32_t a = 0x80010000; a < 0x80030000 && !place; a += 4) { const tcb *k = (const tcb *)a; if (k->entry == (uint32_t)(uintptr_t)sounder && k->bottom == (uint32_t)(uintptr_t)g_loud && k->size == 8192) place = a - (uint32_t)(g_sound_thread - g_main_thread) * sizeof(tcb); }
            if (place) m = *(const tcb *)place;
            ee_kmode_exit();
            int n = snprintf(s, sizeof s, "HELD at %08X:", (unsigned)m.pc);
            if (m.sp > 0x100000 && m.sp < 0x1FFF000) for (const uint32_t *u = (const uint32_t *)m.sp + 124, *e = u + 400; u < e && n < 170; u++) if (*u > 0x101000 && *u < 0x5C0000 && !(*u & 3) && ((((const uint32_t *)*u)[-2] >> 26) == 3 || (((const uint32_t *)*u)[-2] & 0xFC00003F) == 9)) n += snprintf(s + n, sizeof s - n, " %X", (unsigned)*u);
            printf("\n%s\n", s);
            continue;
        }
        static unsigned beats;
        if (!(++beats & 7) && g_dog_ticks > 1000) printf("\nBEAT %u: last picture %u ms ago, sound at step %u, reading at %u of %u\n", beats, (unsigned)g_dog_ticks * 2, (unsigned)g_at_[0], (unsigned)g_at_[1], (unsigned)g_read.n);
        if (g_dog_ticks < 6000 && !g_faults) continue;
        *(volatile uint64_t *)0x120000E0 = 0x0000FF;       /* red around the picture */
        say("FROZEN: %s\n", g_faults ? "the processor stopped at a mistake" : "no picture for 12 s");
        if (g_faults) {
            say("FAULT at %08X, cause %08X (%u), address %08X, status %08X, thread by sp %08X\n", (unsigned)g_fault[32], (unsigned)g_fault[33], (unsigned)g_fault[33] >> 2 & 31, (unsigned)g_fault[34], (unsigned)g_fault[35], (unsigned)g_fault[29]);
            for (int j = 0; j < 32; j += 4) say(" r%-2d %016llX %016llX %016llX %016llX\n", j, (unsigned long long)g_fault[j], (unsigned long long)g_fault[j + 1], (unsigned long long)g_fault[j + 2], (unsigned long long)g_fault[j + 3]);
            const uint32_t sp_ = (uint32_t)g_fault[29] & ~15u;
            if (sp_ > 0x100000 && sp_ < 0x1FFF000) for (int j = 0; j < 64; j += 8) { const uint32_t *u = (const uint32_t *)sp_ + j; say(" sp+%03X %08X %08X %08X %08X %08X %08X %08X %08X\n", j * 4, (unsigned)u[0], (unsigned)u[1], (unsigned)u[2], (unsigned)u[3], (unsigned)u[4], (unsigned)u[5], (unsigned)u[6], (unsigned)u[7]); }
        }
#define R(a) ((unsigned)*(volatile uint32_t *)(a))
        { uint32_t vu; __asm__ volatile("cfc2 %0, $29" : "=r"(vu));
          say("D1 %08X MADR %08X QWC %X TADR %08X ASR %08X STAT %08X\n", R(0x10009000), R(0x10009010), R(0x10009020), R(0x10009030), R(0x10009040), R(0x1000E010));
          say("VIF1 %08X code %08X num %X err %X GIF %08X CSR %08X VPU %08X SBUS %08X INTC %08X %08X\n", R(0x10003C00), R(0x10003C80), R(0x10003C70), R(0x10003C20), R(0x10003020), R(0x12001000), (unsigned)vu, R(0x1000F230), R(0x1000F000), R(0x1000F010));
          say("SIF0 %08X SIF1 %08X quit %d read busy: %u of %p done %d\n", R(0x1000C000), R(0x1000C400), (int)rt_quit, (unsigned)g_read.n, g_read.to, g_read.done); }
        say("sound at step %u, reading at %u, timer %u\n", (unsigned)g_at_[0], (unsigned)g_at_[1], (unsigned)g_irqs);
        for (int i = 0; i < 8; i += 2) say("timer in %08X %08X, %08X %08X\n", (unsigned)g_irq[i][0], (unsigned)g_irq[i][1], (unsigned)g_irq[i + 1][0], (unsigned)g_irq[i + 1][1]);
        /* the kernel's table: from the sound's place in it, up and down as long as they look like threads */
        static tcb t[64]; uint32_t at = 0; int n = 0;
        ee_kmode_enter();
        for (uint32_t a = 0x80010000; a < 0x80030000 && !at; a += 4) { const tcb *k = (const tcb *)a; if (k->entry == (uint32_t)(uintptr_t)sounder && k->bottom == (uint32_t)(uintptr_t)g_loud && k->size == 8192) at = a; }
        if (at) for (int i = -60; i < 60 && n < 64; i++) { const tcb *k = (const tcb *)(at + (uint32_t)i * sizeof(tcb)); if ((k->status == 1 || k->status == 2 || k->status == 4 || k->status == 16) && k->now <= 128 && k->entry < 0x2000000) { t[n] = *k; t[n++].argc = (uint32_t)i; } }
        ee_kmode_exit();
        say("the sound at %08X; %d threads; main %d sound %d read %d\n", (unsigned)at, n, g_main_thread, g_sound_thread, g_read_thread);
        for (int i = 0; i < n; i++) {
            snprintf(s, sizeof s, "T%d status %X pc %08X sp %08X prio %u wait %u sema %d entry %08X", (int)t[i].argc, (unsigned)t[i].status, (unsigned)t[i].pc, (unsigned)t[i].sp, t[i].now, (unsigned)t[i].wait, (int)t[i].sema, (unsigned)t[i].entry);
            say("%s\n", s);
            if (t[i].entry >= 0x100000 && t[i].sp > 0x100000 && t[i].sp < 0x1FFFF00 - 2048) {
                memcpy(regs, (const void *)t[i].sp, sizeof regs);
                for (int j = 0; j < 40; j += 8) { int m = 0; for (int k = 0; k < 8; k++) m += snprintf(s + m, sizeof s - m, " %08X", (unsigned)regs[(j + k) * 4]); say(" T%d %d%s\n", (int)t[i].argc, j, s); }
                const uint32_t *u = (const uint32_t *)(t[i].sp + 672);
                for (int j = 0; j < 64; j += 8) { int m = 0; for (int k = 0; k < 8; k++) m += snprintf(s + m, sizeof s - m, " %08X", (unsigned)u[j + k]); say(" T%d +%d%s\n", (int)t[i].argc, j, s); }
            }
        }
        rt_threads();
        if (!(R(0x1000C000) & 0x100)) {
            sceSifSetDChain();
            for (uint32_t c0_ = 0, c1_ = 0, once = 1; once || c1_ - c0_ < 60000000u; once = 0) { if (once) __asm__ volatile("mfc0 %0, $9" : "=r"(c0_)); __asm__ volatile("mfc0 %0, $9" : "=r"(c1_)); }
            say("the answers' channel was off and is on again: %08X, sound at step %u, reading at %u\n", R(0x1000C000), (unsigned)g_at_[0], (unsigned)g_at_[1]);
        } else say("the answers' channel is on\n");
        if (g_faults) {
            static uint32_t k_[64 + 48]; const uint32_t sp_ = (uint32_t)g_fault[29] & ~15u, ra_ = (uint32_t)g_fault[31] & ~15u, pc_ = (uint32_t)g_fault[32] & ~15u;
            #define SHOW_(what, a, n) if ((a) >= 0x80000000u && (a) < 0x81F00000u) { ee_kmode_enter(); memcpy(k_, (const void *)(a), (n) * 4); ee_kmode_exit(); for (int j = 0; j < (n); j += 8) say(what "%08X: %08X %08X %08X %08X %08X %08X %08X %08X\n", (unsigned)(a) + j * 4, (unsigned)k_[j], (unsigned)k_[j + 1], (unsigned)k_[j + 2], (unsigned)k_[j + 3], (unsigned)k_[j + 4], (unsigned)k_[j + 5], (unsigned)k_[j + 6], (unsigned)k_[j + 7]); }
            for (int twice = 0; twice < 2; twice++) {
            say("FAULT at %08X, cause %08X (%u), address %08X, status %08X, thread by sp %08X\n", (unsigned)g_fault[32], (unsigned)g_fault[33], (unsigned)g_fault[33] >> 2 & 31, (unsigned)g_fault[34], (unsigned)g_fault[35], (unsigned)g_fault[29]);
                SHOW_("K sp ", sp_, 64) SHOW_("K ra ", ra_ - 64, 48) SHOW_("K pc ", pc_ - 64, 32)
            }
        }
        say("threads 99\n");
        TerminateThread(g_main_thread);
        link_end();
        SleepThread();
    }
}
#endif
void rt_counts(void);
#ifdef WATCH        /* how far the start gets */
extern uint32_t rt_save[];
static void watcher(void *x) {
    (void)x;
    for (;;) {
        WaitSema(g_beats);
#ifdef PROFILE                              /* from second PROFILE on, for ten seconds */
        static int done;
        if (g_profile) {                    /* where the kernel (of this BIOS: ps2/ps2.BIN) keeps a thread's place */
            ee_kmode_enter();
            const uint32_t pc = *(volatile uint32_t *)(uintptr_t)(0x8001A640u + (uint32_t)g_main * 0x4C + 12);
            ee_kmode_exit();
            g_hits[pc >= 0x100000 && pc < 0x600000 ? (pc - 0x100000) >> 6 : 0]++;
        }
        if (!done && !g_profile && g_ticks > PROFILE * 500u) g_profile = 1;
        else if (g_profile && g_ticks > (PROFILE + 10) * 500u) { g_profile = 0; done = 1; const int f = open("host:profile.bin", O_WRONLY | O_CREAT | O_TRUNC, 0666); write(f, g_hits, sizeof g_hits); close(f); }
        continue;
#endif
        char n[60], s[1800];
        static int i;
        snprintf(n, sizeof n, "host:pc-%02d.txt", i++ % 30);
const uint32_t *t = (const uint32_t *)(0x11000 + 56 * (g_main - 1));     /* as Play! keeps a thread */
        const uint32_t *r = (const uint32_t *)t[3];
        int k = snprintf(s, sizeof s, "%08X ra %08X tick %08X", (unsigned)t[7], (unsigned)r[31 * 4], (unsigned)rt_save[0]);
        for (int j = 0; j < 32; j++) k += snprintf(s + k, sizeof s - k, "%s%d:%X", j & 7 ? " " : "\n", j, (unsigned)r[j * 4]);
        k += snprintf(s + k, sizeof s - k, "\nsave %X %X %X %X sp %X ctx sp %X", (unsigned)rt_save[0], (unsigned)rt_save[1], (unsigned)rt_save[2], (unsigned)rt_save[3], (unsigned)rt_save[92], (unsigned)*(uint32_t *)((char *)rt_ctx + 160));
        const uint32_t sp = r[29 * 4];
        for (int j = 0; j < 110 && sp > 0x100000 && sp < 0x1FF0000; j++) k += snprintf(s + k, sizeof s - k, "%s%X", j & 7 ? " " : "\n", (unsigned)((uint32_t *)sp)[j]);
        const int f = open(n, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (f >= 0) { write(f, s, strlen(s)); close(f); }
    }
}
#endif
#ifdef SCRIPT
static void mark(const char *what) { char n[40]; snprintf(n, sizeof n, "host:at-%s.txt", what); const int f = open(n, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (f >= 0) { write(f, what, strlen(what)); close(f); } }
#else
#define mark(w) ((void)0)
#endif
/* The PSP's memory once more, where the program goes around the cache: 8 MB each, by 2 pages, in what is free of the
 * processor's table. Here it is with the cache: nobody but the program reads there. */
static void mirror(void) {
    unsigned m = 0x00800000, mask, hi, lo0, lo1;
    for (int i = 47; i > 0 && m < 0x02000000; i--) {
        if (GetTLBEntry(i, &mask, &hi, &lo0, &lo1) < 0 || (lo0 | lo1) & 2) continue;
        _SetTLBEntry(i, 0x007FE000, 0x40000000 | m, m >> 6 | 0x1F, (m + 0x00400000) >> 6 | 0x1F);
        m += 0x00800000;
    }
    if (m < 0x02000000) plat_log("no room for the memory's mirror");
}
#ifdef MC
#include "card_check.h"
#endif
int main(int argc, char **argv) {
    char from[128] = "cdrom0:", root[160], probe[200];
    if (argc > 0 && argv[0] && strchr(argv[0], ':')) { strncpy(from, argv[0], sizeof from - 1); }
#ifdef MC
    strcpy(from, "cdrom0:");                /* PCSX2 started it from host: for its log, but the game is on the disc */
#endif
    mirror();
    SifInitRpc(0);
    mark("main");
    if (strncmp(from, "host", 4)) {         /* a computer's link lives in the modules that are there */
        while (!SifIopReset("", 0)) {}
        while (!SifIopSync()) {}
        SifInitRpc(0);
    }
    mark("reset");
    SifLoadFileInit();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    LOAD(iomanX); LOAD(fileXio);
    fileXioInit();
    mark("fileXio");
    LOAD(sio2man); LOAD(padman); LOAD(mcman); LOAD(mcserv);
    if (!strncmp(from, "cdrom", 5) || !strncmp(from, "cdfs", 4)) { sceCdInit(SCECdINIT); LOAD(cdfs); strcpy(root, "cdfs:"); }
    else {
        if (!strncmp(from, "mass", 4)) { LOAD(usbd); LOAD(bdm); LOAD(bdmfs_fatfs); LOAD(usbmass_bd); }
        strcpy(root, from);
        char *cut = strrchr(root, '/');
        if (!cut) cut = strchr(root, ':') + 1;
        *cut = 0;
        strcat(root, root[strlen(root) - 1] == ':' ? "disc" : "/disc");
    }
    mark("modules");
    gfx_wide = configGetTvScreenType() == 2;
    {
        char asp[8] = "";
        const int af = open(ASPECT, O_RDONLY);
        if (af >= 0) { read(af, asp, sizeof asp - 1); close(af); }
        if (!strncmp(asp, "4:3", 3)) gfx_wide = 0;
        else if (!strncmp(asp, "16:9", 4)) gfx_wide = 1;
    }
    if (gfx_init()) return 1;

    mark("gfx");
    padInit(0);
    for (int i = 0; i < 2; i++) g_pads += padPortOpen(i, 0, g_pad[i]) != 0;

    mark("pads");
#ifdef SCRIPT
    int bench_ = open(CARD "/bench", O_RDONLY);
    if (bench_ >= 0) { close(bench_); bench(); }
#endif
    /* a USB drive takes a while to be there */
    struct stat st;
    int there = 0;
    snprintf(probe, sizeof probe, "%s/PSP_GAME/USRDIR/DATA.ZIP", root);
    for (int i = 0; i < 40 && !(there = !stat(probe, &st)); i++) usleep(250000);
    if (!there) { char s[260]; snprintf(s, sizeof s, "the game's files are not at %s", probe); plat_log(s); SleepThread(); }

    mark("files");
    LOAD(libsd); LOAD(audsrv);
    if (!audsrv_init()) {
        audsrv_fmt_t f = { .freq = 48000, .bits = 16, .channels = 2 };
        g_sound = !audsrv_set_format(&f);
        audsrv_set_volume(MAX_VOLUME);
    }
    if (!g_sound) plat_log("no sound");

    mark("sound");
    {
        static uint8_t stack[8192] __attribute__((aligned(16)));
        ee_sema_t m = { .max_count = 1, .init_count = 0 };
        ee_thread_t t = { .func = reader, .stack = stack, .stack_size = sizeof stack, .gp_reg = &_gp, .initial_priority = 20 };
        g_read.done = 1;
        g_read.go = CreateSema(&m);
        ee_thread_t s = { .func = sounder, .stack = g_loud, .stack_size = sizeof g_loud, .gp_reg = &_gp, .initial_priority = 10 };
        g_sound_wake = CreateSema(&m);
        ChangeThreadPriority(GetThreadId(), 40);
        const int t_ = CreateThread(&t), s_ = CreateThread(&s);
        StartThread(t_, 0);
        if (g_sound) StartThread(s_, 0);
#ifdef LINK
        static uint8_t dogs[16384] __attribute__((aligned(16)));
        ee_thread_t d = { .func = dog, .stack = dogs, .stack_size = sizeof dogs, .gp_reg = &_gp, .initial_priority = 5 };
        g_read_thread = t_; g_sound_thread = s_; g_main_thread = GetThreadId();
        g_dog = CreateSema(&m);
        StartThread(CreateThread(&d), 0);
        faults();
#endif
    }
#ifdef WATCH
    {
        static uint8_t stack[8192] __attribute__((aligned(16)));
        ee_sema_t m = { .max_count = 1, .init_count = 0 };
        ee_thread_t t = { .func = watcher, .stack = stack, .stack_size = sizeof stack, .gp_reg = &_gp, .initial_priority = 1 };
        g_beats = CreateSema(&m);
        g_main = GetThreadId();
        ChangeThreadPriority(g_main, 40);
        StartThread(CreateThread(&t), 0);
    }
#endif
    T1_MODE = 0;
    AddIntcHandler(INTC_TIM1, on_timer, 0);
    EnableIntc(INTC_TIM1);
    T1_COUNT = 0;
    T1_COMP = 1152;                         /* of 576 kHz */
    T1_MODE = 2 | 1 << 6 | 1 << 7 | 1 << 8 | 0x400;

#ifdef MC
    if ((there = open("host:check", O_RDONLY)) >= 0) { close(there); card_check(); plat_log("threads 0"); SleepThread(); }
#endif
    mkdir(CARD, 0777);
    {
        struct stat ist;
        if (stat(SAVES "/icon.sys", &ist) != 0) {
            const int f = open(SAVES "/icon.sys", O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (f >= 0) { write(f, PS2_ICON_SYS, PS2_ICON_SYS_SIZE); close(f); }
        }
        if (stat(SAVES "/gumi.ico", &ist) != 0) {
            const int f = open(SAVES "/gumi.ico", O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (f >= 0) { write(f, PS2_GUMI_ICO, PS2_GUMI_ICO_SIZE); close(f); }
        }
    }
    {
        char was[2] = "";                   /* until one is chosen the console's own language says */
        const int f = open(LANGUAGE, O_RDONLY);
        if (f >= 0) { read(f, was, 2); close(f); }
        rt_english = *was ? *was == 'e' : configGetLanguage() != LANGUAGE_JAPANESE;
#ifdef SPEAK                                /* a test: which */
        rt_english = SPEAK;
#endif
    }
    psp_io_set_disc_root(root);
    psp_audio_set_sink(on_audio);
    psp_audio_set_lead(LEAD);
    mark("start");
#ifdef TRACE
    { char m[120]; uint32_t c0, c1; struct timespec t; const uint64_t u = plat_us(); __asm__ volatile("mfc0 %0, $9" : "=r"(c0)); for (volatile int i = 0; i < 1000000; i++) {} __asm__ volatile("mfc0 %0, $9" : "=r"(c1));
      snprintf(m, sizeof m, "clock %u to %u, %u us, due %u", (unsigned)c0, (unsigned)c1, (unsigned)(plat_us() - u), (unsigned)rt_due); plat_log(m);
      { static const int V[] = { 0, 1, 16, 100, 480, -1, -7, 0x7FFFFFFF, (int)0x80000000 }; int bad = 0;
        for (unsigned i = 0; i < 9; i++) for (unsigned k = 0; k < 9; k++) {
            const int a = V[i], b = V[k]; int lo, hi, sum, z; long long wide;
            __asm__ volatile("pminw %0, %1, %2" : "=r"(lo) : "r"(a), "r"(b)); __asm__ volatile("pmaxw %0, %1, %2" : "=r"(hi) : "r"(a), "r"(b));
            __asm__ volatile("pminw %0, %1, %2" : "=r"(wide) : "r"(a), "r"(b));
            __asm__ volatile("mtlo %3\n madd %1, %2\n mflo %0" : "=r"(sum) : "r"(a), "r"(b), "r"(77) : "hi", "lo"); __asm__ volatile("move %0, %1\n movn %0, %2, %1" : "=&r"(z) : "r"(a), "r"(b));
            if (lo != (a < b ? a : b) || hi != (a > b ? a : b) || wide != lo || sum != (int)(77u + (unsigned)a * (unsigned)b) || z != (a ? b : a)) { if (bad++ < 12) { snprintf(m, sizeof m, "%d %d: min %d (%08X%08X) max %d madd %d movn %d", a, b, lo, (unsigned)(wide >> 32), (unsigned)wide, hi, sum, z); plat_log(m); } }
        }
        snprintf(m, sizeof m, "%d bad", bad); plat_log(m); }
      timespec_get(&t, 0); snprintf(m, sizeof m, "time %u.%09u", (unsigned)t.tv_sec, (unsigned)t.tv_nsec); plat_log(m); }
#endif
#ifdef CRASH
    __asm__ volatile("li $16, 0x1234\n teq $0, $0" : : : "$16");
#endif
    rt_start(SAVES);
    rt_counts();
#ifdef LINK
    link_end();
#endif
    if (g_log >= 0) close(g_log);
    SleepThread();
    return 0;
}

#ifdef SCRIPT
/* From the GS back to memory, through VIF1. */
#define R64(a) (*(volatile uint64_t *)(a))
#define R32(a) (*(volatile uint32_t *)(a))
void ps2_download(uint32_t page, uint32_t bw, uint32_t w, uint32_t y, uint32_t h, void *to) {
    static uint32_t q[32] __attribute__((aligned(64)));
    const uint32_t qwc = w * h * 4 / 16;
    uint64_t *u = (uint64_t *)q;
    q[0] = q[1] = 0; q[2] = 0x06008000; q[3] = 0x13000000;          /* no path 3; wait */
    q[4] = q[5] = q[6] = 0; q[7] = 0x50000006;
    u[4] = 5 | 0x8000 | 1ull << 60; u[5] = 0xE;
    u[6] = (uint64_t)(page * 32) | (uint64_t)bw << 16; u[7] = 0x50;
    u[8] = (uint64_t)y << 16; u[9] = 0x51;
    u[10] = w | (uint64_t)h << 32; u[11] = 0x52;
    u[12] = 0; u[13] = 0x61;
    u[14] = 1; u[15] = 0x53;
    FlushCache(0);
    R64(0x12001000) = 2;
    R32(0x10009010) = (uint32_t)(uintptr_t)q;
    R32(0x10009020) = 8;
    R32(0x10009000) = 0x101;
    __asm__ volatile("sync.l");
    while (R32(0x10009000) & 0x100) {}
    while (!(R64(0x12001000) & 2)) {}
    R32(0x10003C00) = 0x800000;             /* VIF1's queue the other way */
    R64(0x12001040) = 1;
    R32(0x10009010) = (uint32_t)(uintptr_t)to;
    R32(0x10009020) = qwc;
    R32(0x10009000) = 0x100;
    __asm__ volatile("sync.l");
    while (R32(0x10009000) & 0x100) {}
    R32(0x10003C00) = 0;
    R64(0x12001040) = 0;
    static uint32_t z[4] __attribute__((aligned(64))) = { 0x06000000, 0, 0, 0 };
    FlushCache(0);
    R32(0x10009010) = (uint32_t)(uintptr_t)z;
    R32(0x10009020) = 1;
    R32(0x10009000) = 0x101;
    while (R32(0x10009000) & 0x100) {}
    SyncDCache(to, (uint8_t *)to + qwc * 16);
    InvalidDCache(to, (uint8_t *)to + qwc * 16);
}
#endif
