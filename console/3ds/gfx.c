/* The PSP's drawing on the 3DS's PICA200, by citro3d. The picture is made as fine as the graphics chip has time for: at
 * best twice as fine as the screen shows it, across its height and, where the screen can (wide mode), its width too; the
 * copy to the screen takes the mean. See `fineness`. */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include "gfx3ds.h"
#include "../ps2/english.h"
#include "shader_shbin.h"
#include <3ds.h>
#include <citro3d.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING (1536u * 1024u)
#define PAGES_AT (RT_DATA & ~0xFFFu)
#define TEXTURES 512
#define BINS 256

#if defined(SCRIPT) && !defined(HARDWARE)
#define ACROSS(w) ((w) / 15 * 16)       /* Azahar reads a picture back rightly only if its rows fit its pages. The screen is not right then */
#else
#define ACROSS(w) (w)
#endif
static C3D_RenderTarget *g_target;
static DVLB_s *g_code;
static shaderProgram_s g_program;
static int u_clip, u_uv, u_light, u_bone, u_skinned, u_eight;
static uint8_t *g_ring[2];
static uint32_t g_at;
static int g_which, g_drawing, g_drawn, g_wide;
static uint32_t g_w, g_h, g_fine;  /* the picture on its side: g_w is the screen's height, 240 or 480, and g_h its width, 400 or 800 */
static uint32_t g_frame = 1;
int gfx_aspect;
gfx_counts gfx_count;

/* ---- depth, on a New 3DS whose slider is up. Both eyes' pictures are halves of the one that is as wide as the screen can be,
 * and everything is drawn to both. The game's pages and notes have a flat camera and stay where the screen is; in its scenes the
 * figure stands a little behind that, and the rest where it is from there. */
static int g_new;                           /* a New 3DS */
static float g_depth;                       /* 0: one picture; else how far apart the two are at the most, of the screen's half */
static float g_here = 30, g_nearest;        /* how far away who is on the stage stands; the nearest part in this picture */
static float g_row[2][4];                   /* the matrix's row for each eye; only this one differs */
static int g_deep;                          /* it does at all, for what is drawn now */
static struct { int on; uint32_t x0, y0, x1, y1; } g_cut;
float gfx_slider = -1;                      /* a test: the slider's place */

/* What was made for the chip since it was last given something: the processor's cache still has it. To write back a piece takes
 * about 7 us for each KB, and all of the cache as long as some 80 KB. */
extern u32 __ctru_linear_heap, __ctru_linear_heap_size;
#define FRESH 24
static struct { uint32_t at, bytes; } g_fresh[FRESH];
static uint32_t g_fresh_n, g_fresh_bytes;
static void clean(uint32_t at, uint32_t bytes) {
    if (bytes > 80 << 10) { at = __ctru_linear_heap; bytes = __ctru_linear_heap_size; }
    if (R_FAILED(svcFlushProcessDataCache(CUR_PROCESS_HANDLE, at, bytes))) GSPGPU_FlushDataCache((void *)at, bytes);
}
static void fresh(const void *p, uint32_t bytes) {
    if (g_fresh_n < FRESH) { g_fresh[g_fresh_n].at = (uint32_t)p; g_fresh[g_fresh_n++].bytes = bytes; } else g_fresh_bytes = 1 << 20;
    g_fresh_bytes += bytes;
}
static void write_back(void) {
    if (g_fresh_bytes > 80 << 10) clean(0, ~0u);
    else for (uint32_t i = 0; i < g_fresh_n; i++) clean(g_fresh[i].at, g_fresh[i].bytes);
    g_fresh_n = g_fresh_bytes = 0;
}

/* The chip has 6 MB of its own. What it reads from there costs the processors nothing, while all else goes over the way that they
 * need too; so what is drawn with is kept there as far as there is room. The processors cannot write there; the chip copies it. */
static int in_vram(const void *p) { return (uintptr_t)p - OS_VRAM_VADDR < OS_VRAM_SIZE; }
static void let_go(void *p) { if (in_vram(p)) vramFree(p); else linearFree(p); }
static uint32_t g_most = 480;               /* the most that g_w is */

/* ---- textures: kept made ready by where they are, their palette and a look at what is there */
typedef struct tex { C3D_Tex t; uint32_t addr, kind, size, clut, sum, full, seen, bytes, there, epoch, since, made; struct tex *next; int used, language, swapped; } tex;      /* the language it is in; whether that made a difference */
static uint32_t g_epoch;             /* counts the times the game may have written anywhere */
/* What the game says it has written, in its order. Each page of 4 KB has the number of the last time it was among it, so
 * that whoever keeps something made of the game's memory sees at a glance that nothing was. */
#define WRITES 256
static struct { uint32_t from, to; int copied; } g_write[WRITES];
static uint32_t g_writes, g_page[(RT_END - PAGES_AT) >> 12];
static void write_down(uint32_t a, uint32_t s, int copied) {
    if (a < PAGES_AT || a >= RT_END) return;
    if (s > RT_END - a) s = RT_END - a;
    g_writes++;
    g_write[g_writes % WRITES].from = a;
    g_write[g_writes % WRITES].to = a + s;
    g_write[g_writes % WRITES].copied = copied;
    for (uint32_t p = (a - PAGES_AT) >> 12; p <= (a + s - 1 - PAGES_AT) >> 12; p++) g_page[p] = g_writes;
}
/* Since that time: 0 no, 1 something was copied to it that may be the same as before, 2 yes. */
static int written(uint32_t a, uint32_t s, uint32_t *since) {
    const uint32_t from = *since;
    if (from == g_writes || !s) return 0;
    *since = g_writes;
    if (s > RT_END - a) s = RT_END - a;
    uint32_t p = (a - PAGES_AT) >> 12;
    const uint32_t last = (a + s - 1 - PAGES_AT) >> 12;
    while (p <= last && g_page[p] <= from) p++;
    if (p > last) return 0;
    if (g_writes - from > WRITES) return 2;
    int is = 0;
    for (uint32_t i = from + 1; i <= g_writes; i++) if (g_write[i % WRITES].from < a + s && a < g_write[i % WRITES].to) { if (!g_write[i % WRITES].copied) return 2; is = 1; }
    return is;
}
static tex g_tex[TEXTURES];
static tex *g_bin[BINS];
static uint32_t g_tex_bytes;
static uint8_t g_morton[64];
static C3D_Tex g_white;

static uint32_t color32(uint32_t c, int f) {                   /* to the PICA's order: red on top, alpha below */
    uint32_t r, g, b, a;
    switch (f) {
    case 0: r = (c & 31) << 3; g = (c >> 5 & 63) << 2; b = (c >> 11 & 31) << 3; return (r | r >> 5) << 24 | (g | g >> 6) << 16 | (b | b >> 5) << 8 | 0xFF;
    case 1: r = (c & 31) << 3; g = (c >> 5 & 31) << 3; b = (c >> 10 & 31) << 3; a = c >> 15 & 1 ? 255 : 0; return (r | r >> 5) << 24 | (g | g >> 5) << 16 | (b | b >> 5) << 8 | a;
    case 2: r = c & 15; g = c >> 4 & 15; b = c >> 8 & 15; a = c >> 12 & 15; return r * 0x11000000u | g * 0x110000u | b * 0x1100u | a * 0x11u;
    default: return __builtin_bswap32(c);
    }
}
static uint32_t g_pal[256];
static void palette(void) {
    const int f = (int)(ge.reg[GE_CMODE] & 3);
    memcpy(ge.clut, rt_ptr(ge.clut_addr), ge.clut_bytes);
    for (uint32_t i = 0; i < 256; i++) {
        const uint32_t c = f == 3 ? ((const uint32_t *)ge.clut)[i] : ((const uint16_t *)ge.clut)[i];
        g_pal[i] = color32(c, f);
    }
}
static const uint8_t BITS[16] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };

/* One texel's worth of the PSP's picture, whose rows may be in blocks of 16 bytes by 8. */
static void convert(uint32_t *out, const uint8_t *in, uint32_t psm, uint32_t row, uint32_t w, uint32_t h, int swizzled) {
    const uint32_t mode = ge.reg[GE_CMODE], shift = mode >> 2 & 31, mask = mode >> 8 & 0xFF, start = (mode >> 16 & 31) << 4;
    const int plain = shift == 0 && mask == 0xFF && start == 0;
    if (psm >= 4 && psm <= 7) palette();
    for (uint32_t ty = 0; ty < h; ty += 8) for (uint32_t tx = 0; tx < w; tx += 8, out += 64) {
        for (uint32_t y = 0; y < 8; y++) {
            const uint32_t yy = ty + y, xb = tx * BITS[psm] / 8;
            const uint8_t *p = in + (swizzled ? (yy & ~7u) * row + (xb & ~15u) * 8 + (yy & 7) * 16 + (xb & 15) : yy * row + xb);
            /* the first texel in memory is the one at the top */
            const uint8_t *m = g_morton + y * 8;
            uint32_t v[8];
            if (psm == 5) for (int i = 0; i < 8; i++) v[i] = p[i];
            else if (psm == 4) for (int i = 0; i < 8; i++) v[i] = p[i >> 1] >> (i & 1) * 4 & 15;
            else if (psm < 3) for (int i = 0; i < 8; i++) v[i] = color32(((const uint16_t *)p)[i], (int)psm);
            else if (psm == 3) {
                const uint8_t *q = swizzled ? p + 128 - ((xb & 15) ? 8 : 0) : p + 16;
                for (int i = 0; i < 4; i++) { v[i] = __builtin_bswap32(((const uint32_t *)p)[i]); v[i + 4] = __builtin_bswap32(((const uint32_t *)q)[i]); }
            } else for (int i = 0; i < 8; i++) v[i] = psm == 6 ? ((const uint16_t *)p)[i] : 0;
            if (psm >= 4) {
                if (plain && psm != 6) for (int i = 0; i < 8; i++) out[m[i]] = g_pal[v[i]];
                else for (int i = 0; i < 8; i++) out[m[i]] = g_pal[((v[i] >> shift & mask) | start) & 255];
            } else for (int i = 0; i < 8; i++) out[m[i]] = v[i];
        }
    }
}

static void unlink_tex(tex *t) {
    tex **p = &g_bin[mix(t->addr, t->clut) % BINS];
    while (*p && *p != t) p = &(*p)->next;
    if (*p) *p = t->next;
}
static uint32_t g_forgotten;
static void forget(tex *t) { unlink_tex(t); t->used = 2; g_forgotten++; }
static void drop(tex *t) {
    if (t->used == 1) unlink_tex(t); else g_forgotten--;
    C3D_TexDelete(&t->t);
    g_tex_bytes -= t->bytes;
    t->used = 0;
}
static int make_room(void) {                    /* the one longest unseen goes; not one of these two frames */
    tex *old = NULL;
    for (int i = 0; i < TEXTURES; i++) if (g_tex[i].used == 1 && g_tex[i].seen + 1 < g_frame && (!old || g_tex[i].seen < old->seen)) old = &g_tex[i];
    if (old) drop(old);
    return old != NULL;
}

/* ---- the movie's pictures come ready made, one for each buffer the game has for them. The game copies the one it wants
 * from there to its texture; a mark in place of the first pixels goes with it and tells which that is. */
#define MARK 0x4D475631u
static C3D_Tex *g_quick;                    /* the texture of the draw before, if nothing can have changed it */
#define MOVIE 4
static struct { C3D_Tex t; uint32_t addr; int made; } g_movie[MOVIE];
void gfx_movie(uint32_t addr, const void *picture) {
    static int next;
    addr &= 0x0FFFFFF0;
    if (!picture) { for (int i = 0; i < MOVIE; i++) g_movie[i].addr = 0; return; }
    int k = -1;
    for (int i = 0; i < MOVIE; i++) if (g_movie[i].addr == addr) k = i;
    if (k < 0) { k = next; next = (next + 1) % MOVIE; }
    if (!g_movie[k].made && !(g_movie[k].made = C3D_TexInit(&g_movie[k].t, 512, 512, GPU_RGB565))) return;
#ifdef TRACE
    { char s[90]; snprintf(s, sizeof s, "movie to %08lX slot %d middle %08lX", (unsigned long)addr, k, (unsigned long)((const uint32_t *)picture)[136 * 480 / 2 + 120]); plat_log(s); }
#endif
    g_movie[k].addr = addr;
    ((uint32_t *)rt_ptr(addr))[0] = MARK;
    ((uint32_t *)rt_ptr(addr))[1] = (uint32_t)k;
    for (int y = 0; y < 272 / 8; y++) memcpy((uint8_t *)g_movie[k].t.data + y * 512 * 16, (const uint8_t *)picture + y * 480 * 16, 480 * 16);
    clean((uint32_t)g_movie[k].t.data, 272 * 512 * 2);
}

/* A palette's sum, made once a picture and when it was written to. */
#define PALETTES 64
static struct { uint32_t addr, kind, bytes, seen, sum, since; } g_palette[PALETTES];
static uint32_t palette_sum(uint32_t psm) {
    const uint32_t kind = ge.reg[GE_CMODE], most = psm == 4 && !(kind >> 16 & 31) ? (kind & 3) == 3 ? 64 : 32 : 1024, bytes = ge.clut_bytes < most ? ge.clut_bytes : most, addr = ge.clut_addr;
    const uint32_t k = mix(addr >> 4, kind + bytes) % PALETTES;
    if (g_palette[k].addr == addr && g_palette[k].kind == kind && g_palette[k].bytes == bytes && g_palette[k].seen == g_frame && !written(addr, bytes, &g_palette[k].since)) return g_palette[k].sum;
    const uint32_t *p = rt_ptr(addr);
    uint32_t sum = kind + 1;
    for (uint32_t i = 0; i < bytes / 4; i += 4) sum = (((sum ^ p[i]) * 0x9E3779B1u ^ p[i + 1]) * 0x85EBCA77u ^ p[i + 2]) * 0xC2B2AE3Du ^ p[i + 3] ^ sum >> 15;
    sum = mix(sum, bytes);
    g_palette[k].addr = addr; g_palette[k].kind = kind; g_palette[k].bytes = bytes; g_palette[k].seen = g_frame; g_palette[k].sum = sum;
    g_palette[k].since = g_writes;
    return sum;
}

static C3D_Tex *texture(void) {
    const uint32_t *r = ge.reg, psm = r[GE_TPSM] & 15, w = 1u << (r[GE_TSIZE0] & 15), h = 1u << (r[GE_TSIZE0] >> 8 & 15);
    const uint32_t addr = (r[GE_TBP0] & 0xFFFFF0) | (r[GE_TBW0] << 8 & 0x0F000000), wide = r[GE_TBW0] & 0x7FF;
#ifdef TRACE
    if (psm > 7 || w > 1024 || h > 1024 || !wide || !psp_mem_ptr(addr, 16)) { static uint32_t was; char s[100]; if (was != addr) { was = addr; snprintf(s, sizeof s, "no texture: psm %lu %lux%lu row %lu at %08lX mode %lX", (unsigned long)psm, (unsigned long)w, (unsigned long)h, (unsigned long)wide, (unsigned long)addr, (unsigned long)r[GE_TMODE]); plat_log(s); } }
#endif
    if (psm > 7 || w > 1024 || h > 1024 || !wide) return &g_white;
    const uint32_t row = wide * BITS[psm] / 8 < 16 ? 16 : wide * BITS[psm] / 8, bytes = row * h, pal = psm >= 4;      /* the PSP's rows are that long at least */
    if (!psp_mem_ptr(addr, 16)) return &g_white;
    const uint32_t *mark = rt_ptr(addr);
    if (psm == 3 && mark[0] == MARK && mark[1] < MOVIE && g_movie[mark[1]].addr) return &g_movie[mark[1]].t;
    const uint32_t clut = pal && ge.clut_bytes ? palette_sum(psm) : 0, kind = psm | (r[GE_TMODE] & 1) << 4 | row << 8, size = w | h << 16;
    tex **bin = &g_bin[mix(addr, clut) % BINS], *t;
    for (t = *bin; t; t = t->next) if (t->addr == addr && t->clut == clut && t->kind == kind && t->size == size) break;
    if (t) {
        const int is = written(addr, bytes, &t->since);
        if (is == 2 || (is && t->seen == g_frame)) t->there = 0;
        else if (is) t->epoch = ~0u;            /* it gets the better look, which most often finds nothing new */
    }
    uint32_t sum = t ? t->sum : 0, full = 0;
    int other = 0;
    if (!t || t->seen != g_frame || !t->there) {
        const uint32_t there = bytes > RT_END - addr ? RT_END - addr : bytes;
        const uint32_t s = look(rt_ptr(addr), there, 12);       /* the game says what it writes; this is for what it forgets */
        if (!t || t->epoch != g_epoch || !t->there || s != t->sum) {    /* it may be another: a better look */
            sum = look(rt_ptr(addr), there, 1024);
            if (t && t->there && t->full == sum && s == t->sum) { t->epoch = g_epoch; sum = s; }
            else { full = sum; sum = s; other = 1; }
        } else sum = s;
    }
    if (t && !other && t->language != rt_english) {     /* the other language has another picture, perhaps */
        void *const english = rt_english ? english_picture(rt_ptr(addr), bytes) : NULL;
        t->language = rt_english;
        if (english || t->swapped) { other = 1; full = t->full; }
        free(english);
    }
    if (t && !other) { t->seen = g_frame; return &t->t; }
    if (!t || t->seen == g_frame || t->seen + 1 == g_frame || in_vram(t->t.data)) {     /* a new one; one in use cannot be written to */
        if (t) forget(t);                                       /* it goes when the chip is done with it */
        for (;;) {
            t = NULL;
            for (int i = 0; i < TEXTURES && !t; i++) if (!g_tex[i].used) t = &g_tex[i];
            const uint32_t big = w < 8 || h < 8 ? 64 : w * h;
            if (t && C3D_TexInit(&t->t, (u16)(w < 8 ? 8 : w), (u16)(h < 8 ? 8 : h), GPU_RGBA8)) { t->bytes = big * 4; break; }
            if (!make_room()) return &g_white;
        }
        t->used = 1;
        t->addr = addr;
        t->clut = clut;
        t->kind = kind;
        t->size = size;
        t->next = *bin;
        *bin = t;
        g_tex_bytes += t->bytes;
    }
    t->sum = sum;
    t->full = full;
    t->there = bytes;
    t->since = g_writes;
    t->epoch = g_epoch;
    t->seen = g_frame;
    uint8_t *const english = english_picture(rt_ptr(addr), bytes);
    t->language = rt_english;
    t->swapped = english != NULL;
    convert(t->t.data, english ? english : rt_ptr(addr), psm, row, w < 8 ? 8 : w, h < 8 ? 8 : h, (int)(r[GE_TMODE] & 1));
    fresh(t->t.data, t->bytes);
    t->made = g_frame;
    free(english);
#ifdef TRACE
    { char s[200]; snprintf(s, sizeof s, "texture %08lX psm %lu %lux%lu row %lu mode %lX cmode %lX clut %08lX %08lX.. first %08lX func %lX sum %08lX", (unsigned long)addr, (unsigned long)psm, (unsigned long)w, (unsigned long)h, (unsigned long)wide, (unsigned long)r[GE_TMODE],
        (unsigned long)r[GE_CMODE], (unsigned long)((const uint32_t *)ge.clut)[0], (unsigned long)((const uint32_t *)ge.clut)[1], (unsigned long)*(const uint32_t *)rt_ptr(addr), (unsigned long)r[GE_TFUNC], (unsigned long)sum); plat_log(s); }
#endif
    gfx_count.converted++;
    return &t->t;
}

/* ---- the state */
static GPU_BLENDFACTOR factor(uint32_t f, int dst, uint32_t fix) {
    switch (f) {
    case 0: return dst ? GPU_SRC_COLOR : GPU_DST_COLOR;
    case 1: return dst ? GPU_ONE_MINUS_SRC_COLOR : GPU_ONE_MINUS_DST_COLOR;
    case 2: case 6: return GPU_SRC_ALPHA;
    case 3: case 7: return GPU_ONE_MINUS_SRC_ALPHA;
    case 4: case 8: return GPU_DST_ALPHA;
    case 5: case 9: return GPU_ONE_MINUS_DST_ALPHA;
    default: return fix == 0xFFFFFF ? GPU_ONE : fix == 0 ? GPU_ZERO : GPU_CONSTANT_COLOR;
    }
}
static void state(int clear) {
    const uint32_t *r = ge.reg;
    if (clear) {
        const uint32_t c = r[GE_CLEAR];
        const GPU_WRITEMASK m = (c & 0x100 ? GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE : 0) | (c & 0x200 ? GPU_WRITE_ALPHA : 0) | (c & 0x400 ? GPU_WRITE_DEPTH : 0);
        C3D_DepthTest(true, GPU_ALWAYS, m);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        return;
    }
    const uint32_t zt = r[GE_ZTE] & 1, at = r[GE_ATE] & 1 ? r[GE_ATST] : 1;
    GPU_WRITEMASK m = zt && !(r[GE_ZMSK] & 1) ? GPU_WRITE_DEPTH : 0;
    if ((r[GE_PMSKC] & 0xFF) != 0xFF) m |= GPU_WRITE_RED;
    if ((r[GE_PMSKC] >> 8 & 0xFF) != 0xFF) m |= GPU_WRITE_GREEN;
    if ((r[GE_PMSKC] >> 16 & 0xFF) != 0xFF) m |= GPU_WRITE_BLUE;
    C3D_DepthTest(true, zt ? (GPU_TESTFUNC)(r[GE_ZTST] & 7) : GPU_ALWAYS, m);
    C3D_AlphaTest((at & 7) != 1, (GPU_TESTFUNC)(at & 7), (int)(at >> 8 & 0xFF));
    if (r[GE_ABE] & 1) {
        const uint32_t a = r[GE_ALPHA], op = a >> 8 & 7;
        static const GPU_BLENDEQUATION OP[8] = { GPU_BLEND_ADD, GPU_BLEND_SUBTRACT, GPU_BLEND_REVERSE_SUBTRACT, GPU_BLEND_MIN, GPU_BLEND_MAX, GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_BLEND_ADD };
        GPU_BLENDFACTOR s = factor(a & 15, 0, r[GE_SFIX]), d = factor(a >> 4 & 15, 1, r[GE_DFIX]);
        uint32_t fix = s == GPU_CONSTANT_COLOR ? r[GE_SFIX] : r[GE_DFIX];
        if (s == GPU_CONSTANT_COLOR && d == GPU_CONSTANT_COLOR && r[GE_SFIX] != r[GE_DFIX]) d = GPU_ONE_MINUS_CONSTANT_COLOR;
        C3D_BlendingColor(fix | 0xFF000000u);
        C3D_AlphaBlend(OP[op], GPU_BLEND_ADD, s, d, GPU_ONE, GPU_ZERO);
    } else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
}

static void combine(int textured) {
    const uint32_t f = ge.reg[GE_TFUNC], kind = f & 7, alpha = f >> 8 & 1;
    C3D_TexEnv *e = C3D_GetTexEnv(0);
    C3D_TexEnvInit(e);
    if (!textured) { C3D_TexEnvSrc(e, C3D_Both, GPU_PRIMARY_COLOR, 0, 0); C3D_TexEnvFunc(e, C3D_Both, GPU_REPLACE); return; }
    C3D_TexEnvSrc(e, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
    if (f >> 16 & 1) C3D_TexEnvScale(e, C3D_RGB, GPU_TEVSCALE_2);
    if (alpha) C3D_TexEnvFunc(e, C3D_Alpha, kind == 3 ? GPU_REPLACE : GPU_MODULATE);
    else { C3D_TexEnvSrc(e, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0); C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE); }
    switch (kind) {
    case 0: C3D_TexEnvFunc(e, C3D_RGB, GPU_MODULATE); break;
    case 1: if (alpha) { C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA); C3D_TexEnvFunc(e, C3D_RGB, GPU_INTERPOLATE); }
            else C3D_TexEnvFunc(e, C3D_RGB, GPU_REPLACE);
            break;
    case 2: C3D_TexEnvSrc(e, C3D_RGB, GPU_CONSTANT, GPU_PRIMARY_COLOR, GPU_TEXTURE0); C3D_TexEnvColor(e, ge.reg[GE_TEC]); C3D_TexEnvFunc(e, C3D_RGB, GPU_INTERPOLATE); break;
    case 3: C3D_TexEnvFunc(e, C3D_RGB, GPU_REPLACE); break;
    default: C3D_TexEnvFunc(e, C3D_RGB, GPU_ADD); break;
    }
}

/* Rows of the matrix from the PSP's clip space or, for vertices that are on the screen already, from its pixels. The
 * 3DS's screen stands on its side, and its depth runs from 0 to -1. */
enum { P_SPACE, P_FLAT, P_QUADS };          /* the game's world; the screen's pixels; the world is done already */
static void place(int through) {
    const uint32_t *r = ge.reg;
    float m[4][4];
    if (through == P_FLAT) {
        const float s = 1.0f / 65535.0f;
        const float t[4][4] = { { 0, -2.0f / 272, 0, 1 }, { -2.0f / 480, 0, 0, 1 }, { 0, 0, -s, 0 }, { 0, 0, 0, 1 } };
        memcpy(m, t, sizeof m);
    } else {
        float a[16], b[16];
        const float *w = ge.world, *v = ge.view, *p = ge.proj;
        if (through == P_QUADS) memcpy(a, v, 12 * sizeof *a);
        else for (int c = 0; c < 4; c++) for (int i = 0; i < 3; i++) a[c * 3 + i] = v[i] * w[c * 3] + v[3 + i] * w[c * 3 + 1] + v[6 + i] * w[c * 3 + 2] + (c == 3 ? v[9 + i] : 0);
        for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) b[c * 4 + i] = p[i] * a[c * 3] + p[4 + i] * a[c * 3 + 1] + p[8 + i] * a[c * 3 + 2] + (c == 3 ? p[12 + i] : 0);
        const float xs = ge_float(GE_XSCALE) / 240, xc = (ge_float(GE_XPOS) - (float)r[GE_OFFSETX] / 16) / 240 - 1;
        const float ys = -ge_float(GE_YSCALE) / 136, yc = 1 - (ge_float(GE_YPOS) - (float)r[GE_OFFSETY] / 16) / 136;
        const float zs = ge_float(GE_ZSCALE) / 65535, zc = ge_float(GE_ZPOS) / 65535;
        for (int c = 0; c < 4; c++) {
            const float *q = b + c * 4;
            m[0][c] = q[1] * ys + q[3] * yc;
            m[1][c] = -(q[0] * xs + q[3] * xc);
            m[2][c] = -(q[2] * zs + q[3] * zc);
            m[3][c] = q[3];
        }
    }
    g_deep = g_depth > 0 && through != P_FLAT && ge.proj[11] != 0;
    if (g_deep) {
        const float here = g_here * .9f;
        for (int e = 0; e < 2; e++) {
            const float far = (e ? 1 : -1) * g_depth;
            for (int c = 0; c < 4; c++) g_row[e][c] = m[1][c] - far * m[3][c];
            g_row[e][3] += far * here;
        }
    }
    C3D_FVec *u = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, u_clip, 4);
    for (int i = 0; i < 4; i++) u[i] = FVec4_New(m[i][0], m[i][1], m[i][2], m[i][3]);
}

/* What follows is for this eye. */
static void eye(int e) {
    const uint32_t up = e ? 0 : 400;
    C3D_SetViewport(6 * g_w / 240, up, 227 * g_w / 240, 400);
    if (g_cut.on) C3D_SetScissor(GPU_SCISSOR_NORMAL, g_cut.x0, up + g_cut.y0, g_cut.x1, up + g_cut.y1);
    if (g_deep) { C3D_FVec *u = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, u_clip + 1, 1); *u = FVec4_New(g_row[e][0], g_row[e][1], g_row[e][2], g_row[e][3]); }
}
#define DRAW(call) do { if (g_depth > 0) { eye(0); call; eye(1); } call; } while (0)

/* How far this part of the figure is from the camera, by its first vertex and the bone that moves that the most. */
static void how_far(const void *vertices, const ge_layout *l, uint32_t vt, uint32_t weights) {
    if ((vt >> 9 & 3) != 1 || (vt >> 7 & 3) != 3 || ge.proj[11] == 0) return;
    const uint8_t *w = (const uint8_t *)vertices + l->weight;
    float a[3], b[3];
    uint32_t most = 0;
    memcpy(a, (const uint8_t *)vertices + l->pos, sizeof a);
    for (uint32_t i = 1; i < weights; i++) if (w[i] > w[most]) most = i;
    const float *m = ge.bone + most * 12;
    for (int k = 0; k < 2; k++, m = ge.world) {
        for (int i = 0; i < 3; i++) b[i] = m[i] * a[0] + m[3 + i] * a[1] + m[6 + i] * a[2] + m[9 + i];
        memcpy(a, b, sizeof a);
    }
    const float far = -(ge.view[2] * a[0] + ge.view[5] * a[1] + ge.view[8] * a[2] + ge.view[11]);
    if (far > 2 && (g_nearest == 0 || far < g_nearest)) g_nearest = far;
}

/* ---- the vertices */
static void *room(uint32_t bytes) {
    bytes = (bytes + 15) & ~15u;
    if (g_at + bytes > RING) { gfx_count.dropped++; return NULL; }
    void *p = g_ring[g_which] + g_at;
    g_at += bytes;
    return p;
}
typedef struct { float x, y, z, u, v; uint32_t c; } flat;

static uint32_t material(void) { return (ge.reg[GE_AMC] & 0xFFFFFF) | ge.reg[GE_AMA] << 24; }
static uint32_t rgba(uint32_t c, int f) { return f == 3 ? c : __builtin_bswap32(color32(c, f)); }
static void read_flat(flat *o, const uint8_t *p, const ge_layout *l, uint32_t vt, int through) {
    const uint32_t tc = vt & 3, cc = vt >> 2 & 7, pc = vt >> 7 & 3;
    const float ts = through ? 1.0f : tc == 1 ? 1.0f / 128 : 1.0f / 32768, ps = through ? 1.0f : pc == 1 ? 1.0f / 128 : 1.0f / 32768;
    const uint8_t *t = p + l->tex, *q = p + l->pos;
    if (tc == 3) { o->u = ((const float *)t)[0]; o->v = ((const float *)t)[1]; }
    else if (tc == 2) { o->u = ((const uint16_t *)t)[0] * ts; o->v = ((const uint16_t *)t)[1] * ts; }
    else if (tc == 1) { o->u = t[0] * ts; o->v = t[1] * ts; }
    else o->u = o->v = 0;
    o->c = cc == 7 ? *(const uint32_t *)(p + l->color) : cc >= 4 ? rgba(*(const uint16_t *)(p + l->color), (int)cc - 4) : material();
    if (pc == 3) { o->x = ((const float *)q)[0]; o->y = ((const float *)q)[1]; o->z = ((const float *)q)[2]; }
    else if (pc == 2) { o->x = ((const int16_t *)q)[0] * ps; o->y = ((const int16_t *)q)[1] * ps; o->z = through ? ((const uint16_t *)q)[2] : ((const int16_t *)q)[2] * ps; }
    else { o->x = ((const int8_t *)q)[0] * ps; o->y = ((const int8_t *)q)[1] * ps; o->z = through ? q[2] : ((const int8_t *)q)[2] * ps; }
}

/* ---- vertices that stay as they are, as those of the figures do (their bones move them): kept where the chip can read them */
#define MESHES 1024
#define MESH_ROOM (8u * 1024 * 1024)
typedef struct { uint32_t addr, bytes, sum, full, seen, epoch, most, since; uint16_t same; uint8_t stale; void *at; } mesh;      /* most: of indices, the greatest */
static mesh g_mesh[MESHES];
static uint32_t g_mesh_bytes;
static struct { void *p; uint32_t frame; } g_free[256];
static uint32_t g_free_at;
static void mesh_drop(mesh *m) {            /* the chip may be reading it still */
    if (!m->at) return;
    if (g_free[g_free_at % 256].p) let_go(g_free[g_free_at % 256].p);
    g_free[g_free_at % 256].p = m->at;
    g_free[g_free_at++ % 256].frame = g_frame;
    g_mesh_bytes -= m->bytes;
    m->at = NULL;
}
static uint32_t greatest(const void *x, uint32_t count, int wide) {
    uint32_t m = 0;
    if (wide) { const uint16_t *p = x; for (uint32_t i = 0; i < count; i++) if (p[i] > m) m = p[i]; }
    else { const uint8_t *p = x; for (uint32_t i = 0; i < count; i++) if (p[i] > m) m = p[i]; }
    return m;
}
/* `index`: the bytes of each if they are indices, whose greatest it finds too. NULL if they are not kept; `found` even so. */
static const void *mesh_of(uint32_t addr, uint32_t bytes, uint32_t index, uint32_t *most) {
    if (bytes < 256) { if (index) *most = greatest(rt_ptr(addr), bytes / index, index == 2); return NULL; }
    const uint32_t h = mix(addr, bytes);
    mesh *m = NULL, *old = NULL;
    for (uint32_t i = 0; i < 8; i++) {
        mesh *k = &g_mesh[(h + i) % MESHES];
        if (k->addr == addr && k->bytes == bytes) { m = k; break; }
        if (!old || k->seen < old->seen) old = k;
    }
    if (!m) {
        if (old->bytes && old->seen + 1 >= g_frame) { if (index) *most = greatest(rt_ptr(addr), bytes / index, index == 2); return NULL; }
        mesh_drop(old);
        *old = (mesh){ .addr = addr, .bytes = bytes, .stale = 1, .since = g_writes };
        m = old;
    } else if (written(addr, bytes, &m->since)) m->stale = 1;
    if (m->seen == g_frame && !m->stale) { if (index) *most = m->most; return m->at; }
    m->seen = g_frame;
    const uint32_t s = look(rt_ptr(addr), bytes, 8);
    if (m->stale || s != m->sum || m->epoch != g_epoch) {
        const uint32_t full = look(rt_ptr(addr), bytes, 256);
        if (m->stale || s != m->sum || full != m->full) { mesh_drop(m); m->same = 0; if (index) m->most = greatest(rt_ptr(addr), bytes / index, index == 2); }
        m->full = full;
        m->sum = s;
        m->epoch = g_epoch;
        m->stale = 0;
    }
    if (index) *most = m->most;
    if (m->at) return m->at;
    if (++m->same < 3 || g_mesh_bytes + bytes > MESH_ROOM || !(m->at = linearAlloc(bytes))) return NULL;
    memcpy(m->at, rt_ptr(addr), bytes);
    fresh(m->at, bytes);
    g_mesh_bytes += bytes;
    return m->at;
}
static void later(void *p) {                /* the chip may be reading it still */
    if (g_free[g_free_at % 256].p) let_go(g_free[g_free_at % 256].p);
    g_free[g_free_at % 256].p = p;
    g_free[g_free_at++ % 256].frame = g_frame;
}
/* Before a picture: what the chip was told to copy with the one before the last is in its memory now, and a few more follow. Only what is drawn with and has stayed the same for a while; what is not leaves if there is no room. */
#define MOVES 6
static struct { tex *t; mesh *m; void *from, *to; } g_moving[2][MOVES], *g_move;       /* for each of the two pictures in work */
static int g_moves, g_moves_of[2];
static void *place_for(uint32_t bytes, uint32_t *left) {
    if (!*left || g_moves == MOVES) return NULL;
    void *p = vramAlloc(bytes);
    if (!p) *left = 0;
    return p;
}
static void move_in(void) {
    static uint32_t part;
    static int full;
    g_move = g_moving[g_which];
    g_moves = g_moves_of[g_which];
    for (int i = 0; i < g_moves; i++) {
        tex *t = g_move[i].t;
        mesh *m = g_move[i].m;
        if (t && t->used == 1 && t->t.data == g_move[i].from && t->made + 6 < g_frame) { later(t->t.data); t->t.data = g_move[i].to; }
        else if (m && m->at == g_move[i].from) { later(m->at); m->at = g_move[i].to; }
        else vramFree(g_move[i].to);
    }
    g_moves = 0;
    uint32_t left = 1;
    part = (part + 1) % 8;
    for (uint32_t i = part; i < TEXTURES; i += 8) {
        tex *t = &g_tex[i];
        if (t->used != 1) continue;
        if (in_vram(t->t.data)) { if (full && t->seen + 60 < g_frame) drop(t); continue; }
        if (t->seen + 2 < g_frame || t->made + 10 > g_frame) continue;
        void *to = place_for(t->bytes, &left);
        if (to) { g_move[g_moves].t = t; g_move[g_moves].m = NULL; g_move[g_moves].from = t->t.data; g_move[g_moves++].to = to; GX_RequestDma(t->t.data, to, t->bytes); }
    }
    for (uint32_t i = part; i < MESHES; i += 8) {
        mesh *m = &g_mesh[i];
        if (!m->at) continue;
        if (in_vram(m->at)) { if (full && m->seen + 60 < g_frame) mesh_drop(m); continue; }
        if (m->seen + 2 < g_frame) continue;
        void *to = place_for((m->bytes + 15) & ~15u, &left);
        if (to) { g_move[g_moves].t = NULL; g_move[g_moves].m = m; g_move[g_moves].from = m->at; g_move[g_moves++].to = to; GX_RequestDma(m->at, to, (m->bytes + 15) & ~15u); }
    }
    if (!left) full = 1; else if (g_frame % 64 == 0) full = 0;
    g_moves_of[g_which] = g_moves;
}
static void tidy(void) {                    /* after a picture */
    for (int i = 0; i < 256; i++) if (g_free[i].p && g_free[i].frame + 2 < g_frame) { let_go(g_free[i].p); g_free[i].p = NULL; }
    if (g_forgotten) for (int i = 0; i < TEXTURES; i++) if (g_tex[i].used == 2 && g_tex[i].seen + 2 < g_frame) drop(&g_tex[i]);
    mesh *m = &g_mesh[g_frame % MESHES];
    if (m->at && m->seen + 300 < g_frame) mesh_drop(m);
}

/* ---- the screen. Three pictures: one is shown, one may wait for the next refresh, and one is always free to draw to. */
#define SCREENS 3
static uint8_t *g_screen[SCREENS];
static uint32_t g_screen_mode[SCREENS];
#define TWO_EYES (1u << 5)
static volatile int g_shown = 0, g_next = -1, g_made = -1;     /* made: the one the chip is copying to */
static volatile uint32_t g_vblanks;
static LightEvent g_refresh;
static void on_vblank(void *none) {
    (void)none;
    if (g_next >= 0 && !gspIsPresentPending(GFX_TOP)) { g_shown = g_next; g_next = -1; }
    g_vblanks++;
    LightEvent_Signal(&g_refresh);
}
static void present(void) {                 /* what the chip has copied, at the next refresh */
    static unsigned swap;
    const int k = g_made;
    if (g_next >= 0 && !gspIsPresentPending(GFX_TOP)) g_shown = g_next;     /* the refresh was a moment ago, and on_vblank is yet to hear of it */
    gspPresentBuffer(GFX_TOP, swap ^= 1, g_screen[k], g_screen[k] + (g_screen_mode[k] & TWO_EYES ? 240 * 3 * 400 : 0), 240 * 3, g_screen_mode[k]);
    g_next = k;
    g_made = -1;
}
static void hear(void) {                    /* now and again: citro3d takes them back when the console wakes up */
    gspSetEventCallback(GSPGPU_EVENT_VBlank0, on_vblank, NULL, false);
}
uint32_t plat_vblanks(void) { return g_vblanks; }
void gfx_rest(int64_t ns) { LightEvent_WaitTimeout(&g_refresh, ns); }
void gfx_wake(void) { LightEvent_Signal(&g_refresh); }
static int screen_init(void) {
    LightEvent_Init(&g_refresh, RESET_ONESHOT);
    for (int i = 0; i < SCREENS; i++) {     /* video memory, to keep out of the processor's way */
        if (!(g_screen[i] = vramAlloc(ACROSS(240) * 3 * (g_wide ? 800 : 400))) && !(g_screen[i] = linearAlloc(ACROSS(240) * 3 * (g_wide ? 800 : 400)))) return -1;
    }
    hear();
    return 0;
}
/* Two pictures are in work: while the chip draws one, the next is put together. citro3d has room for one alone, and would wait for the
 * chip before each; so what the chip has to do is kept here, a queue and a room for commands for each of the two. */
extern bool C3Di_SplitFrame(u32 **at, u32 *words);
#define COMMANDS (C3D_DEFAULT_CMDBUF_SIZE * 2)
enum { FREE, WAITS, DRAWN };
static struct { gxCmdQueue_s q; gxCmdEntry_s entry[32]; u32 *commands; volatile int state; uint32_t mode, last; } g_job[2];
static LightLock g_go_lock = 1;
static LightEvent g_one_done;
static volatile uint64_t g_since;
static float g_chip_ms;
static void go(int i) {                     /* the chip starts with it, if it waits and the other is done. With the lock */
    if (g_job[i].state == WAITS && g_job[!i].state != DRAWN) {
        int k = 0;
        while (k == g_shown || k == g_next) k++;
        g_screen_mode[k] = g_job[i].mode | (in_vram(g_screen[k]) ? 3u << 8 : 1u << 8);
        g_job[i].entry[g_job[i].last].data[2] = (u32)g_screen[k];
        g_made = k;
        g_job[i].state = DRAWN;
        g_since = svcGetSystemTick();
        gxCmdQueueRun(&g_job[i].q);
    }
}
static void on_done(gxCmdQueue_s *q) {
    const int i = q == &g_job[1].q;
    LightLock_Lock(&g_go_lock);
    g_chip_ms = (float)(svcGetSystemTick() - g_since) / (float)CPU_TICKS_PER_MSEC;
    present();
    g_job[i].state = FREE;
    go(!i);
    LightLock_Unlock(&g_go_lock);
    LightEvent_Signal(&g_one_done);
}
static void all_done(void) { while (g_job[0].state != FREE || g_job[1].state != FREE) LightEvent_WaitTimeout(&g_one_done, 1000000); }
static aptHookCookie g_cookie;
static void on_apt(APT_HookType what, void *none) { (void)none; if (what == APTHOOK_ONSUSPEND) all_done(); }
static int jobs_init(void) {
    LightEvent_Init(&g_one_done, RESET_ONESHOT);
    for (int i = 0; i < 2; i++) {
        if (!(g_job[i].commands = linearAlloc(COMMANDS))) return -1;
        g_job[i].q.entries = g_job[i].entry;
        g_job[i].q.maxEntries = 32;
        gxCmdQueueSetCallback(&g_job[i].q, on_done, NULL);
    }
    aptHook(&g_cookie, on_apt, NULL);
    return 0;
}
static void so_far(void) {                  /* the commands since the last time, to the queue */
    u32 *at, words;
    if (!C3Di_SplitFrame(&at, &words)) return;
    fresh(at, words * 4);
    GX_ProcessCommandList(at, words * 4, 0);
}
static void show(void) {                    /* what is drawn, to a free picture, which is then shown */
    so_far();
    GPUCMD_SetBuffer(NULL, 0, 0);
    fresh(g_ring[g_which], g_at);
    write_back();
    hear();
    g_job[g_which].mode = GSP_BGR8_OES | (g_depth > 0 ? TWO_EYES : g_h == 800 ? 0 : 1u << 6);
    g_job[g_which].last = g_job[g_which].q.numEntries;      /* where to: `go` knows */
    GX_DisplayTransfer(g_target->frameBuf.colorBuf, GX_BUFFER_DIM(g_target->frameBuf.width, g_h), (u32 *)g_screen[0], GX_BUFFER_DIM(ACROSS(g_w), g_h),
        GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
        GX_TRANSFER_SCALING(g_w == 480 ? GX_TRANSFER_SCALE_X : GX_TRANSFER_SCALE_NO));
    GX_BindQueue(NULL);
    LightLock_Lock(&g_go_lock);
    g_job[g_which].state = WAITS;
    go(g_which);
    LightLock_Unlock(&g_go_lock);
}

/* How fine the picture is: 0 as the screen without its wide mode, 1 in wide mode, 2 and twice as high as that. The chip's
 * time for the pictures before tells what there is time for. Finer again only after a while, and longer each time. */
int gfx_fixed = -1;                         /* a test: always this one */
static void set_fine(uint32_t f) {
    g_fine = f;
    g_w = f == 2 ? 480 : 240;
    g_h = (f && g_wide) || g_depth > 0 ? 800 : 400;
}
int gfx_fineness(void) { return (int)g_fine; }
float gfx_chip_ms(void) { return g_chip_ms; }
static void fineness(void) {
    static uint32_t slow, fast, patience = 300;
    static float mean;                      /* one slow picture among many says nothing */
    const float ms = g_chip_ms;
    mean += (ms - mean) / 32;
    if (gfx_fixed >= 0) { set_fine(gfx_fixed > 1 && g_most < 480 ? 1 : (uint32_t)gfx_fixed); return; }
    if (g_new) {                            /* its processors do not suffer from a busy chip, and with two pictures in work a slow one is made up for */
        if (mean > 14.5f) { fast = 0; if (g_fine && ++slow >= 16) { slow = 0; mean = 12; set_fine(g_fine - 1); if (patience < 1200) patience *= 2; } }
        else {
            slow = 0;
            if (mean < 11.5f && g_fine < 2) { if (++fast >= patience) { fast = 0; set_fine(g_fine + 1); } } else fast = 0;
        }
        return;
    }
    if (ms > 13.5f) { fast = 0; if (g_fine && ++slow >= 4) { slow = 0; set_fine(g_fine - 1); if (patience < 7200) patience *= 2; } }
    else {
        slow = 0;
        if (ms * 2.1f < 12.0f && !g_fine) { if (++fast >= patience) { fast = 0; set_fine(g_fine + 1); } }
        else fast = 0;
    }
}

static uint32_t g_layout = ~0u;
static C3D_Tex *g_bound;                    /* what the chip was told last */
static uint32_t g_filter, g_flags;
static int g_place;
/* Quads in space, each with a place of its own, are most of what the game draws. Their corners are moved here, and those
 * that follow each other with the same texture and state are drawn at once. */
static flat *g_quads;
static uint32_t g_quads_n;
static void begin(void) {
    if (g_drawing) return;
    int zone = rt_zone(Z_BEGIN);
    g_which ^= 1;
    while (g_job[g_which].state != FREE) {  /* the chip is behind by two pictures */
        if (ge_helped) LightEvent_WaitTimeout(&g_one_done, 2000000);
        else if (rt_may_wait()) psp_threadman_sleep_us(300);        /* the game's other threads go on */
        else svcSleepThread(100000);
    }
    LightLock_Lock(&g_go_lock);             /* libctru starts what is added to the queue it ran last: the other has to be that one by now */
    LightLock_Unlock(&g_go_lock);
    rt_zone(zone);
    gxCmdQueueClear(&g_job[g_which].q);
    GX_BindQueue(&g_job[g_which].q);
    GPUCMD_SetBuffer(g_job[g_which].commands, COMMANDS / 4, 0);
    move_in();
    g_at = 0;
    g_drawing = 1;
    g_drawn = 0;
    const float slider = gfx_slider >= 0 ? gfx_slider : osGet3DSliderState();
    g_depth = g_new && g_wide && slider > .02f ? slider * .03f : 0;
    if (g_nearest > 0) {                    /* it glides there, unless the camera is another now */
        const float k = g_nearest / g_here;
        g_here += (g_nearest - g_here) * (k > 1.4f || k < .7f ? 1 : .1f);
        g_nearest = 0;
    }
    fineness();
    set_fine(g_fine);
    C3D_FrameBufAttrib(&g_target->frameBuf, (u16)ACROSS(g_w), (u16)g_h, false);
    C3D_SetFrameBuf(&g_target->frameBuf);
    /* the picture keeps its shape: 480x272 on 400x240, or centered 4:3 (320x240) */
    const u32 vw = g_depth > 0 ? 400 : g_h;
    if (gfx_aspect == 1) C3D_SetViewport(0, 40 * vw / 400, g_w, 320 * vw / 400);
    else C3D_SetViewport(6 * g_w / 240, 0, 227 * g_w / 240, vw);
    g_cut.on = 0;
    g_deep = 0;
    C3D_BindProgram(&g_program);
    C3D_CullFace(GPU_CULL_NONE);            /* citro3d leaves out what faces away, unless told: the title's flat pictures do */
    ge.dirty = D_ALL;
    g_layout = ~0u;
    g_bound = NULL;
    g_quick = NULL;
    g_flags = ~0u;
    g_place = -1;
    g_quads = NULL;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_light, 1.0f / 128, 0, 0, 0);
}
static void attributes(uint32_t key) {      /* 0: flat; else the parts of the PSP's own vertex, which are floats and bytes */
    if (key == g_layout) return;
    g_layout = key;
    C3D_AttrInfo *a = C3D_GetAttrInfo();
    AttrInfo_Init(a);
    if (key == 0) {
        AttrInfo_AddLoader(a, 0, GPU_FLOAT, 3);
        AttrInfo_AddLoader(a, 1, GPU_FLOAT, 2);
        AttrInfo_AddLoader(a, 2, GPU_UNSIGNED_BYTE, 4);
        AttrInfo_AddFixed(a, 3);
        AttrInfo_AddFixed(a, 4);
        return;
    }
    const uint32_t weights = key >> 9 & 3 ? (key >> 14 & 7) + 1 : 0;
    AttrInfo_AddLoader(a, 0, GPU_FLOAT, 3);
    if (key & 3) AttrInfo_AddLoader(a, 1, GPU_FLOAT, 2); else AttrInfo_AddFixed(a, 1);
    if (key >> 2 & 7) AttrInfo_AddLoader(a, 2, GPU_UNSIGNED_BYTE, 4); else AttrInfo_AddFixed(a, 2);
    if (weights) AttrInfo_AddLoader(a, 3, GPU_UNSIGNED_BYTE, weights > 4 ? 4 : (int)weights); else AttrInfo_AddFixed(a, 3);
    if (weights > 4) AttrInfo_AddLoader(a, 4, GPU_UNSIGNED_BYTE, (int)weights - 4); else AttrInfo_AddFixed(a, 4);
}

#define AT(i) ((const uint8_t *)vertices + (it == 0 ? (i) : it == 1 ? ((const uint8_t *)indices)[i] : ((const uint16_t *)indices)[i]) * l->size)
#define QUADS 128
static void add_quad(const void *vertices, const void *indices, const ge_layout *l, uint32_t vt) {
    const uint32_t it = vt >> 11 & 3;
    const float *w = ge.world, us = ge_float(GE_USCALE), vs = ge_float(GE_VSCALE), uo = ge_float(GE_UOFFSET), vo = ge_float(GE_VOFFSET);
    flat *o = g_quads + g_quads_n++ * 6, q[4];
    for (int i = 0; i < 4; i++) {
        flat f;
        read_flat(&f, AT(i), l, vt, 0);
        q[i].x = w[0] * f.x + w[3] * f.y + w[6] * f.z + w[9];
        q[i].y = w[1] * f.x + w[4] * f.y + w[7] * f.z + w[10];
        q[i].z = w[2] * f.x + w[5] * f.y + w[8] * f.z + w[11];
        q[i].u = f.u * us + uo;
        q[i].v = f.v * vs + vo;
        q[i].c = f.c;
    }
    o[0] = q[0]; o[1] = q[1]; o[2] = q[2];
    o[3] = q[2]; o[4] = q[1]; o[5] = q[3];
}
/* A piece of a page that has a picture once and not repeated. The PSP draws it pixel for pixel; here it is a little smaller, and
 * the chip would mix its first pixels with those from the picture's other side. So it ends at its edges: the two bits of GE_TWRAP. */
static uint32_t once(const void *vertices, const void *indices, const ge_layout *l, uint32_t vt, int through, uint32_t count) {
    const uint32_t it = vt >> 11 & 3;
    const float us = through ? 1.0f / (float)(1u << (ge.reg[GE_TSIZE0] & 15)) : ge_float(GE_USCALE), vs = through ? 1.0f / (float)(1u << (ge.reg[GE_TSIZE0] >> 8 & 15)) : ge_float(GE_VSCALE);
    const float uo = through ? 0 : ge_float(GE_UOFFSET), vo = through ? 0 : ge_float(GE_VOFFSET);
    uint32_t bits = 0x101;
    for (uint32_t i = 0; i < count && bits; i++) {
        flat f;
        read_flat(&f, AT(i), l, vt, through);
        const float u = f.u * us + uo, v = f.v * vs + vo;
        if (u < -.001f || u > 1.001f) bits &= 0x100;
        if (v < -.001f || v > 1.001f) bits &= 1;
    }
    return bits;
}
static void draw_quads(void) {
    if (!g_quads) return;
    const uint32_t bytes = g_quads_n * 6 * sizeof(flat);
    if ((uint8_t *)g_quads + QUADS * 6 * sizeof(flat) == g_ring[g_which] + g_at) g_at -= (QUADS * 6 * sizeof(flat) - bytes) & ~15u;    /* what is left over */
    attributes(0);
    C3D_BufInfo *bufs = C3D_GetBufInfo();
    BufInfo_Init(bufs);
    BufInfo_Add(bufs, g_quads, sizeof(flat), 3, 0x210);
    DRAW(C3D_DrawArrays(GPU_TRIANGLES, 0, (int)g_quads_n * 6));
    g_quads = NULL;
}

void gfx_draw(int prim, uint32_t count, const void *vertices, const void *indices) {
    const uint32_t *r = ge.reg, vt = r[GE_VTYPE];
    const int through = vt >> 23 & 1, clear = r[GE_CLEAR] & 1;
    const int textured = (r[GE_TME] & 1) && !clear;
    const ge_layout *l = ge_layout_of(vt);
    begin();
#ifdef TRACE
    {   /* each way of drawing there is, once */
        static uint32_t said[256][8], n;
        const uint32_t k[8] = { (uint32_t)prim | (uint32_t)clear << 4 | (uint32_t)textured << 5 | (r[GE_CULL] & 1) << 6 | (r[GE_BCE] & 1) << 7 | (r[GE_LTE] & 1) << 8 | (r[GE_CPE] & 1) << 9 | (r[GE_FGE] & 1) << 10 | (r[GE_STE] & 1) << 11 | (r[GE_SHADE] & 1) << 12 | (r[GE_LOE] & 1) << 13, vt,
            r[GE_ABE] & 1 ? r[GE_ALPHA] | 0x1000000 : 0, r[GE_ABE] & 1 ? r[GE_SFIX] ^ r[GE_DFIX] << 8 : 0, r[GE_ATE] & 1 ? r[GE_ATST] | 0x1000000 : 0,
            r[GE_ZTE] & 1 ? r[GE_ZTST] | r[GE_ZMSK] << 8 | 0x1000000 : 0, textured ? r[GE_TFUNC] | r[GE_TWRAP] << 20 | 0x1000000 | (r[GE_TMAP] & 3) << 28: 0, textured ? (r[GE_TPSM] & 15) | (r[GE_TMODE] & 1) << 4 | r[GE_TFLT] << 8 | (r[GE_CMODE] & 3) << 24 : 0 };
        uint32_t i = 0;
        while (i < n && memcmp(said[i], k, sizeof k)) i++;
        if (i == n && n < 256) { char s[160]; memcpy(said[n++], k, sizeof k); snprintf(s, sizeof s, "way %lX vt %06lX blend %lX fix %lX atst %lX z %lX func %lX tex %lX count %lu mask %lX", k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7], count, r[GE_PMSKC]); plat_log(s); }
    }
#endif
    gfx_count.prims++;
    gfx_count.vertices += count;

    /* a clearing of all the picture before anything is on it */
    if (clear && !g_drawn && through && prim == 6 && count >= 2 && (r[GE_CLEAR] & 0x500) == 0x500) {
        flat a, b;
        read_flat(&a, vertices, l, vt, 1);
        read_flat(&b, (const uint8_t *)vertices + (count - 1) * l->size, l, vt, 1);
        if (b.x >= 480 && b.y >= 272) {
            draw_quads();
            so_far();
            const C3D_FrameBuf *f = &g_target->frameBuf;
            const uint32_t size = (uint32_t)f->width * f->height;
            GX_MemoryFill(f->colorBuf, __builtin_bswap32(b.c | 0xFF000000u), (u32 *)((uint8_t *)f->colorBuf + size * 4), GX_FILL_TRIGGER | GX_FILL_32BIT_DEPTH,
                f->depthBuf, (uint32_t)(b.z * 256.0f) & 0xFFFFFF, (u32 *)((uint8_t *)f->depthBuf + size * 3), GX_FILL_TRIGGER | GX_FILL_24BIT_DEPTH);
            g_drawn = 1;
            return;
        }
    }
    g_drawn = 1;

    static int was_clear, was_textured;
    const uint32_t weights = !through && vt >> 9 & 3 ? (vt >> 14 & 7) + 1 : 0, it = vt >> 11 & 3;
    if (weights && g_depth > 0) how_far(vertices, l, vt, weights);
    const int quad = !through && !weights && prim == 4 && count == 4, same = clear == was_clear && textured == was_textured;
    /* the texture first: the game may only seem to change it */
    C3D_Tex *t = NULL;
    uint32_t filter = 0;
    if (textured) {
        if (g_quick && !(ge.dirty & (D_TEXTURE | D_CLUT))) t = g_quick;
        else {
            int zone = rt_zone(Z_TEXTURE);
            t = g_quick = texture();
            rt_zone(zone);
        }
        filter = r[GE_TFLT] << 16 | r[GE_TWRAP];
        if (count <= 4 && !weights && (filter & 0x101) != 0x101) filter |= once(vertices, indices, l, vt, through, count);
    } else if (ge.dirty & (D_TEXTURE | D_CLUT)) g_quick = NULL;
    if (quad && g_quads && g_quads_n < QUADS && same && !(ge.dirty & (D_VIEW | D_PROJ | D_PORT | D_STATE)) && (!textured || (t == g_bound && filter == g_filter))) {
        ge.dirty &= D_BONE;
        add_quad(vertices, indices, l, vt);
        return;
    }
    draw_quads();
    const int where = through ? P_FLAT : quad ? P_QUADS : P_SPACE;
    if (where != g_place || (!through && ge.dirty & (D_VIEW | D_PROJ | D_PORT | (quad ? 0 : D_WORLD)))) { place(where); g_place = where; }
    if (ge.dirty & D_STATE || !same) { state(clear); combine(textured); }
    if (ge.dirty & D_PORT) {
        const uint32_t s1 = r[GE_SCISSOR1], s2 = r[GE_SCISSOR2], x0 = s1 & 0x3FF, y0 = s1 >> 10 & 0x3FF, x1 = (s2 & 0x3FF) + 1, y1 = (s2 >> 10 & 0x3FF) + 1;
        g_cut.on = !(x0 == 0 && y0 == 0 && x1 >= 480 && y1 >= 272);
        if (!g_cut.on) C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        else {
            const uint32_t w = g_depth > 0 ? 400 : g_h, k = g_w / 240;
#define DOWN(y) ((12 + 454 - (y) * 454 / 272) * k / 2)
#define LEFT(x) (w - (x) * w / 480)
            g_cut.x0 = DOWN(y1 > 272 ? 272 : y1); g_cut.y0 = LEFT(x1 > 480 ? 480 : x1); g_cut.x1 = DOWN(y0 > 272 ? 272 : y0); g_cut.y1 = LEFT(x0 > 480 ? 480 : x0);
            C3D_SetScissor(GPU_SCISSOR_NORMAL, g_cut.x0, g_cut.y0, g_cut.x1, g_cut.y1);
        }
    }
    was_clear = clear;
    was_textured = textured;
    if (textured) {
        if (t != g_bound || filter != g_filter) {
            C3D_TexSetFilter(t, filter >> 24 & 1 ? GPU_LINEAR : GPU_NEAREST, filter >> 16 & 1 ? GPU_LINEAR : GPU_NEAREST);
            C3D_TexSetWrap(t, filter & 1 ? GPU_CLAMP_TO_EDGE : GPU_REPEAT, filter >> 8 & 1 ? GPU_CLAMP_TO_EDGE : GPU_REPEAT);
            C3D_TexBind(0, t);
            g_bound = t;
            g_filter = filter;
        }
        if (through) C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uv, 1.0f / (float)(1u << (r[GE_TSIZE0] & 15)), -1.0f / (float)(1u << (r[GE_TSIZE0] >> 8 & 15)), 0, 1);
        else if (quad) C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uv, 1, -1, 0, 1);
        else C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uv, ge_float(GE_USCALE), -ge_float(GE_VSCALE), ge_float(GE_UOFFSET), 1 - ge_float(GE_VOFFSET));
    }
    const int direct = !through && !quad && prim >= 3 && prim <= 5 && (vt & 0x180) == 0x180 && ((vt & 3) == 0 || (vt & 3) == 3) && ((vt & 0x1C) == 0 || (vt & 0x1C) == 0x1C) && (vt >> 9 & 3) < 2;
    if (weights && (ge.dirty & D_BONE || g_layout != (vt & 0x1FFFF))) {
        C3D_FVec *u = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, u_bone, (int)weights * 3);
        for (uint32_t b = 0; b < weights; b++) for (int i = 0; i < 3; i++) { const float *m = ge.bone + b * 12 + i; *u++ = FVec4_New(m[0], m[3], m[6], m[9]); }
    }
    const uint32_t flags = (weights && direct) | (uint32_t)(weights > 4) << 1;
    if (flags != g_flags) {
        g_flags = flags;
        C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_skinned, flags & 1);
        C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_eight, flags >> 1);
    }
    ge.dirty = weights || !(ge.dirty & D_BONE) ? 0 : D_BONE;
    if (quad) {
        if (!(g_quads = room(QUADS * 6 * sizeof(flat)))) return;
        g_quads_n = 0;
        add_quad(vertices, indices, l, vt);
        return;
    }

    static const GPU_Primitive_t PRIM[8] = { GPU_TRIANGLES, GPU_TRIANGLES, GPU_TRIANGLES, GPU_TRIANGLES, GPU_TRIANGLE_STRIP, GPU_TRIANGLE_FAN, GPU_TRIANGLES, GPU_TRIANGLES };
    if (direct) {
        uint32_t used = count;
        const void *x = NULL;
        int zone = rt_zone(Z_MESH);
        if (it) {
            const uint32_t each = it == 1 ? 1 : 2, n = count * each;
            x = mesh_of((uint32_t)(uintptr_t)indices, n, each, &used);
            used++;
            if (!x) { void *to = room(n); if (to) memcpy(to, indices, n); x = to; }
        }
        const uint32_t bytes = used * l->size;
        const void *kept = mesh_of((uint32_t)(uintptr_t)vertices, bytes, 0, NULL);
        rt_zone(zone);
        void *v = kept ? NULL : room(bytes);
        if ((!v && !kept) || (it && !x)) return;
        if (v) memcpy(v, vertices, bytes);
        /* the parts in the order they are in: weights, picture, colour, normal, place */
        const uint32_t key = vt & 0x1FFFF;
        static uint32_t last = ~0u;
        static uint64_t order;
        static int parts;
        if (key != last) {
            uint32_t at = 0;
            last = key;
            order = 0;
            parts = 0;
#define NEXT(reg, where, size) do { while ((int)at < (int)(where)) { order |= (uint64_t)0xC << 4 * parts++; at += 4; } order |= (uint64_t)(reg) << 4 * parts++; at = (where) + (size); } while (0)
            if (weights) { NEXT(3, 0, weights > 4 ? 4 : weights); if (weights > 4) NEXT(4, 4, weights - 4); at = (at + 3) & ~3u; }
            if (vt & 3) NEXT(1, l->tex, 8);
            if (vt & 0x1C) NEXT(2, l->color, 4);
            NEXT(0, l->pos, 12);
        }
        attributes(key);
        C3D_BufInfo *bufs = C3D_GetBufInfo();
        BufInfo_Init(bufs);
        BufInfo_Add(bufs, kept ? kept : v, l->size, parts, order);
        if (!(vt & 0x1C)) { const uint32_t c = material(); C3D_FixedAttribSet(2, (float)(c & 0xFF), (float)(c >> 8 & 0xFF), (float)(c >> 16 & 0xFF), (float)(c >> 24)); }
        if (it) DRAW(C3D_DrawElements(PRIM[prim], (int)count, it == 1 ? C3D_UNSIGNED_BYTE : C3D_UNSIGNED_SHORT, x));
        else DRAW(C3D_DrawArrays(PRIM[prim], 0, (int)count));
        return;
    }

    uint32_t n = 0;
    flat *o = room((prim == 6 ? count * 3 : prim == 1 || prim == 2 ? count * 6 : count) * sizeof *o);
    if (!o) return;
    if (prim == 6) {
        for (uint32_t i = 0; i + 1 < count; i += 2) {
            flat a, b;
            read_flat(&a, AT(i), l, vt, through);
            read_flat(&b, AT(i + 1), l, vt, through);
            const int turned = (b.x - a.x) * (b.y - a.y) < 0;   /* as the PSP does it: the picture is on its side */
            flat c = b, d = b;
            a.c = b.c;
            a.z = b.z;
            c.x = a.x; d.y = a.y;
            if (turned) { c.v = a.v; d.u = a.u; } else { c.u = a.u; d.v = a.v; }
            o[n++] = a; o[n++] = c; o[n++] = b;
            o[n++] = a; o[n++] = b; o[n++] = d;
        }
    } else if (prim == 1 || prim == 2) {                        /* lines, a pixel wide */
        for (uint32_t i = 0; i + 1 < count; i += prim == 1 ? 2 : 1) {
            flat a, b;
            read_flat(&a, AT(i), l, vt, through);
            read_flat(&b, AT(i + 1), l, vt, through);
            if (!through) continue;
            const float dx = b.x - a.x, dy = b.y - a.y, k = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? 0 : 1;
            flat c = a, d = b;
            c.x += k; c.y += 1 - k; d.x += k; d.y += 1 - k;
            o[n++] = a; o[n++] = b; o[n++] = d;
            o[n++] = a; o[n++] = d; o[n++] = c;
        }
    } else if (prim >= 3 && prim <= 5) for (; n < count; n++) read_flat(&o[n], AT(n), l, vt, through);
    if (!n) return;
    attributes(0);
    C3D_BufInfo *bufs = C3D_GetBufInfo();
    BufInfo_Init(bufs);
    BufInfo_Add(bufs, o, sizeof *o, 3, 0x210);
    DRAW(C3D_DrawArrays(PRIM[prim], 0, (int)n));
}

void gfx_copy(uint32_t from, uint32_t fs, uint32_t to, uint32_t ts, uint32_t w, uint32_t h, uint32_t bpp) {
    if (!psp_mem_ptr(from, 1) || !psp_mem_ptr(to, 1)) return;
    for (uint32_t y = 0; y < h; y++) memmove(rt_ptr(to + y * ts * bpp), rt_ptr(from + y * fs * bpp), w * bpp);
}
void gfx_finish(void) {}
/* The game writes on while a list is read, so this is only noted, and counts from the next list on. */
#define NOTES 512
static struct { uint32_t from, size; int copied; } g_note[NOTES];
static uint32_t g_notes;
static int g_all;
static void note(uint32_t a, uint32_t s, int copied) {
    if (g_notes && g_note[g_notes - 1].copied == copied && a - g_note[g_notes - 1].from <= g_note[g_notes - 1].size) {      /* it goes on with the last one */
        if (a + s - g_note[g_notes - 1].from > g_note[g_notes - 1].size) g_note[g_notes - 1].size = a + s - g_note[g_notes - 1].from;
    } else if (g_notes == NOTES) g_all = 1;
    else { g_note[g_notes].from = a; g_note[g_notes].size = s; g_note[g_notes++].copied = copied; }
}
void gfx_touched(uint32_t a, uint32_t s) { if (!s || s >= 0x200000) g_all = 1; else note(a, s, 0); }
void gfx_copied(uint32_t a, uint32_t s) { note(a, s, 1); }
void gfx_written(void) {
    if (g_notes || g_all) g_quick = NULL;
    for (uint32_t i = 0; i < g_notes; i++) write_down(g_note[i].from, g_note[i].size, g_note[i].copied);
    if (g_all) { g_epoch++; for (int i = 0; i < PALETTES; i++) g_palette[i].seen = 0; }
    g_notes = 0;
    g_all = 0;
}

void gfx_flip(uint32_t addr, uint32_t stride, int format) {
    (void)addr; (void)stride; (void)format;
    if (!g_drawing) return;
    if (g_at > gfx_count.ring) gfx_count.ring = g_at;
    int zone = rt_zone(Z_END);
    draw_quads();
    show();
    rt_zone(zone);
    g_drawing = 0;
    g_frame++;
    tidy();
    gfx_count.frames++;
    gfx_count.textures = g_tex_bytes;
    gfx_shown();
}

int gfx_init(void) {
    u8 model = 0;
    cfguInit();
    CFGU_GetSystemModel(&model);
    cfguExit();
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    g_new = is_new;
    gfxInit(GSP_RGB565_OES, GSP_BGR8_OES, false);
    g_wide = model != CFG_MODEL_2DS;
    C3D_Init(4096);                         /* its own room is not used */
    for (int i = 0; i < 64; i++) g_morton[i] = (uint8_t)((i & 1) | (i & 2) << 1 | (i & 4) << 2 | (i >> 3 & 1) << 1 | (i >> 4 & 1) << 3 | (i >> 5 & 1) << 5);
    g_most = g_new ? 480 : 240;             /* an original one has no time for more, and needs its memory */
    g_target = C3D_RenderTargetCreate(ACROSS(g_most), g_wide ? 800 : 400, GPU_RB_RGBA8, GPU_RB_DEPTH24);
    if (!g_target) return -1;
    C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, 0x000000FF, 0);
    set_fine(g_new ? 2 : 1);
    if (screen_init() || jobs_init()) return -1;
    g_code = DVLB_ParseFile((u32 *)shader_shbin, shader_shbin_size);
    shaderProgramInit(&g_program);
    shaderProgramSetVsh(&g_program, &g_code->DVLE[0]);
#define U(n) u_##n = shaderInstanceGetUniformLocation(g_program.vertexShader, #n)
    U(clip); U(uv); U(light); U(bone); U(skinned); U(eight);
    for (int i = 0; i < 2; i++) if (!(g_ring[i] = linearAlloc(RING))) return -1;
    C3D_TexInit(&g_white, 8, 8, GPU_RGBA8);
    memset(g_white.data, 0xFF, 256);
    fresh(g_white.data, 256);
    return 0;
}

#ifdef SCRIPT
const void *gfx_shot(uint32_t *bytes) {     /* a test: the picture as it was drawn, on its side, alpha first */
    static void *to;
    const u32 w = g_h, across = ACROSS(g_w);
    *bytes = across * w * 4;
    if (!to) to = linearMemAlign(ACROSS(g_most) * 800 * 4, 4096);
    all_done();
    GX_DisplayTransfer(g_target->frameBuf.colorBuf, GX_BUFFER_DIM(across, w), to, GX_BUFFER_DIM(across, w),
        GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    gspWaitForPPF();
    GSPGPU_InvalidateDataCache(to, *bytes);
    return to;
}
#endif
