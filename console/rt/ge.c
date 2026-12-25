/* sceGe_user on a console: it reads the display lists as soon as they are given, and hands what is drawn to the
 * console's renderer (gfx.h). */
#include "gfx.h"
#include "rt.h"
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/render.h>
#include <string.h>

ge_state ge;
#define LISTS 16
#define CALLS 8
typedef struct { int used, done; uint32_t pc, stall, base, offset, cb, ret[CALLS], sp; } list;
static list g_list[LISTS];
static uint32_t g_next;
static struct { int used; uint32_t fn[2], arg[2]; } g_cb[16];
static struct { uint32_t fn, a0, a1; } g_due[32];
static int g_dues, g_delivering;
uint32_t ge_commands, ge_prims, ge_vertices, ge_lists;

const ge_layout *ge_layout_of(uint32_t vt) {
    static ge_layout l;
    static uint32_t last = ~0u;
    vt &= 0x1FFFFF & ~0x1800u;
    if (vt == last) return &l;
    last = vt;
    static const uint8_t SIZE[4] = { 0, 1, 2, 4 }, COLOR[8] = { 0, 0, 0, 0, 2, 2, 2, 4 };
    const uint32_t tc = SIZE[vt & 3], cc = COLOR[vt >> 2 & 7], nc = SIZE[vt >> 5 & 3], pc = SIZE[vt >> 7 & 3], wc = SIZE[vt >> 9 & 3];
    uint32_t at = 0, most = 1;
#define PART(field, c, n) do { if (c) { at = (at + (c) - 1) & ~((c) - 1); if ((c) > most) most = (c); l.field = (uint8_t)at; at += (c) * (n); } else l.field = 0; } while (0)
    l.weights = wc ? (uint8_t)((vt >> 14 & 7) + 1) : 0;
    PART(weight, wc, l.weights);
    PART(tex, tc, 2);
    PART(color, cc, 1);
    PART(normal, nc, 3);
    PART(pos, pc, 3);
    l.size = (uint8_t)((at + most - 1) & ~(most - 1));
    return &l;
}

static void raise(const list *q, int which, uint32_t value) {
    if (q->cb >= 16 || !g_cb[q->cb].used || !g_cb[q->cb].fn[which] || g_dues == 32) return;
    g_due[g_dues].fn = g_cb[q->cb].fn[which];
    g_due[g_dues].a0 = value;
    g_due[g_dues++].a1 = g_cb[q->cb].arg[which];
}

void psp_ge_deliver(void) {
    if (ge_busy || !g_dues || g_delivering || psp_threadman_intr_disabled()) return;
    g_delivering = 1;
    while (g_dues) {
        const uint32_t fn = g_due[0].fn, a0 = g_due[0].a0, a1 = g_due[0].a1;
        memmove(g_due, g_due + 1, (size_t)--g_dues * sizeof *g_due);
        const psp_cpu_state saved = psp_cpu;
        psp_cpu.r[PSP_REG_A0] = a0;
        psp_cpu.r[PSP_REG_A1] = a1;
        psp_call_from_host(fn);
        psp_cpu = saved;
    }
    g_delivering = 0;
}

/* What of the renderer's state a command changes. */
static uint16_t DIRTY[256];
static void dirty_init(void) {
    for (int c = 0; c < 256; c++) DIRTY[c] = 0;
    for (int c = GE_REGION1; c <= GE_LOE; c++) DIRTY[c] = D_STATE;
    for (int c = GE_LTE; c < GE_LIGHT + 4; c++) DIRTY[c] = D_LIGHT;
    for (int c = GE_XSCALE; c <= GE_OFFSETY; c++) DIRTY[c] = D_PORT;
    DIRTY[GE_SHADE] = D_STATE;
    for (int c = GE_RNORM; c < GE_CULL; c++) DIRTY[c] = D_LIGHT;
    for (int c = GE_CULL; c <= GE_ZBW; c++) DIRTY[c] = D_STATE | D_PORT;
    DIRTY[GE_TME] = D_STATE | D_TEXTURE;
    DIRTY[GE_TBP0] = DIRTY[GE_TBW0] = DIRTY[GE_TSIZE0] = DIRTY[GE_TMODE] = DIRTY[GE_TPSM] = DIRTY[GE_CMODE] = DIRTY[GE_TFLT] = DIRTY[GE_TWRAP] = D_TEXTURE;
    DIRTY[GE_TFUNC] = DIRTY[GE_TEC] = D_STATE;
    DIRTY[GE_TMAP] = D_STATE;
    for (int c = GE_FFAR; c <= GE_PMSKA; c++) DIRTY[c] = D_STATE;
    DIRTY[GE_SCISSOR1] = DIRTY[GE_SCISSOR2] = D_PORT;
}

static uint32_t address(const list *q, uint32_t arg) { return ((q->base | arg) + q->offset) & 0x0FFFFFFF; }

static int g_at[6];             /* where the next number of each matrix goes */
/* They come in rows: all of the row that begins with `w`, before `pc`, at once. Gives where the list goes on. */
static uint32_t numbers(float *m, int n, int which, uint32_t w, uint32_t pc, uint32_t stall, uint32_t dirty) {
    typedef uint32_t __attribute__((may_alias)) raw;
    raw *to = (raw *)m;
    uint32_t other = 0;
    const uint32_t cmd = w >> 24;
    int at = g_at[which];
    for (;;) {
        if (at < n) { const uint32_t v = w << 8; other |= to[at] ^ v; to[at++] = v; }
        if (pc == stall) break;
        const uint32_t next = *(const uint32_t *)rt_ptr(pc);
        if (next >> 24 != cmd) break;
        w = next;
        pc += 4;
    }
    g_at[which] = at;
    if (other) ge.dirty |= dirty;
    return pc;
}

static void load_clut(void) {
    const uint32_t bytes = (ge.reg[GE_CLOAD] & 0x3F) * 32, at = (ge.reg[GE_CBP] & 0xFFFFF0) | (ge.reg[GE_CBPH] << 8 & 0x0F000000);
    const void *from = psp_mem_ptr(at, bytes);
    if (!from || !bytes) return;
#if defined(__3DS__)                        /* its renderer looks at what is there itself, when it has to */
    if (ge.clut_addr != at || ge.clut_bytes != bytes) { ge.clut_addr = at; ge.clut_bytes = bytes > 1024 ? 1024 : bytes; ge.dirty |= D_CLUT; }
    return;
#elif defined(_EE)
    if (gfx_palette(at, from, bytes)) ge.dirty |= D_CLUT;
    return;
#endif
    ge.clut_addr = at;
    ge.clut_bytes = bytes > 1024 ? 1024 : bytes;
    if (memcmp(ge.clut, from, ge.clut_bytes)) { memcpy(ge.clut, from, ge.clut_bytes); ge.clut_serial++; ge.dirty |= D_CLUT; }
}

static void block_copy(void) {
    const uint32_t *r = ge.reg, bpp = r[0xEA] & 1 ? 4 : 2;
    const uint32_t from = r[0xB2] | (r[0xB3] << 8 & 0xFF000000u), to = r[0xB4] | (r[0xB5] << 8 & 0xFF000000u), fs = r[0xB3] & 0x7FF, ts = r[0xB5] & 0x7FF;
    gfx_copy(from + ((r[0xEB] >> 10 & 0x3FF) * fs + (r[0xEB] & 0x3FF)) * bpp, fs, to + ((r[0xEC] >> 10 & 0x3FF) * ts + (r[0xEC] & 0x3FF)) * bpp, ts,
             (r[0xEE] & 0x3FF) + 1, (r[0xEE] >> 10 & 0x3FF) + 1, bpp);
}

#if defined(SCRIPT) && defined(_EE)
extern int rt_dump_at;
void rt_dump(const void *state, uint32_t n, uint32_t pc);
#endif
static void run(list *q) {
#if defined(SCRIPT) && defined(_EE)
    if (rt_dump_at > 0) rt_dump(&ge, sizeof ge, q->pc);
#endif
    static int busy;                        /* between two pieces another thread may go on (rt_yield), but not to draw */
    while (!ge_helped && busy && rt_may_wait()) psp_threadman_sleep_us(200);
    busy++;
    const int zone = rt_zone(Z_LIST);
    uint32_t pc = q->pc;
    const uint32_t stall = q->stall;
    uint32_t n = 0;
    while (pc != stall) {
        const uint32_t w = *(const uint32_t *)rt_ptr(pc), cmd = w >> 24, arg = w & 0xFFFFFF;
        pc += 4;
        n++;
        switch (cmd) {
        case 0x00: break;
        case 0x01: ge.vaddr = address(q, arg); break;
        case 0x02: ge.iaddr = address(q, arg); break;
        case 0x04: {
            const uint32_t count = arg & 0xFFFF, vt = ge.reg[GE_VTYPE], it = vt >> 11 & 3;
            if (!count) break;
            const ge_layout *l = ge_layout_of(vt);
            ge_prims++;
            ge_vertices += count;
            if (!ge_helped && !(ge_prims & 3)) rt_yield();
            rt_zone(Z_DRAW);
            gfx_draw((int)(arg >> 16 & 7), count, rt_ptr(ge.vaddr), it ? rt_ptr(ge.iaddr) : NULL);
            rt_zone(Z_LIST);
            if (it) ge.iaddr += count * (it == 1 ? 1 : it == 2 ? 2 : 4);
            else ge.vaddr += count * l->size;
            break;
        }
        case 0x08: pc = address(q, arg & ~3u); break;
        case 0x0A: if (q->sp < CALLS) { q->ret[q->sp++] = pc; pc = address(q, arg & ~3u); } break;
        case 0x0B: if (q->sp) pc = q->ret[--q->sp]; break;
        case 0x0C: if (q->done) { q->pc = pc; goto out; } break;        /* END after FINISH; after SIGNAL it goes on */
        case 0x0E: raise(q, 0, arg & 0xFFFF); break;
        case 0x0F: q->done = 1; gfx_finish(); raise(q, 1, arg & 0xFFFF); break;
        case 0x10: q->base = (arg << 8) & 0x0F000000; break;
        case 0x13: q->offset = arg << 8; break;
        case 0x14: q->offset = pc - 4; break;
        case 0x2A: g_at[0] = (int)(arg & 0x7F); break;
        case 0x2B: pc = numbers(ge.bone, 96, 0, w, pc, stall, D_BONE); break;
        case 0x3A: g_at[1] = (int)(arg & 15); break;
        case 0x3B: pc = numbers(ge.world, 12, 1, w, pc, stall, D_WORLD); break;
        case 0x3C: g_at[2] = (int)(arg & 15); break;
        case 0x3D: pc = numbers(ge.view, 12, 2, w, pc, stall, D_VIEW); break;
        case 0x3E: g_at[3] = (int)(arg & 15); break;
        case 0x3F: pc = numbers(ge.proj, 16, 3, w, pc, stall, D_PROJ); break;
        case 0x40: g_at[4] = (int)(arg & 15); break;
        case 0x41: pc = numbers(ge.tgen, 12, 4, w, pc, stall, D_STATE); break;
        case GE_CLOAD: ge.reg[cmd] = arg; load_clut(); break;
        case 0xEA: ge.reg[cmd] = arg; block_copy(); break;
        case GE_TFLUSH: ge.dirty |= D_TEXTURE; break;
        default:
            if (ge.reg[cmd] != arg) { ge.reg[cmd] = arg; ge.dirty |= DIRTY[cmd]; }
        }
    }
    q->pc = pc;
out:
    rt_zone(zone);
    busy--;
    ge_commands += n;
}

#if defined(SCRIPT) && defined(_EE)
void ge_again(uint32_t pc) { list q = { .used = 1, .pc = pc, .cb = ~0u }; run(&q); }      /* for a frame of a test: rt_bench */
#endif
#ifdef __3DS__
volatile int ge_busy;
int ge_helped;
static list *g_job;
void ge_work(void) { run(g_job); }
static void start(list *q) {
    rt_wait_list();
    gfx_written();
    if (!ge_helped) { run(q); return; }
    g_job = q;
    ge_busy = 1;
    plat_help();
}
#else
static void start(list *q) { run(q); }
#endif
static uint32_t enqueue(void) {             /* (list, stall, callback, options) */
    list *q = &g_list[g_next];
    const uint32_t id = g_next;
    g_next = (g_next + 1) % LISTS;
    rt_wait_list();
    memset(q, 0, sizeof *q);
    q->used = 1;
    q->pc = psp_arg(0) & 0x0FFFFFFF;
    q->stall = psp_arg(1) & 0x0FFFFFFF;
    q->cb = psp_arg(2);
    ge_lists++;
    start(q);
    return id;
}
static void hle_EnQueue(void) { psp_ret(enqueue()); }
static void hle_UpdateStall(void) {
    const uint32_t id = psp_arg(0);
    rt_wait_list();
    if (id < LISTS && g_list[id].used && !g_list[id].done) { g_list[id].stall = psp_arg(1) & 0x0FFFFFFF; start(&g_list[id]); }
    psp_ret(0);
}
static void hle_Sync(void) { rt_wait_list(); psp_ge_deliver(); psp_ret(0); }
static void hle_SetCallback(void) {
    const uint32_t c = psp_arg(0);
    for (uint32_t i = 0; i < 16; i++) {
        if (g_cb[i].used) continue;
        g_cb[i].used = 1;
        g_cb[i].fn[0] = psp_read32(c); g_cb[i].arg[0] = psp_read32(c + 4);
        g_cb[i].fn[1] = psp_read32(c + 8); g_cb[i].arg[1] = psp_read32(c + 12);
        psp_ret(i);
        return;
    }
    psp_ret(SCE_KERNEL_ERROR_NO_MEMORY);
}
static void hle_UnsetCallback(void) { if (psp_arg(0) < 16) g_cb[psp_arg(0)].used = 0; psp_ret(0); }
static void hle_EdramAddr(void) { psp_ret(PSP_VRAM_BASE); }
static void hle_EdramSize(void) { psp_ret(PSP_VRAM_SIZE); }
static void hle_ok(void) { psp_ret(0); }

void psp_ge_init(void) {
    dirty_init();
    ge.dirty = D_ALL;
    ge.world[0] = ge.world[4] = ge.world[8] = ge.view[0] = ge.view[4] = ge.view[8] = 1;
}
void psp_ge_reset(void) {}
void psp_ge_flip(uint32_t addr, uint32_t stride, int format) {
#ifdef _EE
    rt_flipped();
#endif
    rt_wait_list();
    gfx_flip(addr, stride, format);
#if defined(__3DS__) || defined(_EE)
    english_frame();
#endif
}
void psp_ge_register(void) {
    static const struct { uint32_t nid; psp_hle_fn fn; } ALL[] = {
        { 0x03444EB4, hle_Sync }, { 0x05DB22CE, hle_UnsetCallback }, { 0x1C0D95A6, hle_EnQueue }, { 0x1F6752AD, hle_EdramSize }, { 0x4C06E472, hle_ok },
        { 0xA4FC06A4, hle_SetCallback }, { 0xAB49E76A, hle_EnQueue }, { 0xB287BD61, hle_Sync }, { 0xB448EC0D, hle_ok }, { 0xE0D68148, hle_UpdateStall }, { 0xE47E40E4, hle_EdramAddr } };
    for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) psp_hle_register(ALL[i].nid, NULL, NULL, ALL[i].fn);
}
/* For psprecomp's display.c, which can read the picture back. */
static const psp_render_backend NONE;
const psp_render_backend *psp_render_current(void) { return &NONE; }

uint32_t psp_color_expand(uint32_t c, int format) {
    if (format == 0) return 0xFF000000u | (c & 31) * 255 / 31 | (c >> 5 & 63) * 255 / 63 << 8 | (c >> 11 & 31) * 255 / 31 << 16;
    if (format == 1) return (c >> 15 & 1 ? 0xFF000000u : 0) | (c & 31) * 255 / 31 | (c >> 5 & 31) * 255 / 31 << 8 | (c >> 10 & 31) * 255 / 31 << 16;
    if (format == 2) return (c & 15) * 17 | (c >> 4 & 15) * 17 << 8 | (c >> 8 & 15) * 17 << 16 | (c >> 12 & 15) * 17 << 24;
    return c;
}
