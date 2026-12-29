/* The PSP's drawing on the PS2. A picture is one chain of DMA through VIF1: what changes on the graphics synthesizer (GS),
 * textures as they lie in the game's memory, and batches of vertices, which vector unit 1 turns (vu.py). What is small,
 * and what goes beyond the picture's edges, is turned here. The chain of one picture is drawn while the next is made.
 * All is drawn as large as the PSP's screen, 480 by 272, so that every pixel is one of the PSP's. At its end the picture
 * is copied for the television, stretched downwards only: across, the video circuit makes each pixel five steps wide. */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include "english.h"
#include "ps2.h"
#include <gs_psm.h>
#include <kernel.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the GS's memory, in pages of 8 KB: the picture being drawn, in 32 bits; its depth in 16; two pictures for the
 * television, one of which is shown; colours; textures */
#define W 480
#define H 272
#define DEPTH_AT 72
#define SHOW_AT (DEPTH_AT + 40)
#define SHOW_H (gfx_wide ? 448u : 340u)     /* on a screen of 4:3 there is a border above and below */
#define SHOW_PAGES ((448u + 31) / 32 * 8)   /* enough for both 4:3 and 16:9 so toggling live never collides */
#define CLUTS 64
#define MOST_PAGES 512u
static uint32_t g_clut_at, g_tex_at, g_tex_pages;
#define CLUT_AT g_clut_at
#define TEX_AT g_tex_at
#define TEX_PAGES g_tex_pages

#define CHAIN (704u * 1024u)
static uint8_t *g_chain[2];
static uint32_t *g_p, *g_end;       /* where the chain goes on; its end */
static int g_which, g_drawing, g_drawn, g_buffer;
static volatile int g_pending, g_show;
static volatile uint32_t g_blanks;
static uint32_t g_frame = 1, g_epoch;
gfx_counts gfx_count;

#define REG64(a) (*(volatile uint64_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define GS_CSR REG64(0x12001000)
#define GS_DISPFB2 REG64(0x12000090)
#define D1_CHCR REG32(0x10009000)
#define D1_TADR REG32(0x10009030)
#define D1_QWC REG32(0x10009020)
#define VIF1_STAT REG32(0x10003C00)
#define GIF_STAT REG32(0x10003020)

enum { PRIM = 0, RGBAQ, ST, UV, XYZ2 = 5, TEX0 = 6, CLAMP = 8, TEX1 = 0x14, XYOFFSET = 0x18, PRMODECONT = 0x1A, TEXA = 0x3B, TEXFLUSH = 0x3F, SCISSOR = 0x40, ALPHA = 0x42, DIMX = 0x44, DTHE, COLCLAMP,
    TEST, PABE = 0x49, FBA = 0x4A, FRAME = 0x4C, ZBUF = 0x4E, BITBLTBUF = 0x50, TRXPOS, TRXREG, TRXDIR, FINISH = 0x61 };
#define V_NOP 0u
#define V_STCYCL(cl, wl) (0x01000000u | (wl) << 8 | (cl))
#define V_OFFSET(n) (0x02000000u | (n))
#define V_BASE(n) (0x03000000u | (n))
#define V_FLUSHE 0x10000000u
#define V_FLUSH 0x11000000u
#define V_MSCAL(a) (0x14000000u | (a))
#define V_MPG(n, a) (0x4A000000u | ((n) & 0xFF) << 16 | (a))
#define V_DIRECT(n) (0x50000000u | ((n) & 0xFFFF))
#define V_UNPACK(kind, n, a) ((0x60u | (kind)) << 24 | ((n) & 0xFF) << 16 | (a))
enum { V2_32 = 4, V3_32 = 8, V4_32 = 12, V4_8 = 14 };

/* ---- the chain */
static int room(uint32_t bytes) {
    if ((uint32_t)((uint8_t *)g_end - (uint8_t *)g_p) >= bytes + 256) return 1;
    gfx_count.dropped++;
    return 0;
}
/* A piece that is in the chain itself: its length is set by its end. */
static uint32_t *g_tag;
static void open_direct(uint32_t vif) {     /* for the GS; `vif` is done before */
    g_tag = g_p;
    g_p[2] = vif;
    g_p += 4;
}
static void close_direct(void) {
    const uint32_t n = (uint32_t)(g_p - g_tag) / 4 - 1;
    g_tag[0] = 0x10000000u | n;             /* CNT */
    g_tag[1] = 0;
    g_tag[3] = n ? V_DIRECT(n) : V_NOP;
}
static void put64(uint64_t a, uint64_t b) { memcpy(g_p, &a, 8); memcpy(g_p + 2, &b, 8); g_p += 4; }
static void regs(uint32_t n) { put64(n | 0x8000u | 1ull << 60, 0xE); }     /* n registers, by address */
static void reg(uint32_t r, uint64_t v) { put64(v, r); }
static void ref(const void *data, uint32_t qwc, uint32_t vif0, uint32_t vif1) {
    g_p[0] = 0x30000000u | qwc;
    g_p[1] = (uint32_t)(uintptr_t)data;
    g_p[2] = vif0;
    g_p[3] = vif1;
    g_p += 4;
}

uint64_t gfx_waited;
/* The chain to the graphics chip, once the one before is through and its picture shown; the next goes to the other's place. */
static void send(int yield) {
    g_p[0] = 0x70000000u; g_p[1] = 0; g_p[2] = g_p[3] = V_NOP;      /* END */
    g_p += 4;
    const uint32_t used = (uint32_t)((uint8_t *)g_p - g_chain[g_which]);
    if (used > gfx_count.ring) gfx_count.ring = used;
    const uint64_t from = plat_us();
    while (g_pending || D1_CHCR & 0x100) if (yield ? rt_yield() : (void)0, plat_us() - from > 1000000) { char s[100]; snprintf(s, sizeof s, "the graphics hang: D1 %08lX at %08lX VIF1 %08lX GIF %08lX", (unsigned long)D1_CHCR, (unsigned long)D1_TADR, (unsigned long)VIF1_STAT, (unsigned long)GIF_STAT); 
#ifdef SCRIPT
        const uint32_t *t = (const uint32_t *)((D1_TADR & ~15u) - 96);
        plat_log(s);
        snprintf(s, sizeof s, "chains %p %p, now %d, %u bytes", (void *)g_chain[0], (void *)g_chain[1], g_which, (unsigned)((uint8_t *)g_p - (uint8_t *)g_chain[g_which])); plat_log(s);
        snprintf(s, sizeof s, "MADR %08X QWC %X ASR %08X %08X", (unsigned)*(volatile uint32_t *)0x10009010, (unsigned)*(volatile uint32_t *)0x10009020, (unsigned)*(volatile uint32_t *)0x10009040, (unsigned)*(volatile uint32_t *)0x10009050); plat_log(s);
        for (int i = 0; i < 48; i += 4) { snprintf(s, sizeof s, "%p: %08X %08X %08X %08X", (const void *)(t + i), (unsigned)t[i], (unsigned)t[i + 1], (unsigned)t[i + 2], (unsigned)t[i + 3]); plat_log(s); }
#endif
        rt_stop(s); }
    gfx_waited += plat_us() - from;
    FlushCache(0);
    GS_CSR = 2;                             /* not finished */
    D1_QWC = 0;
    D1_TADR = (uint32_t)(uintptr_t)g_chain[g_which] & 0x1FFFFFFF;
    __asm__ volatile("sync.l");
    D1_CHCR = 0x145;
    g_which ^= 1;
}
/* Room for a draw or a part of one. If need be what there is of the picture goes ahead: what the graphics chip was
 * told stays so, and what is in the chain just sent can be read until the next time. */
static int need(uint32_t bytes) {
    if ((uint32_t)((uint8_t *)g_end - (uint8_t *)g_p) >= bytes + 256) return 1;
    if (bytes + 256 > CHAIN) { gfx_count.dropped++; return 0; }
    send(0);
    g_p = (uint32_t *)g_chain[g_which];
    g_end = (uint32_t *)(g_chain[g_which] + CHAIN);
    gfx_count.spilled++;
    return 1;
}

/* What the GS was last told, so that it is told only what is new. */
enum { K_TEST, K_ZBUF, K_ALPHA, K_SCISSOR, K_TEX0, K_TEX1, K_CLAMP, K_FRAME, KEPT };
static const uint8_t KEEP_AT[KEPT] = { TEST, ZBUF, ALPHA, SCISSOR, TEX0, TEX1, CLAMP, FRAME };
static uint64_t g_kept[KEPT];
static uint32_t g_known;
static uint32_t *g_regs_tag;
static void regs_open(void) { g_regs_tag = g_p; g_p += 4; }
static void regs_close(void) {
    const uint32_t n = (uint32_t)(g_p - g_regs_tag) / 4 - 1;
    if (!n) { g_p = g_regs_tag; return; }
    const uint64_t t[2] = { n | 0x8000u | 1ull << 60, 0xE };
    memcpy(g_regs_tag, t, 16);
}
static void kept(int k, uint64_t v) {
    if (g_known >> k & 1 && g_kept[k] == v) return;
    g_known |= 1u << k;
    g_kept[k] = v;
    reg(KEEP_AT[k], v);
}

/* ---- textures */
#define TEXTURES 512
#define BINS 256
typedef struct tex { uint32_t addr, kind, size, sum, full, seen, bytes, there, epoch; uint16_t page, pages; struct tex *next; uint8_t used; } tex;
static tex g_tex[TEXTURES];
static tex *g_bin[BINS];
static uint32_t g_ring;                      /* the next page to be taken */
static const uint8_t BITS[16] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };

static void drop(tex *t) {
    tex **p = &g_bin[mix(t->addr, t->kind) % BINS];
    while (*p && *p != t) p = &(*p)->next;
    if (*p) *p = t->next;
    t->used = 0;
}
void gfx_language(void) { for (int i = 0; i < TEXTURES; i++) if (g_tex[i].used) drop(&g_tex[i]); }        /* every picture is to be sent again */
/* The GS does what the chain says in its order, so a place can be given to another as soon as it is not needed by the
 * very next primitive. */
static uint32_t pages(uint32_t n) {
    if (n > TEX_PAGES) return ~0u;
    if (g_ring + n > TEX_PAGES) g_ring = 0;
    const uint32_t at = g_ring;
    for (int i = 0; i < TEXTURES; i++) if (g_tex[i].used && g_tex[i].page < at + n && at < (uint32_t)g_tex[i].page + g_tex[i].pages) drop(&g_tex[i]);
    g_ring += n;
    return at;
}
static uint32_t log2_of(uint32_t n) { uint32_t b = 0; while (1u << b < n) b++; return b; }
static uint32_t gs_psm(uint32_t psm) { return psm == 5 ? GS_PSM_8 : psm == 4 ? GS_PSM_4 : psm == 3 ? GS_PSM_32 : GS_PSM_16; }
static uint32_t gs_width(uint32_t psm, uint32_t w) { const uint32_t n = (w + 63) / 64; return psm == 4 || psm == 5 ? (n + 1) & ~1u : n; }
static uint32_t gs_pages(uint32_t psm, uint32_t bw, uint32_t h) {
    if (psm == 5) return bw / 2 * ((h + 63) / 64);
    if (psm == 4) return bw / 2 * ((h + 127) / 128);
    if (psm == 3) return bw * ((h + 31) / 32);
    return bw * ((h + 63) / 64);
}

static void into(uint32_t block, uint32_t bw, uint32_t psm) { reg(BITBLTBUF, (uint64_t)block << 32 | (uint64_t)bw << 48 | (uint64_t)psm << 56); }
static void area(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { reg(TRXPOS, (uint64_t)x << 32 | (uint64_t)y << 48); reg(TRXREG, w | (uint64_t)h << 32); reg(TRXDIR, 0); }
static void image(uint32_t qwc) { put64(qwc | 0x8000u | 2ull << 58, 0); }

static void upload(const tex *t, const uint8_t *at, uint32_t psm, uint32_t row, uint32_t h, int swizzled) {
    const uint32_t gp = gs_psm(psm), wide = row * 8 / BITS[psm], bw = gs_width(psm, wide), block = (TEX_AT + t->page) * 32;
    if (swizzled && row >= 16) {            /* the PSP's blocks of 16 bytes by 8 rows: a column of them at a time */
        const uint32_t w = 128 / BITS[psm], down = (h + 7) / 8;
        for (uint32_t x = 0; x * 16 < row; x++) {
            if (!room(down * 16 + 128)) return;
            open_direct(x ? V_NOP : V_FLUSH);
            regs(x ? 3 : 4);
            if (!x) into(block, bw, gp);
            area(x * w, 0, w, down * 8);
            image(down * 8);
            close_direct();
            for (uint32_t y = 0; y < down; y++) ref(at + y * row * 8 + x * 128, 8, V_NOP, V_DIRECT(8));
        }
    } else {
        uint32_t n = (row * h + 15) / 16;
        if (!room(512)) return;
        open_direct(V_FLUSH);
        regs(4);
        into(block, bw, gp);
        area(0, 0, wide, h);
        for (;;) {                          /* 32767 at once is the most a tag can say: 512 KB */
            const uint32_t k = n > 0x4000 ? 0x4000 : n;
            put64(k | (n == k ? 0x8000u : 0) | 2ull << 58, 0);
            close_direct();
            ref(at, k, V_NOP, V_DIRECT(k));
            at += k * 16;
            if (!(n -= k)) break;
            open_direct(V_NOP);
        }
    }
    open_direct(V_NOP);
    regs(1);
    reg(TEXFLUSH, 0);
    close_direct();
    gfx_count.converted++;
}

/* the movie: see gfx_movie. */
#define MARK 0x4D475631u
#define MOVIE 4
static struct { uint32_t addr; uint16_t *at; } g_movie[MOVIE];
static void later(void *p);
static void meshes_drop(void);
void gfx_movie(uint32_t addr, const void *picture) {
    static int next;
    addr &= 0x0FFFFFF0;
    if (!picture) { for (int i = 0; i < MOVIE; i++) { g_movie[i].addr = 0; if (g_movie[i].at) later(g_movie[i].at); g_movie[i].at = NULL; } return; }
    int k = -1;
    for (int i = 0; i < MOVIE; i++) if (g_movie[i].addr == addr) k = i;
    if (k < 0) { k = next; next = (next + 1) % MOVIE; }
    if (!g_movie[0].at && !g_movie[1].at) meshes_drop();         /* there is not room for both */
    if (!g_movie[k].at && !(g_movie[k].at = memalign(64, 480 * 272 * 2))) return;
    g_movie[k].addr = addr;
    ((uint32_t *)rt_ptr(addr))[0] = MARK;
    ((uint32_t *)rt_ptr(addr))[1] = (uint32_t)k;
    memcpy(g_movie[k].at, picture, 480 * 272 * 2);
}

static void in_use(uint32_t a, uint32_t s, uint8_t what);
typedef struct { uint32_t block, bw, psm, w, h, tcc; } bound;    /* a texture as the GS has it */
static int texture(bound *b) {
    const uint32_t *r = ge.reg, psm = r[GE_TPSM] & 15, w = 1u << (r[GE_TSIZE0] & 15), h = 1u << (r[GE_TSIZE0] >> 8 & 15);
    const uint32_t addr = (r[GE_TBP0] & 0xFFFFF0) | (r[GE_TBW0] << 8 & 0x0F000000), wide = r[GE_TBW0] & 0x7FF;
    if (psm > 5 || w > 1024 || h > 1024 || !wide || !psp_mem_ptr(addr, 16)) return 0;
    const uint32_t row = wide * BITS[psm] / 8 < 16 ? 16 : wide * BITS[psm] / 8;         /* the PSP's rows are that long at least */
    uint32_t bytes = row * h;
    const uint32_t *mark = rt_ptr(addr);
    tex *t;
    b->w = log2_of(w);
    b->h = log2_of(h);
    if (psm == 3 && mark[0] == MARK && mark[1] < MOVIE && g_movie[mark[1]].addr) {
        static uint32_t last;
        const uint32_t k = mark[1], at = pages(gs_pages(1, 8, 272));
        if (at == ~0u || !room(256)) return 0;
        (void)last;
        open_direct(V_FLUSH);
        regs(4);
        into((TEX_AT + at) * 32, 8, GS_PSM_16);
        area(0, 0, 480, 272);
        image(480 * 272 / 8);
        close_direct();
        ref(g_movie[k].at, 480 * 272 / 8, V_NOP, V_DIRECT(480 * 272 / 8));
        open_direct(V_NOP); regs(1); reg(TEXFLUSH, 0); close_direct();
        b->block = (TEX_AT + at) * 32; b->bw = 8; b->psm = GS_PSM_16;
        return 1;
    }
    if (bytes > RT_END - addr) bytes = RT_END - addr;
    const uint32_t kind = psm | (r[GE_TMODE] & 1) << 4 | row << 8;
    tex **bin = &g_bin[mix(addr, kind) % BINS];
    for (t = *bin; t; t = t->next) if (t->addr == addr && t->kind == kind && t->size == h) break;
    if (!t || t->seen != g_frame) {
        const uint32_t s = look(rt_ptr(addr), bytes, 32);
        uint32_t full = t ? t->full : 0;
        int same = t && t->there && s == t->sum;
        if (!same || t->epoch != g_epoch) { full = look(rt_ptr(addr), bytes, 160); same = same && full == t->full; }
        if (t && !same) { drop(t); t = NULL; }
        if (!t) {
            const uint32_t bw = gs_width(psm, row * 8 / BITS[psm]), n = gs_pages(psm, bw, h), at = pages(n);
            if (at == ~0u) return 0;
            tex *old = NULL;
            for (int i = 0; i < TEXTURES; i++) { if (!g_tex[i].used) { old = &g_tex[i]; break; } if (!old || g_tex[i].seen < old->seen) old = &g_tex[i]; }
            if (old->used) drop(old);
            bin = &g_bin[mix(addr, kind) % BINS];
            *old = (tex){ .addr = addr, .kind = kind, .size = h, .page = (uint16_t)at, .pages = (uint16_t)n, .next = *bin, .used = 1, .bytes = bytes };
            *bin = t = old;
            in_use(addr, bytes, 1);
            void *const english = english_picture(rt_ptr(addr), bytes);
            upload(t, english ? english : rt_ptr(addr), psm, row, h, (int)(r[GE_TMODE] & 1));
            if (english) later(english);
        }
        t->sum = s;
        t->full = full;
        t->there = 1;
        t->epoch = g_epoch;
        t->seen = g_frame;
    }
    b->block = (TEX_AT + t->page) * 32;
    b->bw = gs_width(psm, row * 8 / BITS[psm]);
    b->psm = gs_psm(psm);
    return 1;
}

/* ---- palettes: as the GS wants them, whose opaque is 128. `dark`: how bright a colour is, is its opacity (see blend()) */
static uint32_t half(uint32_t c) { return (c >> 1 & 0x7F7F7F7Fu) + (c & 0x01010101u); }
static uint32_t color32(uint32_t c, uint32_t f) {
    uint32_t r, g, b;
    switch (f) {
    case 0: r = c & 31; g = c >> 5 & 63; b = c >> 11 & 31; return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u;
    case 1: r = c & 31; g = c >> 5 & 31; b = c >> 10 & 31; return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | (c >> 15 & 1 ? 0xFF000000u : 0);
    case 2: return (c & 15) * 0x11 | (c >> 4 & 15) * 0x1100 | (c >> 8 & 15) * 0x110000 | (c >> 12 & 15) * 0x11000000u;
    default: return c;
    }
}
static uint32_t brightness(uint32_t c) { return ((c & 0xFF) * 77 + (c >> 8 & 0xFF) * 150 + (c >> 16 & 0xFF) * 29) >> 8; }
static uint32_t gs_alpha(uint32_t c) { return (c & 0xFFFFFF) | (c & 0xFF000000 ? ((c >> 24) + 1) >> 1 : 0) << 24; }
/* The game gives its colours again for every piece it draws. Those of an address are kept, so that seeing that they are
 * the same ones is all there is to do. */
#define HELD 128                            /* two for each place in the table */
typedef unsigned int quad __attribute__((mode(TI)));
typedef struct { uint32_t c[256]; uint32_t addr, bytes, sum, hint, seen[12]; } held;
static held g_held[HELD] __attribute__((aligned(64)));
static const held *g_now = &g_held[0];
static int alike(const void *a, const void *b, uint32_t bytes) {        /* 32 bytes at a time */
    unsigned long long d = 0;
    const uint8_t *end = (const uint8_t *)a + bytes;
    __asm__ volatile("1: lq $8, 0(%1)\n lq $9, 0(%2)\n lq $10, 16(%1)\n lq $11, 16(%2)\n pxor $8, $8, $9\n pxor $10, $10, $11\n addiu %1, %1, 32\n por $8, $8, $10\n addiu %2, %2, 32\n"
        " pcpyud $9, $8, $8\n or %0, $8, $9\n bnez %0, 2f\n nop\n bne %1, %3, 1b\n nop\n2:" : "+&r"(d), "+&r"(a), "+&r"(b) : "r"(end) : "$8", "$9", "$10", "$11", "memory");
    return !d;
}
int gfx_palette(uint32_t addr, const void *from, uint32_t bytes) {      /* whether they are others than the last ones */
    held *h = &g_held[mix(addr, bytes) % (HELD / 2) * 2];
    if (bytes > 1024) bytes = 1024;
    if (h->addr != addr || h->bytes != bytes) { if (h[1].addr == addr && h[1].bytes == bytes) h++; else if (h[1].seen[0] < h->seen[0]) h++; }
    h->seen[0] = g_frame;
    if (h->addr != addr || h->bytes != bytes || !alike(h->c, from, bytes)) {
        memcpy(h->c, from, bytes);
        h->addr = addr;
        h->bytes = bytes;
        h->sum = bytes;
        for (uint32_t i = 0; i < bytes / 4; i++) h->sum = mix(h->sum, h->c[i]);
        g_now = h;
        return 1;
    }
    if (g_now == h) return 0;
    g_now = h;
    return 1;
}
static uint32_t g_clut_key[CLUTS], g_clut_next;
static uint32_t palette(uint32_t psm, int dark) {               /* its block */
    const uint32_t mode = ge.reg[GE_CMODE], f = mode & 3, shift = mode >> 2 & 31, mask = mode >> 8 & 0xFF, start = (mode >> 16 & 31) << 4;
    held *h = (held *)g_now;
    const uint32_t key = mix(mix(h->sum, mode), psm | (uint32_t)dark << 8) | 1;
    if (g_clut_key[h->hint] == key) return CLUT_AT * 32 + h->hint * 4;
    for (uint32_t i = 0; i < CLUTS; i++) if (g_clut_key[i] == key) { h->hint = i; return CLUT_AT * 32 + i * 4; }
    const uint32_t slot = g_clut_next++ % CLUTS, n = psm == 4 ? 16 : 256, block = CLUT_AT * 32 + slot * 4;
    if (!room(1400)) return block;
    g_clut_key[slot] = key;
    h->hint = slot;
    open_direct(V_FLUSH);
    regs(4);
    into(block, 1, GS_PSM_32);
    area(0, 0, n == 16 ? 8 : 16, n == 16 ? 2 : 16);
    image(n / 4);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t k = n == 16 ? i : (i & ~0x18u) | (i & 8) << 1 | (i & 16) >> 1;       /* the GS's order of 256 */
        const uint32_t v = ((k >> shift & mask) | start) & 255;
        const uint32_t c = color32(f == 3 ? h->c[v] : ((const uint16_t *)h->c)[v], f);
        *g_p++ = gs_alpha(dark ? (c & 0xFFFFFF) | brightness(c) << 24 : c);
    }
    regs(1);
    reg(TEXFLUSH, 0);
    close_direct();
    return block;
}

/* ---- the state */
/* What the PSP does with the picture's colour (d) and the new one (s) as the GS's (A - B) * C + D.  It cannot multiply
 * by a colour: d * (1 - s) goes by how bright s is, which is right for the greys the game does that with. */
#define AB(a, b, c, d, fix) ((uint64_t)(a) | (b) << 2 | (c) << 4 | (d) << 6 | (uint64_t)(fix) << 32)
enum { CS, CD, ZERO }; enum { AS, AD, FIX };
static int is_dark(void) { const uint32_t a = ge.reg[GE_ALPHA]; return (ge.reg[GE_ABE] & 1) && (a >> 4 & 15) == 1 && (a >> 8 & 7) == 0 && !(ge.reg[GE_CLEAR] & 1); }
static uint32_t fixed(uint32_t c) { return (brightness(c) + 1) >> 1; }
static uint64_t blend(void) {
    const uint32_t a = ge.reg[GE_ALPHA], s = a & 15, d = a >> 4 & 15, op = a >> 8 & 7, sf = fixed(ge.reg[GE_SFIX]), df = fixed(ge.reg[GE_DFIX]);
    if (is_dark()) return AB(ZERO, CD, AS, CD, 0);
    if (op == 2) return s == 2 ? AB(ZERO, CS, AS, CD, 0) : AB(ZERO, CS, FIX, CD, s >= 10 ? sf : 128);
    if (s == 2 && d == 3) return AB(CS, CD, AS, CD, 0);
    if (s == 3 && d == 2) return AB(CD, CS, AS, CS, 0);
    if (s == 2) return AB(CS, ZERO, AS, d >= 10 && !df ? ZERO : CD, 0);
    if (s >= 10 && d >= 10) return df == 0 ? AB(CS, ZERO, FIX, ZERO, sf) : df >= 128 ? AB(CS, ZERO, FIX, CD, sf) : AB(CS, CD, FIX, CD, sf);
    if (s >= 10 && d == 3) return AB(ZERO, CD, AS, CS, 0);      /* it adds what the PSP does not take from s; only nearly so */
    return AB(CS, CD, AS, CD, 0);
}
static void state(int clear, int textured, uint32_t vif) {
    static const uint8_t ATST[8] = { 0, 1, 4, 7, 2, 3, 6, 5 }, ZTST[8] = { 0, 1, 1, 1, 1, 1, 3, 2 };
    const uint32_t *r = ge.reg, zt = r[GE_ZTE] & 1;
    bound b = { 0 };
    uint32_t cbp = 0;
    const uint32_t psm = r[GE_TPSM] & 15;
    if (textured && !texture(&b)) textured = 0;
    if (textured && (b.psm == GS_PSM_8 || b.psm == GS_PSM_4)) cbp = palette(psm, is_dark());
    open_direct(vif);
    regs_open();
    if (clear) kept(K_TEST, 1u << 16 | 1u << 17);
    else {
        const uint32_t at = r[GE_ATE] & 1 ? r[GE_ATST] : 1;
        kept(K_TEST, ((at & 7) != 1) | ATST[at & 7] << 1 | ((at >> 8 & 0xFF) + 1) / 2 << 4 | 1u << 16 | (zt ? ZTST[r[GE_ZTST] & 7] : 1) << 17);
    }
    kept(K_FRAME, (uint64_t)(W + 63) / 64 << 16 | (uint64_t)GS_PSM_32 << 24 | (uint64_t)(clear ? r[GE_CLEAR] & 0x100 ? 0 : 0xFFFFFFFFu : r[GE_PMSKC] & 0xFFFFFF) << 32);
    kept(K_ZBUF, DEPTH_AT | 0xAull << 24 | (uint64_t)(clear ? !(r[GE_CLEAR] & 0x400) : !zt || (r[GE_ZMSK] & 1)) << 32);
    kept(K_ALPHA, clear ? AB(CS, ZERO, FIX, ZERO, 128) : blend());
    const uint32_t s1 = r[GE_SCISSOR1], s2 = r[GE_SCISSOR2], x0 = s1 & 0x3FF, y0 = s1 >> 10 & 0x3FF;
    uint32_t x1 = s2 & 0x3FF, y1 = s2 >> 10 & 0x3FF;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= H) y1 = H - 1;
    kept(K_SCISSOR, (uint64_t)x0 | (uint64_t)(x1 < x0 ? x0 : x1) << 16 | (uint64_t)y0 << 32 | (uint64_t)(y1 < y0 ? y0 : y1) << 48);
    if (textured) {
        const uint32_t f = r[GE_TFUNC], kind = f & 7, wrap = r[GE_TWRAP];
        kept(K_TEX0, (uint64_t)b.block | (uint64_t)b.bw << 14 | (uint64_t)b.psm << 20 | (uint64_t)b.w << 26 | (uint64_t)b.h << 30 | (uint64_t)(f >> 8 & 1) << 34 | (uint64_t)(kind == 3 || kind == 1) << 35 | (uint64_t)cbp << 37 | 1ull << 61);
        kept(K_CLAMP, (wrap & 1) | (wrap >> 8 & 1) << 2);
    }
    regs_close();
    close_direct();
}
/* How texels become pixels, which the PSP decides by whether there are more of them than pixels: then by the lower bits
 * of TFLT, else by bit 8. Within a piece of the chain that is open. */
static void filter(int fewer) {
    const uint32_t f = ge.reg[GE_TFLT], linear = fewer ? f & 1 : f >> 8 & 1;
    kept(K_TEX1, 1 | linear << 5 | linear << 6);
}

/* A colour as the drawing wants it: with a texture 128 is what leaves it as it is; opaque is 128 always. */
enum { M_TEX = 1, M_DIRECT = 2, M_DARK = 4 };       /* M_DIRECT: the texture's own opacity is still up to 255 */
static uint32_t shade(uint32_t c, uint32_t mode) {
    if (mode & M_DARK) c = (c & 0xFFFFFF) | brightness(c) << 24;
    const uint32_t h = half(c);
    if (mode & M_DIRECT) return (h & 0xFFFFFF) | ((h >> 24) + 1) / 2 << 24;
    return mode & M_TEX ? h : (c & 0xFFFFFF) | (h & 0xFF000000u);
}
static uint32_t material(void) { return (ge.reg[GE_AMC] & 0xFFFFFF) | ge.reg[GE_AMA] << 24; }

/* ---- places. The matrix goes from the game's space to the picture's times w, in sixteenths but for the depth. */
#define FAR_EDGE 1900.0f            /* how far from the middle something may be drawn: the GS cuts it off itself */
static float g_m[16] __attribute__((aligned(16))), g_mg[16] __attribute__((aligned(16)));
static void times(float *d, const float *a, const float *b) {       /* 4x4, by columns: vector unit 0 does it */
    __asm__ volatile("lqc2 $vf1, 0(%1)\n lqc2 $vf2, 16(%1)\n lqc2 $vf3, 32(%1)\n lqc2 $vf4, 48(%1)\n"
        "lqc2 $vf5, 0(%2)\n lqc2 $vf6, 16(%2)\n lqc2 $vf7, 32(%2)\n lqc2 $vf8, 48(%2)\n"
#define COLUMN(o, i) "vmulax.xyzw $ACC, $vf1, $vf" i "x\n vmadday.xyzw $ACC, $vf2, $vf" i "y\n vmaddaz.xyzw $ACC, $vf3, $vf" i "z\n vmaddw.xyzw $vf" o ", $vf4, $vf" i "w\n"
        COLUMN("9", "5") COLUMN("10", "6") COLUMN("11", "7") COLUMN("12", "8")
        "sqc2 $vf9, 0(%0)\n sqc2 $vf10, 16(%0)\n sqc2 $vf11, 32(%0)\n sqc2 $vf12, 48(%0)\n" : : "r"(d), "r"(a), "r"(b) : "memory");
}
static void square(float *d, const float *m) { for (int c = 0; c < 4; c++) { d[c * 4] = m[c * 3]; d[c * 4 + 1] = m[c * 3 + 1]; d[c * 4 + 2] = m[c * 3 + 2]; d[c * 4 + 3] = c == 3; } }
/* What a place in the game's space is away from the edges: a column of these times x, y, z and 1. The depth's edges are
 * the near plane and the far one, whichever is which; then those of what the GS can be told, far beyond the picture;
 * the last four are the picture's own, and a pixel. */
static float g_edge[12][4] __attribute__((aligned(16)));
static void place(uint32_t dirty) {
    static float port[16] __attribute__((aligned(16))), far_[16] __attribute__((aligned(16))), t[16] __attribute__((aligned(16)));
    const uint32_t *r = ge.reg;
    if (dirty & (D_VIEW | D_PROJ | D_PORT)) {
        const float xs = ge_float(GE_XSCALE), xc = ge_float(GE_XPOS) - (float)r[GE_OFFSETX] / 16 + 2048 - W / 2;
        const float ys = ge_float(GE_YSCALE), yc = ge_float(GE_YPOS) - (float)r[GE_OFFSETY] / 16 + 2048 - H / 2;
        const float zs = ge_float(GE_ZSCALE), zc = ge_float(GE_ZPOS);
        for (int c = 0; c < 4; c++) {
            const float *q = ge.proj + c * 4;
            port[c * 4] = q[0] * xs + q[3] * xc;
            port[c * 4 + 1] = q[1] * ys + q[3] * yc;
            port[c * 4 + 2] = q[2] * zs + q[3] * zc;
            port[c * 4 + 3] = q[3];
        }
        square(t, ge.view);
        times(far_, port, t);
    }
    square(t, ge.world);
    times(g_m, far_, t);
    for (int c = 0; c < 4; c++) {
        const float *m = g_m + c * 4;
        g_mg[c * 4] = m[0]; g_mg[c * 4 + 1] = m[1]; g_mg[c * 4 + 2] = m[2] * (1.0f / 16); g_mg[c * 4 + 3] = m[3];    /* there everything is in sixteenths */
        float *e = g_edge[c], *f = g_edge[4 + c], *g = g_edge[8 + c];
        e[0] = 65535.0f * m[3] - m[2]; e[1] = m[2]; e[2] = m[0] - (2048 - FAR_EDGE) * m[3]; e[3] = (2048 + FAR_EDGE) * m[3] - m[0];
        f[0] = m[1] - (2048 - FAR_EDGE) * m[3]; f[1] = (2048 + FAR_EDGE) * m[3] - m[1]; f[2] = f[3] = 0;
        g[0] = m[0] - (2047 - W / 2) * m[3]; g[1] = (2049 + W / 2) * m[3] - m[0]; g[2] = m[1] - (2047 - H / 2) * m[3]; g[3] = (2049 + H / 2) * m[3] - m[1];
    }
}
typedef struct { float x, y, z, w, u, v; uint32_t c; } point;       /* turned, before the division */
static void turn(point *o, float x, float y, float z) {
    const float *m = g_m;
    o->x = m[0] * x + m[4] * y + m[8] * z + m[12];
    o->y = m[1] * x + m[5] * y + m[9] * z + m[13];
    o->z = m[2] * x + m[6] * y + m[10] * z + m[14];
    o->w = m[3] * x + m[7] * y + m[11] * z + m[15];
}
/* How far inside of an edge it is. The depth's edges are the near plane and the far one, whichever is which. */
static float inside(const point *p, int edge) {
    switch (edge) {
    case 0: return 65535.0f * p->w - p->z;
    case 1: return p->z;
    case 2: return p->x - (2048 - FAR_EDGE) * p->w;
    case 3: return (2048 + FAR_EDGE) * p->w - p->x;
    case 4: return p->y - (2048 - FAR_EDGE) * p->w;
    default: return (2048 + FAR_EDGE) * p->w - p->y;
    }
}
static uint32_t beyond(const point *p) { uint32_t b = 0; for (int e = 0; e < 6; e++) if (inside(p, e) < 0) b |= 1u << e; return b; }

/* ---- drawing what was turned here */
static uint32_t *g_list_tag;
static uint32_t g_list_n, g_list_prim;
static void list_begin(uint32_t prim) { open_direct(V_FLUSH); g_list_tag = g_p; g_p += 4; g_list_n = 0; g_list_prim = prim; }
static void list_end(void) {
    const uint64_t tag = g_list_n | 0x8000u | 1ull << 46 | (uint64_t)g_list_prim << 47 | 3ull << 60, what = 0x512;
    memcpy(g_list_tag, &tag, 8);
    memcpy(g_list_tag + 2, &what, 8);
    if (!g_list_n) { g_p = g_list_tag; }
    close_direct();
}
static float g_back;                        /* which triangles show their back: 1 those against the clock, -1 those with it; 0 none */
static int back(const point *a, const point *b, const point *c) {      /* all of them in front of the eye */
    const float qa = 1.0f / a->w, qb = 1.0f / b->w, qc = 1.0f / c->w, x = a->x * qa, y = a->y * qa;
    return ((b->x * qb - x) * (c->y * qc - y) - (b->y * qb - y) * (c->x * qc - x)) * g_back < 0;
}
static void vertex(const point *p) {
    const float q = 1.0f / p->w;
    float z = p->z * q;
    if (z < 0) z = 0;
    if (z > 65535) z = 65535;
    float *f = (float *)g_p;
    f[0] = p->u * q; f[1] = p->v * q; f[2] = q; g_p[3] = 0;
    g_p[4] = p->c & 0xFF; g_p[5] = p->c >> 8 & 0xFF; g_p[6] = p->c >> 16 & 0xFF; g_p[7] = p->c >> 24;
    g_p[8] = (uint32_t)(int32_t)(p->x * q * 16); g_p[9] = (uint32_t)(int32_t)(p->y * q * 16); g_p[10] = (uint32_t)z; g_p[11] = 0;
    g_p += 12;
    g_list_n++;
}
static uint32_t between(uint32_t a, uint32_t b, float t) {
    uint32_t o = 0;
    for (int i = 0; i < 32; i += 8) { const float x = (float)(a >> i & 0xFF), y = (float)(b >> i & 0xFF); o |= (uint32_t)(x + (y - x) * t) << i; }
    return o;
}
static void triangle(const point *a, const point *b, const point *c) {      /* what is within the edges of it */
    const uint32_t ka = beyond(a), kb = beyond(b), kc = beyond(c);
    if (ka & kb & kc) return;
    if (!room(8 * 3 * 48) || g_list_n > 30000) return;
    if (!(ka | kb | kc)) { if (g_back != 0 && back(a, b, c)) return; vertex(a); vertex(b); vertex(c); return; }
    point one[10], two[10], *from = one, *to = two;
    int n = 3;
    one[0] = *a; one[1] = *b; one[2] = *c;
    for (int e = 0; e < 6; e++) {
        if (!((ka | kb | kc) >> e & 1)) continue;
        int k = 0;
        for (int i = 0; i < n; i++) {
            const point *p = &from[i], *q = &from[(i + 1) % n];
            const float dp = inside(p, e), dq = inside(q, e);
            if (dp >= 0) to[k++] = *p;
            if ((dp >= 0) != (dq >= 0)) {
                const float t = dp / (dp - dq);
                point *o = &to[k++];
                o->x = p->x + (q->x - p->x) * t; o->y = p->y + (q->y - p->y) * t; o->z = p->z + (q->z - p->z) * t; o->w = p->w + (q->w - p->w) * t;
                o->u = p->u + (q->u - p->u) * t; o->v = p->v + (q->v - p->v) * t; o->c = between(p->c, q->c, t);
            }
        }
        point *x = from; from = to; to = x;
        if ((n = k) < 3) return;
    }
    for (int i = 1; i + 1 < n; i++) { if (from[0].w <= 0 || from[i].w <= 0 || from[i + 1].w <= 0 || (g_back != 0 && back(&from[0], &from[i], &from[i + 1]))) continue; vertex(&from[0]); vertex(&from[i]); vertex(&from[i + 1]); }
}

typedef struct { float x, y, z, u, v; uint32_t c; } flat;
static void read_flat(flat *o, const uint8_t *p, const ge_layout *l, uint32_t vt, int through) {
    const uint32_t tc = vt & 3, cc = vt >> 2 & 7, pc = vt >> 7 & 3;
    const float ts = through ? 1.0f : tc == 1 ? 1.0f / 128 : 1.0f / 32768, ps = through ? 1.0f : pc == 1 ? 1.0f / 128 : 1.0f / 32768;
    const uint8_t *t = p + l->tex, *q = p + l->pos;
    if (tc == 3) { memcpy(&o->u, t, 4); memcpy(&o->v, t + 4, 4); }
    else if (tc == 2) { o->u = ((const uint16_t *)t)[0] * ts; o->v = ((const uint16_t *)t)[1] * ts; }
    else if (tc == 1) { o->u = t[0] * ts; o->v = t[1] * ts; }
    else o->u = o->v = 0;
    o->c = cc == 7 ? *(const uint32_t *)(p + l->color) : cc >= 4 ? color32(*(const uint16_t *)(p + l->color), cc - 4) : material();
    if (pc == 3) { memcpy(&o->x, q, 12); }
    else if (pc == 2) { o->x = ((const int16_t *)q)[0] * ps; o->y = ((const int16_t *)q)[1] * ps; o->z = through ? ((const uint16_t *)q)[2] : ((const int16_t *)q)[2] * ps; }
    else { o->x = ((const int8_t *)q)[0] * ps; o->y = ((const int8_t *)q)[1] * ps; o->z = through ? q[2] : ((const int8_t *)q)[2] * ps; }
}

/* ---- batches for vector unit 1: words that VIF1 takes as they are. Those of vertices that stay the same are kept. */
#define KEEP (g_movie[0].at ? 128u * 1024u : 1280u * 1024u)
#define MESHES 512
#define PER_PLAIN 48u
#define PER_BONES 32u
#define TRIANGLES 33u
typedef struct { uint32_t qwc, vertices, triangles, bones; float mid[4], half[4]; } batch;      /* 48 bytes; then the words. The box around it */
typedef struct { uint32_t addr, index, count, kind, bytes, used, sum, full, seen, epoch; uint16_t same; uint8_t stale; uint8_t *at; uint32_t size; } mesh;
static mesh g_mesh[MESHES];
static uint32_t g_mesh_bytes;
static struct { void *p; uint32_t frame; } g_free[64];
static uint32_t g_free_at;
static void later(void *p) {                /* the chain being drawn may have it still */
    const uint32_t k = g_free_at++ % 64;
    if (g_free[k].p) { while (g_pending || D1_CHCR & 0x100) {} free(g_free[k].p); }
    g_free[k].p = p;
    g_free[k].frame = g_frame;
}
static void mesh_drop(mesh *m) { if (m->at) { later(m->at); g_mesh_bytes -= m->size; m->at = NULL; } }
static void meshes_drop(void) { for (int i = 0; i < MESHES; i++) mesh_drop(&g_mesh[i]); }

/* Makes the batches of `count` vertices from `o` on, and gives where they end; `used` gets the number of vertices there are. */
static uint8_t *build(uint8_t *o, const uint8_t *end, const uint8_t *vertices, const uint8_t *indices, uint32_t count, const ge_layout *l, uint32_t vt, uint32_t mode, uint32_t *used) {
    const uint32_t it = vt >> 11 & 3, bones = l->weights != 0, stride = bones ? 5 : 3, per = bones ? PER_BONES : PER_PLAIN, most = bones ? TRIANGLES : 34, plain = shade(material(), mode);
    uint32_t top = 0;
    for (uint32_t i = 0; i + 2 < count; ) {
        uint16_t key[256], from[PER_PLAIN];
        uint8_t slot[256], tri[36][4];
        uint32_t n = 0, t = 0;
        memset(slot, 0xFF, sizeof slot);
        while (t < most && i + 2 < count && n + 3 <= per) {
            for (int k = 0; k < 3; k++, i++) {
                const uint32_t v = it == 0 ? i : it == 1 ? indices[i] : ((const uint16_t *)indices)[i], h = v & 255;
                if (slot[h] == 0xFF || key[h] != v) { slot[h] = (uint8_t)n; key[h] = (uint16_t)v; from[n++] = (uint16_t)v; }
                tri[t][k] = (uint8_t)(slot[h] * stride);
                if (v > top) top = v;
            }
            tri[t++][3] = 0;
        }
        const uint32_t words = 2 + 2 + n * (3 + 2 + 1 + (bones ? 2 : 0)) + 3 + (bones ? 2 : 0) + 1 + t + 1 + 4 + 1 + 8;
        if (o + sizeof(batch) + words * 4 > end) return NULL;
        batch *b = (batch *)o;
        uint32_t *w = (uint32_t *)(o + sizeof(batch));
        float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
        *w++ = V_STCYCL(stride, 1);
        *w++ = V_UNPACK(V3_32, n, 0x8000 + 1);
        for (uint32_t k = 0; k < n; k++, w += 3) {
            float *p = (float *)w;
            memcpy(p, vertices + from[k] * l->size + l->pos, 12);
            for (int j = 0; j < 3; j++) { if (p[j] < low[j]) low[j] = p[j]; if (p[j] > high[j]) high[j] = p[j]; }
        }
        *w++ = V_UNPACK(V2_32, n, 0x8000 + 2);
        if (l->tex || vt & 3) for (uint32_t k = 0; k < n; k++, w += 2) memcpy(w, vertices + from[k] * l->size + l->tex, 8);
        else { memset(w, 0, n * 8); w += n * 2; }
        *w++ = V_UNPACK(V4_8, n, 0xC000 + 3);
        if (vt & 0x1C) for (uint32_t k = 0; k < n; k++) *w++ = shade(*(const uint32_t *)(vertices + from[k] * l->size + l->color), mode);
        else for (uint32_t k = 0; k < n; k++) *w++ = plain;
        if (bones) for (uint32_t part = 0; part < 2; part++) {
            *w++ = V_UNPACK(V4_8, n, 0xC000 + 4 + part);
            for (uint32_t k = 0; k < n; k++, w++) {
                const uint8_t *q = vertices + from[k] * l->size + part * 4;
                uint32_t v = 0;
                for (uint32_t j = 0; j < 4; j++) if (part * 4 + j < l->weights) v |= (uint32_t)q[j] << j * 8;
                *w = v;
            }
        }
        *w++ = V_STCYCL(1, 1);
        *w++ = V_UNPACK(V4_8, t, 0xC000 + 1 + n * stride);
        memcpy(w, tri, t * 4);
        w += t;
        *w++ = V_UNPACK(V4_32, 1, 0x8000);
        *w++ = n; *w++ = t; *w++ = 0; *w++ = 0;
        *w++ = V_MSCAL(bones ? VU_BONES : 0);
        while ((uintptr_t)w & 15) *w++ = V_NOP;
        b->qwc = (uint32_t)((uint8_t *)w - o - sizeof(batch)) / 16;
        b->vertices = n;
        b->triangles = t;
        b->bones = bones;
        for (int k = 0; k < 3; k++) { b->mid[k] = (low[k] + high[k]) * 0.5f; b->half[k] = (high[k] - low[k]) * 0.5f; }
        b->mid[3] = 1; b->half[3] = 0;
        o = (uint8_t *)w;
    }
    *used = top + 1;
    return o;
}

/* Room for one more to keep: what has not been drawn for the longest goes, if that is some pictures ago. */
static int keep_room(uint32_t size) {
    while (g_mesh_bytes + size > KEEP) {
        mesh *old = NULL;
        for (int i = 0; i < MESHES; i++) if (g_mesh[i].at && g_mesh[i].seen + 3 < g_frame && (!old || g_mesh[i].seen < old->seen)) old = &g_mesh[i];
        if (!old) return 0;
        mesh_drop(old);
    }
    return 1;
}
static const batch *batches(const uint8_t *vertices, const uint8_t *indices, uint32_t count, const ge_layout *l, uint32_t vt, uint32_t mode, const uint8_t **end) {
    const uint32_t addr = (uint32_t)(uintptr_t)vertices, ix = (uint32_t)(uintptr_t)indices, kind = (vt & 0x1FFFF) | mode << 20, ibytes = count * (vt >> 11 & 3);
    const uint32_t h = mix(mix(addr, ix), count);
    mesh *m = NULL, *old = NULL;
    for (uint32_t i = 0; i < 8; i++) {
        mesh *k = &g_mesh[(h + i) % MESHES];
        if (k->addr == addr && k->index == ix && k->count == count && k->kind == kind) { m = k; break; }
        if (!old || k->seen < old->seen) old = k;
    }
    if (!m && !(old->count && old->seen + 1 >= g_frame)) {
        mesh_drop(old);
        *old = (mesh){ .addr = addr, .index = ix, .count = count, .kind = kind, .stale = 1, .used = 1, .seen = 0 };
        m = old;
    }
    if (m && m->seen != g_frame) {
        const uint32_t bytes = m->used * l->size, s = mix(look((const uint32_t *)vertices, bytes, 16), ix ? look((const uint32_t *)((uintptr_t)indices & ~3u), ibytes, 8) : vt & 0x1C ? 0 : material());
        m->seen = g_frame;
        if (m->stale || s != m->sum || m->epoch != g_epoch) {
            const uint32_t full = look((const uint32_t *)vertices, bytes, 64);
            if (m->stale || s != m->sum || full != m->full) { mesh_drop(m); m->same = 0; }
            m->full = full;
            m->sum = s;
            m->epoch = g_epoch;
            m->stale = 0;
        }
        if (m->same < 100) m->same++;
    }
    if (m && m->at) { *end = m->at + m->size; return (const batch *)m->at; }
    /* into the chain, which goes on behind them; and if it has been the same for a while, a copy to keep */
    if (!room(8192)) return NULL;
    uint8_t *o = (uint8_t *)(((uintptr_t)g_p + 16 + 63) & ~63u), *stop;
    uint32_t used;
    if (!(stop = build(o, (uint8_t *)g_end - 256, vertices, indices, count, l, vt, mode, &used))) return NULL;
    g_p[0] = 0x20000000u; g_p[1] = (uint32_t)(uintptr_t)stop; g_p[2] = g_p[3] = V_NOP;      /* NEXT */
    g_p = (uint32_t *)stop;
    const uint32_t size = (uint32_t)(stop - o);
    if (m) {
        if (m->used != used) { in_use(addr, used * 44, 2); m->used = used; m->stale = 1; m->same = 1; }
        else if (m->same >= 3 && keep_room(size) && (m->at = memalign(64, size))) { memcpy(m->at, o, size); m->size = size; g_mesh_bytes += size; }
    }
    *end = stop;
    return (const batch *)o;
}

/* Two batches are with vector unit 1, a half of its memory each: what the one before the last made may still be on its way
 * to the GS from the half that this one goes to. That lies behind its own vertices: if this one reaches there, it waits. */
static uint32_t g_out[2];
static uint32_t wait_for(const batch *b) {
    const uint32_t end = 1 + b->vertices * (b->bones ? 5 : 3) + b->triangles, was = g_out[0];
    g_out[0] = g_out[1];
    if (end <= was) { g_out[1] = end; return V_NOP; }
    g_out[0] = 1000;                        /* nothing is on its way now */
    g_out[1] = end;
    return V_FLUSH;
}
/* What vector unit 1 needs for a whole draw. */
static void constants(uint32_t prim, uint32_t bones) {
    const uint32_t *r = ge.reg, n = bones ? 40 : 8;
    g_tag = g_p;
    g_p[0] = 0x10000000u | (n + 1);
    g_p[1] = 0;
    g_p[2] = V_FLUSH;
    g_out[0] = g_out[1] = 1000;
    g_p[3] = V_NOP;
    g_p[4] = g_p[5] = V_NOP;
    g_p[6] = V_STCYCL(1, 1);
    g_p[7] = V_UNPACK(V4_32, n, 0);
    float *f = (float *)(g_p + 8);
    f[0] = f[1] = 1 / FAR_EDGE; f[2] = 32 / 65535.0f; f[3] = g_back != 0 ? 0 : -1;
    f[4] = f[5] = -2048 / FAR_EDGE; f[6] = -1; f[7] = g_back;
    f[8] = ge_float(GE_USCALE); f[9] = ge_float(GE_VSCALE); f[10] = ge_float(GE_UOFFSET); f[11] = ge_float(GE_VOFFSET);
    const uint64_t tag = 1ull << 46 | (uint64_t)prim << 47 | 3ull << 60, what = 0x512;
    memcpy(f + 12, &tag, 8);
    memcpy(f + 14, &what, 8);
    memcpy(f + 16, g_mg, 64);
    if (bones) for (uint32_t b = 0; b < 8; b++) for (int c = 0; c < 4; c++) {
        const float *m = ge.bone + b * 12 + c * 3;
        const float k = b < bones ? 1.0f / 128 : 0;
        float *o = f + 32 + (b * 4 + (uint32_t)c) * 4;
        o[0] = m[0] * k; o[1] = m[1] * k; o[2] = m[2] * k; o[3] = 0;
    }
    (void)r;
    g_p += 8 + n * 4;
}

/* The box around a batch: 0 nothing of it can be in the picture, 1 it is within what the GS can be told, 2 neither. */
#define ROW(o, a, b, c, d, v) "vmulax.xyzw $ACC, $vf" a ", $vf" v "x\n vmadday.xyzw $ACC, $vf" b ", $vf" v "y\n vmaddaz.xyzw $ACC, $vf" c ", $vf" v "z\n vmaddw.xyzw $vf" o ", $vf" d ", $vf0w\n"
#define BOX(o, a, b, c, v) "vmulax.xyzw $ACC, $vf" a ", $vf" v "x\n vmadday.xyzw $ACC, $vf" b ", $vf" v "y\n vmaddz.xyzw $vf" o ", $vf" c ", $vf" v "z\n"
static int seen(const batch *b) {
    unsigned long long out, cut;
    quad a, c, d, e;
    __asm__ volatile("lqc2 $vf9, 0(%1)\n lqc2 $vf10, 0(%2)\n"
        ROW("11", "28", "29", "30", "31", "9")              /* how far the middle is from each edge */
        BOX("13", "19", "20", "24", "10")                   /* and how far the box goes towards it */
        "vadd.xyzw $vf15, $vf11, $vf13\n qmfc2 %0, $vf15\n" : "=r"(a) : "r"(b->mid), "r"(b->half), "m"(*b));
    __asm__("pcgtw %0, $0, %1\n ppach %0, $0, %0" : "=&r"(out) : "r"(a));
    if (out) return 0;
    __asm__ volatile(ROW("11", "1", "2", "3", "4", "9") ROW("12", "5", "6", "7", "8", "9") BOX("13", "21", "22", "23", "10") BOX("14", "25", "26", "27", "10")
        "vadd.xyzw $vf15, $vf11, $vf13\n vadd.xyzw $vf16, $vf12, $vf14\n vsub.xyzw $vf17, $vf11, $vf13\n vsub.xyzw $vf18, $vf12, $vf14\n"
        "qmfc2 %0, $vf15\n qmfc2 %1, $vf16\n qmfc2 %2, $vf17\n qmfc2 %3, $vf18\n" : "=r"(a), "=r"(c), "=r"(d), "=r"(e));
    __asm__("pcgtw %0, $0, %2\n pcgtw %1, $0, %3\n ppach %0, %1, %0\n pcpyud %1, %0, %0\n or %0, %0, %1" : "=&r"(out), "=&r"(cut) : "r"(a), "r"(c));
    if (out) return 0;
    __asm__("pcgtw %0, $0, %2\n pcgtw %1, $0, %3\n ppach %0, %1, %0\n pcpyud %1, %0, %0\n or %0, %0, %1" : "=&r"(cut), "=&r"(out) : "r"(d), "r"(e));
    return cut ? 2 : 1;
}
static void edges(void) {                   /* for seen(), and what follows it: nobody else uses vector unit 0 in between */
    __asm__ volatile("lqc2 $vf1, 0(%0)\n lqc2 $vf2, 16(%0)\n lqc2 $vf3, 32(%0)\n lqc2 $vf4, 48(%0)\n lqc2 $vf5, 64(%0)\n lqc2 $vf6, 80(%0)\n lqc2 $vf7, 96(%0)\n lqc2 $vf8, 112(%0)\n"
        "lqc2 $vf28, 128(%0)\n lqc2 $vf29, 144(%0)\n lqc2 $vf30, 160(%0)\n lqc2 $vf31, 176(%0)\n vabs.xyzw $vf19, $vf28\n vabs.xyzw $vf20, $vf29\n vabs.xyzw $vf24, $vf30\n"
        "vabs.xyzw $vf21, $vf1\n vabs.xyzw $vf22, $vf2\n vabs.xyzw $vf23, $vf3\n vabs.xyzw $vf25, $vf5\n vabs.xyzw $vf26, $vf6\n vabs.xyzw $vf27, $vf7\n" : : "r"(g_edge), "m"(g_edge));
}
/* Of a batch that reaches beyond an edge vector unit 1 draws the triangles that do not. The others are cut here, by
 * vector unit 0: a corner goes with how far it is inside of each edge, so that of a new one, between two, is known too. */
typedef struct { float p[4], t[4], c[4], d[8]; } corner;        /* place times w, texture's place and 1, colour */
typedef struct { int32_t t[4], c[4], p[4]; } done_corner;       /* as the GS gets it */
static float g_scales[4][4] __attribute__((aligned(16)));
static void hand_begin(void) {
    memcpy(g_scales[0], g_m, 16); memcpy(g_scales[1], g_m + 4, 16); memcpy(g_scales[2], g_m + 8, 16); memcpy(g_scales[3], g_m + 12, 16);
    __asm__ volatile("lqc2 $vf21, 0(%0)\n lqc2 $vf22, 16(%0)\n lqc2 $vf23, 32(%0)\n lqc2 $vf25, 48(%0)\n" : : "r"(g_scales), "m"(g_scales));
    static const float LIMIT[4] __attribute__((aligned(16))) = { 65535.0f, 0, 0, 0 };
    __asm__ volatile("lqc2 $vf26, 0(%0)\n" : : "r"(LIMIT), "m"(LIMIT));
}
static uint32_t corner_of(corner *o, const float *pos, uint32_t color) {      /* its texture's place is there; gives which of the picture's edges it is beyond */
    static float at[4] __attribute__((aligned(16)));
    quad a;
    unsigned long long k;
    at[0] = pos[0]; at[1] = pos[1]; at[2] = pos[2];
    __asm__ volatile("lqc2 $vf9, 0(%1)\n pextlb %0, $0, %3\n pextlh %0, $0, %0\n qmtc2 %0, $vf10\n vitof0.xyzw $vf10, $vf10\n sqc2 $vf10, 32(%2)\n"
        ROW("11", "21", "22", "23", "25", "9") ROW("12", "1", "2", "3", "4", "9") ROW("13", "5", "6", "7", "8", "9") ROW("14", "28", "29", "30", "31", "9")
        "sqc2 $vf11, 0(%2)\n sqc2 $vf12, 48(%2)\n sqc2 $vf13, 64(%2)\n qmfc2 %0, $vf14\n" : "=&r"(a) : "r"(at), "r"(o), "r"(color), "m"(at) : "memory");
    __asm__("pcgtw %0, $0, %1\n ppach %0, $0, %0" : "=&r"(k) : "r"(a));
    return (uint32_t)((k & 1) | (k >> 15 & 2) | (k >> 30 & 4) | (k >> 45 & 8));
}
static void middle(corner *o, const corner *a, const corner *b, float t) {
#define MIX(i) "lqc2 $vf11, " i "(%1)\n lqc2 $vf12, " i "(%2)\n vsub.xyzw $vf12, $vf12, $vf11\n vmulaw.xyzw $ACC, $vf11, $vf0w\n vmaddx.xyzw $vf11, $vf12, $vf10x\n sqc2 $vf11, " i "(%0)\n"
    __asm__ volatile("qmtc2 %3, $vf10\n" MIX("0") MIX("16") MIX("32") MIX("48") MIX("64") : : "r"(o), "r"(a), "r"(b), "r"(t) : "memory");
}
static void finish_corner(done_corner *o, const corner *a) {
    __asm__ volatile("lqc2 $vf11, 0(%1)\n lqc2 $vf12, 16(%1)\n lqc2 $vf13, 32(%1)\n vdiv $Q, $vf0w, $vf11w\n vftoi0.xyzw $vf13, $vf13\n sqc2 $vf13, 16(%0)\n vwaitq\n"
        "vmulq.xyz $vf11, $vf11, $Q\n vmulq.xyz $vf12, $vf12, $Q\n vminix.z $vf11, $vf11, $vf26x\n sqc2 $vf12, 0(%0)\n vmaxx.z $vf11, $vf11, $vf0x\n"
        "vftoi4.xy $vf14, $vf11\n vftoi0.z $vf14, $vf11\n vsubw.w $vf14, $vf0, $vf0w\n sqc2 $vf14, 32(%0)\n" : : "r"(o), "r"(a) : "memory");
}
static void cut_triangle(const corner *a, const corner *b, const corner *c, uint32_t beyond_) {
    static corner made[24] __attribute__((aligned(16)));
    static done_corner out[12] __attribute__((aligned(16)));
    const corner *one[12] = { a, b, c }, *two[12], **from = one, **to = two;
    int n = 3, m = 0;
    for (int e = 0; e < 6; e++) {
        if (!(beyond_ >> e & 1)) continue;
        int k = 0;
        for (int i = 0; i < n; i++) {
            const corner *p = from[i], *q = from[i + 1 < n ? i + 1 : 0];
            const float dp = p->d[e], dq = q->d[e];
            if (dp >= 0) to[k++] = p;
            if ((dp >= 0) != (dq >= 0)) { corner *o = &made[m++]; middle(o, p, q, dp / (dp - dq)); to[k++] = o; }
        }
        const corner **x = from; from = to; to = x;
        if ((n = k) < 3) return;
    }
    if (!room(8 * 3 * 48) || g_list_n > 30000) return;
    for (int i = 0; i < n; i++) { if (from[i]->p[3] <= 0) return; finish_corner(&out[i], from[i]); }
    for (int i = 1; i + 1 < n; i++) {
        const done_corner *u = &out[0], *v = &out[i], *w = &out[i + 1];
        if (g_back != 0 && ((float)(v->p[0] - u->p[0]) * (float)(w->p[1] - u->p[1]) - (float)(v->p[1] - u->p[1]) * (float)(w->p[0] - u->p[0])) * g_back < 0) continue;
        done_corner *o = (done_corner *)g_p;
#define COPY(d, s) __asm__ volatile("lq $8, 0(%1)\n lq $9, 16(%1)\n lq $10, 32(%1)\n sq $8, 0(%0)\n sq $9, 16(%0)\n sq $10, 32(%0)" : : "r"(d), "r"(s) : "$8", "$9", "$10", "memory")
        COPY(o, u); COPY(o + 1, v); COPY(o + 2, w);
        g_p += 36;
        g_list_n += 3;
    }
}
static void by_hand(const batch *b, uint32_t prim) {
    const uint32_t *w = (const uint32_t *)(b + 1), n = b->vertices;
    const float *pos = (const float *)(w + 2), *uv = pos + n * 3 + 1;
    const uint32_t *col = (const uint32_t *)(uv + n * 2) + 1;
    const uint8_t *tri = (const uint8_t *)(col + n + 2);
    const float us = ge_float(GE_USCALE), vs = ge_float(GE_VSCALE), uo = ge_float(GE_UOFFSET), vo = ge_float(GE_VOFFSET);
    static corner p[PER_PLAIN] __attribute__((aligned(16)));
    static uint8_t out[PER_PLAIN * 3], far_[PER_PLAIN * 3];     /* 0xFF: not known yet */
    static float at[4] __attribute__((aligned(16)));
    int any = 0;
    for (uint32_t i = 0; i < n; i++) {
        quad a, c;
        unsigned long long k, t;
        at[0] = pos[i * 3]; at[1] = pos[i * 3 + 1]; at[2] = pos[i * 3 + 2];
        __asm__ volatile("lqc2 $vf9, 0(%2)\n" ROW("11", "1", "2", "3", "4", "9") ROW("12", "5", "6", "7", "8", "9") "qmfc2 %0, $vf11\n qmfc2 %1, $vf12\n" : "=r"(a), "=r"(c) : "r"(at), "m"(at));
        __asm__("pcgtw %0, $0, %2\n pcgtw %1, $0, %3\n ppach %0, %1, %0\n pcpyud %1, %0, %0" : "=&r"(k), "=&r"(t) : "r"(a), "r"(c));
        out[i * 3] = k | t ? (uint8_t)((k & 1) | (k >> 15 & 2) | (k >> 30 & 4) | (k >> 45 & 8) | (t << 4 & 16) | (t >> 11 & 32)) : 0;
        any |= out[i * 3];
        far_[i * 3] = 0xFF;
    }
    if (!any || !need(b->triangles * 3 * 48 * 3 + 64)) return;
    list_begin(prim);
    for (uint32_t t = 0; t < b->triangles; t++, tri += 4) {
        const uint32_t o = out[tri[0]] | out[tri[1]] | out[tri[2]];
        if (!o || out[tri[0]] & out[tri[1]] & out[tri[2]]) continue;
        for (int k = 0; k < 3; k++) if (far_[tri[k]] == 0xFF) {
            const uint32_t i = tri[k] / 3;
            p[i].t[0] = uv[i * 2] * us + uo; p[i].t[1] = uv[i * 2 + 1] * vs + vo; p[i].t[2] = 1; p[i].t[3] = 0;
            far_[tri[k]] = (uint8_t)corner_of(&p[i], pos + i * 3, col[i]);
        }
        if (far_[tri[0]] & far_[tri[1]] & far_[tri[2]]) continue;
        cut_triangle(&p[tri[0] / 3], &p[tri[1] / 3], &p[tri[2] / 3], o);
    }
    list_end();
}

/* ---- */
extern uint32_t VU_end[];
static void begin(void) {
    if (g_drawing) return;
    g_p = (uint32_t *)g_chain[g_which];
    g_end = (uint32_t *)(g_chain[g_which] + CHAIN);
    g_drawing = 1;
    g_drawn = 0;
    ge.dirty = D_ALL;
    g_known = 0;
    static int loaded;
    if (!loaded) {                          /* vector unit 1's program, which stays */
        loaded = 1;
        const uint32_t n = (uint32_t)((uint8_t *)VU_end - (uint8_t *)VU_code) / 8;
        g_p[0] = 0x10000000u | ((n + 1) / 2 + 1);
        g_p[1] = 0;
        g_p[2] = V_FLUSHE;
        g_p[3] = V_NOP;
        g_p[4] = V_BASE(40);
        g_p[5] = V_OFFSET(492);
        g_p[6] = V_NOP;
        g_p[7] = V_MPG(n, 0);
        memcpy(g_p + 8, VU_code, n * 8);
        g_p += 8 + n * 2;
        while ((uintptr_t)g_p & 15) *g_p++ = V_NOP;
    }
    open_direct(V_FLUSH);
    regs(8);
    reg(XYOFFSET, (uint64_t)((2048 - W / 2) * 16 + 8) | (uint64_t)((2048 - H / 2) * 16 + 8) << 32);     /* the PSP looks at a pixel's middle, the GS at its corner */
    reg(PRMODECONT, 1);
    reg(COLCLAMP, 1);
    reg(DTHE, 0);
    reg(TEXA, 0x80 | 0x80ull << 32);
    reg(PABE, 0);
    reg(FBA, 0);
    reg(TEXFLUSH, 0);
    close_direct();
}

static void set_filter(int fewer) {
    open_direct(V_FLUSH);
    regs_open();
    filter(fewer);
    regs_close();
    close_direct();
}
static float most(float a, float b) { a = __builtin_fabsf(a); b = __builtin_fabsf(b); return a > b ? a : b; }
/* The PSP looks at how many texels it is to the next pixel, in 16ths of a power of two. */
static int many(float across, float down) { return most(across, down) > 1.0443f; }
static int fewer_of(const point *a, const point *b, const point *c, float tw, float th) {      /* of a triangle in front of the eye */
    if (a->w <= 0 || b->w <= 0 || c->w <= 0) return 1;
    const float qa = 1 / a->w, qb = 1 / b->w, qc = 1 / c->w, x = a->x * qa, y = a->y * qa;
    const float x1 = b->x * qb - x, y1 = b->y * qb - y, x2 = c->x * qc - x, y2 = c->y * qc - y, det = x1 * y2 - x2 * y1;
    if (det == 0) return 1;
    const float u1 = (b->u - a->u) * tw, u2 = (c->u - a->u) * tw, v1 = (b->v - a->v) * th, v2 = (c->v - a->v) * th;
    return most(most(u1 * y2 - u2 * y1, u2 * x1 - u1 * x2), most(v1 * y2 - v2 * y1, v2 * x1 - v1 * x2)) > 1.0443f * __builtin_fabsf(det);
}
/* Four corners around a flat piece, as far from the eye as each other: what the game's writing, buttons and notes are.
 * Places in sixteenths and texels in sixteenths, nothing to divide. 0: it is not such a piece. */
static int flat_out(const int *x, const int *y, uint32_t depth, int *u, int *v, const uint32_t *color, uint32_t look_of);
static int flat_piece(const point *p, float tw, float th, uint32_t look_of) {
    const float w = p[0].w;
    if (!(w > 0) || p[1].w != w || p[2].w != w || p[3].w != w) return 0;
    const float q = 1.0f / w;
    int x[4], y[4], u[4], v[4];
    float z = p[2].z * q;
    if (z < 0 || z > 65535) return 0;
    for (int i = 0; i < 4; i++) {
        const float a = p[i].x * q * 16, b = p[i].y * q * 16, c = p[i].u * tw * 16, d = p[i].v * th * 16;
        if (a < 0 || a > 65000 || b < 0 || b > 65000 || c < 0 || c > 16300 || d < 0 || d > 16300) return 0;
        x[i] = (int)(a + 0.5f); y[i] = (int)(b + 0.5f); u[i] = (int)(c + 0.5f); v[i] = (int)(d + 0.5f);
    }
    const uint32_t color[4] = { p[0].c, p[1].c, p[2].c, p[3].c };
    return flat_out(x, y, (uint32_t)z, u, v, color, look_of);
}
/* The same at once, for a fan of four as nearly all of them are: floats, and a colour each. */
typedef struct { float u, v; uint32_t c; float x, y, z; } leaf;
static int flat_quick(const leaf *f, float tw, float th, float us, float vs, float uo, float vo, uint32_t mode, uint32_t look_of) {
    static float half_[4] __attribute__((aligned(16))) = { 1 / 32.0f, 1 / 32.0f, 0, 0 };
    static int32_t at[4][4] __attribute__((aligned(16)));
    static float m[4][4] __attribute__((aligned(16)));
    int x[4], y[4], u[4], v[4];
    uint32_t color[4];
    quad a;
    unsigned long long k;
    memcpy(m, g_m, 64);
#define PLACE(n) "lw $8, " n "*24+12(%1)\n lw $9, " n "*24+16(%1)\n lw $10, " n "*24+20(%1)\n pextlw $8, $9, $8\n pcpyld $8, $10, $8\n qmtc2 $8, $vf9\n"
#define ROW3(o, v) "vmulax.xyzw $ACC, $vf21, $vf" v "x\n vmadday.xyzw $ACC, $vf22, $vf" v "y\n vmaddaz.xyzw $ACC, $vf23, $vf" v "z\n vmaddw.xyzw $vf" o ", $vf25, $vf0w\n"
#define FIXED(o, at) "vmulq.xyz $vf" o ", $vf" o ", $Q\n vadd.xy $vf" o ", $vf" o ", $vf10\n vftoi4.xy $vf15, $vf" o "\n vftoi0.z $vf15, $vf" o "\n sqc2 $vf15, " at "(%2)\n"
    __asm__ volatile("lqc2 $vf21, 0(%3)\n lqc2 $vf22, 16(%3)\n lqc2 $vf23, 32(%3)\n lqc2 $vf25, 48(%3)\n lqc2 $vf10, 0(%4)\n"
        PLACE("0") ROW3("11", "9") "vdiv $Q, $vf0w, $vf11w\n" PLACE("1") ROW3("12", "9") PLACE("2") ROW3("13", "9") PLACE("3") ROW3("14", "9")
        "vsub.xyzw $vf15, $vf12, $vf11\n vsub.xyzw $vf16, $vf13, $vf11\n vsub.xyzw $vf17, $vf14, $vf11\n vabs.w $vf15, $vf15\n vabs.w $vf16, $vf16\n vabs.w $vf17, $vf17\n vadd.w $vf15, $vf15, $vf16\n vadd.w $vf15, $vf15, $vf17\n"
        "vaddw.x $vf16, $vf0, $vf15w\n vaddw.y $vf16, $vf0, $vf11w\n qmfc2 %0, $vf16\n vwaitq\n" FIXED("11", "0") FIXED("12", "16") FIXED("13", "32") FIXED("14", "48")
        : "=r"(a) : "r"(f), "r"(at), "r"(m), "r"(half_) : "$8", "$9", "$10", "memory");
    k = (unsigned long long)a;
    if ((uint32_t)k << 1 || (int32_t)(k >> 32) <= 0) return 0;      /* not as far from the eye, or behind it */
    const float ux = us * tw * 16, vx = vs * th * 16, u0 = uo * tw * 16 + 0.5f, v0 = vo * th * 16 + 0.5f;
    uint32_t bad = 0;
    for (int i = 0; i < 4; i++) {
        x[i] = at[i][0]; y[i] = at[i][1];
        u[i] = (int)(f[i].u * ux + u0); v[i] = (int)(f[i].v * vx + v0);
        bad |= (uint32_t)((uint32_t)x[i] > 65000u) | ((uint32_t)y[i] > 65000u) | ((uint32_t)u[i] > 16300u) | ((uint32_t)v[i] > 16300u);
    }
    if (bad || (uint32_t)at[2][2] > 65535u) return 0;
    color[0] = shade(f[0].c, mode);
    for (int i = 1; i < 4; i++) color[i] = f[i].c == f[0].c ? color[0] : shade(f[i].c, mode);
    return flat_out(x, y, (uint32_t)at[2][2], u, v, color, look_of);
}
static int flat_out(const int *x, const int *y, uint32_t depth, int *u, int *v, const uint32_t *color, uint32_t look_of) {
    const int dx1 = x[1] - x[0], dy1 = y[1] - y[0], dx2 = x[2] - x[0], dy2 = y[2] - y[0], det = dx1 * dy2 - dx2 * dy1;
    if (!det) return 1;
    if (g_back != 0 && (det < 0) == (g_back > 0)) return 1;
    const int even = color[0] == color[1] && color[0] == color[2] && color[0] == color[3];
    const int box = !dy1 && x[2] == x[1] && x[3] == x[0] && y[3] == y[2], same = even && box && v[0] == v[1] && u[1] == u[2] && v[2] == v[3] && u[3] == u[0];
    const float inv = 1.0f / (float)det;
    const int du1 = u[1] - u[0], du2 = u[2] - u[0], dv1 = v[1] - v[0], dv2 = v[2] - v[0];
    const int fewer = many(most((float)(du1 * dy2 - du2 * dy1), (float)(du2 * dx1 - du1 * dx2)) * inv, most((float)(dv1 * dy2 - dv2 * dy1), (float)(dv2 * dx1 - dv1 * dx2)) * inv);
    open_direct(V_FLUSH);
    if (look_of & 1u << 4) {
        regs_open(); filter(fewer); regs_close();
        /* a pixel's middle may be just where one texel ends and the next begins: it is the next one's */
        if (!(ge.reg[GE_TFLT] >> (fewer ? 0 : 8) & 1)) for (int i = 0; i < 4; i++) { u[i]++; v[i]++; }
    }
#define CORNER(i) (g_p[0] = (uint32_t)u[i], g_p[1] = (uint32_t)v[i], g_p[2] = g_p[3] = 0, g_p[4] = (uint32_t)x[i], g_p[5] = (uint32_t)y[i], g_p[6] = depth, g_p[7] = 0, g_p += 8)
#define COLOR(k) do { const uint32_t c_ = (k); g_p[0] = c_ & 0xFF; g_p[1] = c_ >> 8 & 0xFF; g_p[2] = c_ >> 16 & 0xFF; g_p[3] = c_ >> 24; g_p += 4; } while (0)
    if (same) {
        put64(1 | 0x8000u | 1ull << 46 | (uint64_t)(6 | look_of | 1u << 8) << 47 | 5ull << 60, 0x53531);
        COLOR(color[2]);
        CORNER(0);
        CORNER(2);
    } else {
        put64(4 | 0x8000u | 1ull << 46 | (uint64_t)(5 | 1u << 3 | look_of | 1u << 8) << 47 | 3ull << 60, 0x531);
        for (int i = 0; i < 4; i++) { COLOR(color[i]); CORNER(i); }
    }
    close_direct();
    return 1;
}

void gfx_draw(int prim, uint32_t count, const void *vertices, const void *indices) {
    const uint32_t *r = ge.reg, vt = r[GE_VTYPE], it = vt >> 11 & 3;
    const int through = vt >> 23 & 1, clear = r[GE_CLEAR] & 1, textured = (r[GE_TME] & 1) && !clear;
    const ge_layout *l = ge_layout_of(vt);
    begin();
    gfx_count.prims++;
    gfx_count.vertices += count;
    if (count > 65535 || !need(0x10000)) return;
    static int was_clear = -1, was_textured = -1;
    static uint32_t moved;
    moved |= ge.dirty & (D_WORLD | D_VIEW | D_PROJ | D_PORT);
    if (!through && moved) { place(moved); moved = 0; }
    if (ge.dirty & (D_STATE | D_TEXTURE | D_CLUT | D_PORT) || clear != was_clear || textured != was_textured) {
        state(clear, textured, V_FLUSH);
        was_clear = clear;
        was_textured = textured;
    }
    ge.dirty = 0;
    g_back = !(r[GE_BCE] & 1) || through || clear ? 0 : r[GE_CULL] & 1 ? 1.0f : -1.0f;
    const uint32_t mode = (textured ? M_TEX : 0) | (textured && (r[GE_TPSM] & 15) == 3 && r[GE_TFUNC] >> 8 & 1 ? M_DIRECT : 0) | (!clear && is_dark() ? M_DARK : 0);
    const uint32_t look_of = (uint32_t)textured << 4 | (clear || !(r[GE_ABE] & 1) ? 0 : 1u << 6);
    if (prim == 3 && !through && (vt & 0x180) == 0x180 && ((vt & 3) == 0 || (vt & 3) == 3) && ((vt & 0x1C) == 0 || (vt & 0x1C) == 0x1C) && (vt >> 9 & 3) < 2 && it < 3 && count >= 3) {
        const uint8_t *end;
        const batch *b = batches(vertices, indices, count, l, vt, mode, &end);
        if (!b && need(CHAIN - 0x2000)) b = batches(vertices, indices, count, l, vt, mode, &end);
        if (!b) gfx_count.dropped++;
        if (!b || !room(4096)) return;
        const uint32_t kind = 3 | 1u << 3 | look_of;
        const batch *cut[256];
        uint32_t cuts = 0;
        if (textured) set_filter(1);
        constants(kind, l->weights);
        if (l->weights) for (const batch *q = b; (const uint8_t *)q < end; q = (const batch *)((const uint8_t *)(q + 1) + q->qwc * 16)) { if (room(64)) ref(q + 1, q->qwc, wait_for(q), V_NOP); }
        else {
            edges();
            for (const batch *q = b; (const uint8_t *)q < end; q = (const batch *)((const uint8_t *)(q + 1) + q->qwc * 16)) {
                const int s = seen(q);
                if (s && room(64)) ref(q + 1, q->qwc, wait_for(q), V_NOP);
                if (s == 2 && cuts < 256) cut[cuts++] = q;
            }
            if (cuts) hand_begin();
            for (uint32_t i = 0; i < cuts; i++) by_hand(cut[i], kind);
            gfx_count.cut += cuts;
        }
        g_drawn = 1;
        return;
    }
    if (!need(count * 6 * 48 + 256)) return;
#define AT(i) ((const uint8_t *)vertices + (it == 0 ? (i) : it == 1 ? ((const uint8_t *)indices)[i] : ((const uint16_t *)indices)[i]) * l->size)
    const float tw = (float)(1u << (r[GE_TSIZE0] & 15)), th = (float)(1u << (r[GE_TSIZE0] >> 8 & 15));
    const float us = through ? 1 / tw : ge_float(GE_USCALE), vs = through ? 1 / th : ge_float(GE_VSCALE), uo = through ? 0 : ge_float(GE_UOFFSET), vo = through ? 0 : ge_float(GE_VOFFSET);
#define GET(o, i) do { flat f_; read_flat(&f_, AT(i), l, vt, through); if (through) { (o).x = f_.x + 2048 - W / 2; (o).y = f_.y + 2048 - H / 2; (o).z = f_.z; (o).w = 1; } else turn(&(o), f_.x, f_.y, f_.z); \
        (o).u = f_.u * us + uo; (o).v = f_.v * vs + vo; (o).c = shade(f_.c, mode); } while (0)
    g_drawn = 1;
    if (prim == 6) {
        const float back_ = g_back;
        g_back = 0;                         /* these have none */
        for (uint32_t i = 0; i + 1 < count; i += 2) {
            point p[4];
            GET(p[0], i);
            GET(p[2], i + 1);
            p[0].c = p[2].c;
            p[0].z = p[2].z * (p[0].w / p[2].w);
            p[1] = p[2]; p[3] = p[2];
            p[1].y = p[0].y * p[2].w / p[0].w; p[1].v = p[0].v; p[3].x = p[0].x * p[2].w / p[0].w; p[3].u = p[0].u;
            if (flat_piece(p, tw, th, look_of)) continue;
            if (textured) set_filter(fewer_of(&p[0], &p[1], &p[2], tw, th));
            list_begin(3 | 1u << 3 | look_of);
            triangle(&p[0], &p[1], &p[2]);
            triangle(&p[0], &p[2], &p[3]);
            list_end();
        }
        g_back = back_;
    } else if (prim == 1 || prim == 2) {
        list_begin((uint32_t)prim | 1u << 3 | look_of);
        for (uint32_t i = 0; i < count; i++) { point a; GET(a, i); if (a.w > 0) vertex(&a); }
        list_end();
    } else if ((prim == 4 || prim == 5) && count == 4) {
        if (prim == 5 && it == 0 && !through && (vt & 0x7FF) == 0x19F && flat_quick(vertices, tw, th, us, vs, uo, vo, mode, look_of)) return;
        point p[4];
        GET(p[0], 0);
        GET(p[1], 1);
        GET(p[2], prim == 5 ? 2 : 3);
        GET(p[3], prim == 5 ? 3 : 2);
        if (flat_piece(p, tw, th, look_of)) return;
        if (textured) set_filter(fewer_of(&p[0], &p[1], &p[2], tw, th));
        list_begin(3 | 1u << 3 | look_of);
        if (prim == 5) { triangle(&p[0], &p[1], &p[2]); triangle(&p[0], &p[2], &p[3]); }
        else { triangle(&p[0], &p[1], &p[3]); triangle(&p[1], &p[2], &p[3]); }
        list_end();
    } else if (prim >= 3 && prim <= 5 && count >= 3) {
        point a, b, c;
        GET(a, 0);
        GET(b, 1);
        GET(c, 2);
        if (textured) set_filter(fewer_of(&a, &b, &c, tw, th));
        list_begin(3 | 1u << 3 | look_of);
        if (prim == 3) for (uint32_t i = 0; i + 2 < count; i += 3) { GET(a, i); GET(b, i + 1); GET(c, i + 2); triangle(&a, &b, &c); }
        else for (uint32_t i = 2; i < count; i++) {
            GET(c, i);
            if (prim == 4 && i & 1) triangle(&b, &a, &c); else triangle(&a, &b, &c);     /* every second one of a strip runs the other way */
            if (prim == 4) a = b;
            b = c;
        }
        list_end();
    }
}

void gfx_copy(uint32_t from, uint32_t fs, uint32_t to, uint32_t ts, uint32_t w, uint32_t h, uint32_t bpp) {
    if (!psp_mem_ptr(from, 1) || !psp_mem_ptr(to, 1)) return;
    for (uint32_t y = 0; y < h; y++) memmove(rt_ptr(to + y * ts * bpp), rt_ptr(from + y * fs * bpp), w * bpp);
}
void gfx_finish(void) {}
/* Which pages of the memory have something in them that was drawn: the game tells of much that has not. */
static uint8_t g_page[0x02000000 >> 12];
static void in_use(uint32_t a, uint32_t s, uint8_t what) { a &= 0x01FFFFFF; for (uint32_t p = a >> 12; p <= (a + s - 1) >> 12 && p < sizeof g_page; p++) g_page[p] |= what; }
void gfx_touched(uint32_t a, uint32_t s) {
    if (!s || s >= 0x200000) { g_epoch++; return; }
    const uint32_t from = (a & 0x01FFFFFF) >> 12, to = ((a & 0x01FFFFFF) + s - 1) >> 12;
    int any = 0;
    for (uint32_t p = from; p <= to && p < sizeof g_page; p++) any |= g_page[p];
    if (any & 1) for (int i = 0; i < TEXTURES; i++) if (g_tex[i].used && g_tex[i].addr < a + s && a < g_tex[i].addr + g_tex[i].bytes) g_tex[i].there = 0;
    if (any & 2) for (int i = 0; i < MESHES; i++) if (g_mesh[i].count && g_mesh[i].addr < a + s && a < g_mesh[i].addr + g_mesh[i].used * 44) g_mesh[i].stale = 1;
}
void gfx_copied(uint32_t a, uint32_t s) { gfx_touched(a, s); }
uint32_t plat_vblanks(void) { return g_blanks; }

/* At every vertical blank: a picture that is done is shown. */
static int on_blank(int cause) {
    (void)cause;
    rt_due = 1;
    g_blanks++;
    if (g_pending && (GS_CSR & 2)) {
        GS_DISPFB2 = (SHOW_AT + (uint32_t)g_show * SHOW_PAGES) | 8u << 9 | (uint64_t)GS_PSM_32 << 15;
        g_pending = 0;
    }
    __asm__ volatile("sync.l; ei");
    return 0;
}
/* The finished picture for the television: as wide as it is, 340 or 448 rows of its 272. In strips, which suits the GS's cache. */
static void show(uint32_t page) {
    open_direct(V_FLUSH);
    regs(9);
    reg(TEXFLUSH, 0);
    reg(FRAME, page | 8u << 16 | (uint64_t)GS_PSM_32 << 24);
    reg(ZBUF, DEPTH_AT | 0xAull << 24 | 1ull << 32);
    reg(TEST, 1u << 16 | 1u << 17);
    reg(SCISSOR, (uint64_t)(W - 1) << 16 | (uint64_t)(SHOW_H - 1) << 48);
    reg(XYOFFSET, 8 | 8ull << 32);
    reg(TEX0, 8ull << 14 | (uint64_t)GS_PSM_32 << 20 | 9ull << 26 | 9ull << 30 | 1ull << 35);
    reg(TEX1, 1 | 1u << 5 | 1u << 6);
    reg(CLAMP, 2 | 2u << 2 | (uint64_t)(W - 1) << 14 | (uint64_t)(H - 1) << 34);
    put64((W / 32) | 0x8000u | 1ull << 46 | (uint64_t)(6 | 1u << 4 | 1u << 8) << 47 | 4ull << 60, 0x5353);
    for (uint32_t x = 0; x < W; x += 32) for (uint32_t k = 0; k < 2; k++) {
        g_p[0] = (x + k * 32) * 16; g_p[1] = k * H * 16; g_p[2] = g_p[3] = 0;
        g_p[4] = (x + k * 32) * 16; g_p[5] = k * SHOW_H * 16; g_p[6] = g_p[7] = 0;
        g_p += 8;
    }
    regs(1);
    reg(FINISH, 0);
    close_direct();
}
void gfx_flip(uint32_t addr, uint32_t stride, int format) {
    (void)addr; (void)stride; (void)format;
    if (!g_drawing) return;
    if (!need(4096)) return;
    g_buffer ^= 1;
    show(SHOW_AT + (uint32_t)g_buffer * SHOW_PAGES);
    send(1);
    g_show = g_buffer;
    g_pending = 1;
    g_drawing = 0;
    g_frame++;
    for (int i = 0; i < 64; i++) if (g_free[i].p && g_free[i].frame + 2 < g_frame) { free(g_free[i].p); g_free[i].p = NULL; }
    mesh *m = &g_mesh[g_frame % MESHES];
    if (m->at && m->seen + 300 < g_frame) mesh_drop(m);
    gfx_count.frames++;
    gfx_count.textures = g_ring * 8192;
    gfx_shown();
}

void gfx_idle(void) { while (!(GS_CSR & 2) || D1_CHCR & 0x100) {} }
int gfx_wide;
void gfx_set_wide(int wide) {
    gfx_wide = wide != 0;
    REG64(0x120000A0) = 716u | (50u + (448 - SHOW_H) / 2) << 12 | 4u << 23 | 2399ull << 32 | (uint64_t)(SHOW_H - 1) << 44;     /* DISPLAY2 */
}
int gfx_init(void) {
    g_clut_at = SHOW_AT + 2 * SHOW_PAGES;
    g_tex_at = g_clut_at + 8;
    g_tex_pages = MOST_PAGES - g_tex_at;
    for (int i = 0; i < 2; i++) if (!(g_chain[i] = memalign(64, CHAIN))) return -1;
    REG32(0x10003000) = 1;                  /* GIF */
    REG32(0x10003C10) = 1;                  /* VIF1 */
    __asm__ volatile("sync.l");
    GS_CSR = 0x200;
    __asm__ volatile("sync.l");
    GsPutIMR(0xFF00);
    SetGsCrt(1, 2, 0);                      /* interlaced, NTSC, a field at a time */
    REG64(0x12000000) = 0;                  /* PMODE: nothing yet */
    REG64(0x120000E0) = 0;                  /* what is around the picture: black */
    GS_DISPFB2 = SHOW_AT | 8u << 9 | (uint64_t)GS_PSM_32 << 15;
    REG64(0x120000A0) = 716u | (50u + (448 - SHOW_H) / 2) << 12 | 4u << 23 | 2399ull << 32 | (uint64_t)(SHOW_H - 1) << 44;     /* DISPLAY2 */
    D1_CHCR = 0;
    REG32(0x1000E000) |= 1;                 /* the DMA */
    REG32(0x10003C20) = 0;
    /* whatever was in the GS's memory, of the program that started this one, is not to be seen */
    g_p = (uint32_t *)g_chain[0];
    g_end = (uint32_t *)(g_chain[0] + CHAIN);
    open_direct(V_FLUSH);
    regs(9);
    reg(PRMODECONT, 1);
    reg(FRAME, 16u << 16 | (uint64_t)GS_PSM_32 << 24);
    reg(ZBUF, 0xAull << 24 | 1ull << 32);
    reg(TEST, 1u << 16 | 1u << 17);
    reg(SCISSOR, 1023ull << 16 | 1023ull << 48);
    reg(XYOFFSET, 0);
    reg(PRIM, 6);
    reg(RGBAQ, 0x80000000u);
    reg(XYZ2, 0);
    regs(2);
    reg(XYZ2, 1024u * 16 | 1024ull * 16 << 16);
    reg(FINISH, 0);
    close_direct();
    send(0);
    while (!(GS_CSR & 2)) {}
    REG64(0x12000000) = 1u << 1 | 1u << 2 | 1u << 5 | 0xFFu << 8;                       /* the second circuit alone */
    AddIntcHandler(INTC_VBLANK_S, on_blank, 0);
    EnableIntc(INTC_VBLANK_S);
    return 0;
}

#ifdef SCRIPT
void ps2_download(uint32_t page, uint32_t bw, uint32_t w, uint32_t y, uint32_t h, void *to);
void gfx_shot(void (*give)(const void *, uint32_t)) {           /* the picture last drawn, some rows at a time */
    static uint8_t part[W * 4 * 16] __attribute__((aligned(64)));
    while (g_pending || D1_CHCR & 0x100) {}
    for (uint32_t y = 0; y < H; y += 16) { ps2_download(0, 8, W, y, 16, part); give(part, sizeof part); }
}
#endif
