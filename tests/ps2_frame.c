/* What a PSP draws of a frame that the PS2 version wrote down (tests/pcsx2.sh ... <seconds>:frame), to compare the PS2's
 * picture with:   ps2_frame <frame.bin> <out.ppm> [what: "list" tells every draw]
 * The lists are read by the console's own ge.c; what is drawn is drawn here, pixel by pixel, by the rules of the PSP's
 * graphics chip: samples at a pixel's middle, places in sixteenths, textures nearest or linear as they are set.
 * Build: tests/ps2_frame.sh */
#include "../console/rt/gfx.h"
#include "../console/rt/rt.h"
#include <math.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>

uint8_t *rt_memory;
static uint32_t g_color[272][480];
static uint16_t g_depth[272][480];
static int g_list, g_n, g_only_to = 1 << 30, g_mark = -1;
extern void frame_run(uint32_t pc);

/* ---- textures */
static const uint8_t BITS[16] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };
static uint32_t expand(uint32_t c, uint32_t f) { extern uint32_t psp_color_expand(uint32_t, int); return psp_color_expand(c, (int)f); }
static uint32_t texel(int x, int y) {
    const uint32_t *r = ge.reg, psm = r[GE_TPSM] & 15, addr = (r[GE_TBP0] & 0xFFFFF0) | (r[GE_TBW0] << 8 & 0x0F000000);
    const int w = 1 << (r[GE_TSIZE0] & 15), h = 1 << (r[GE_TSIZE0] >> 8 & 15);
    x = r[GE_TWRAP] & 1 ? x < 0 ? 0 : x >= w ? w - 1 : x : x & (w - 1);
    y = r[GE_TWRAP] >> 8 & 1 ? y < 0 ? 0 : y >= h ? h - 1 : y : y & (h - 1);
    uint32_t row = (r[GE_TBW0] & 0x7FF) * BITS[psm] / 8, xb = (uint32_t)x * BITS[psm] / 8, at;
    if (row < 16) row = 16;
    if (r[GE_TMODE] & 1) at = (((uint32_t)y >> 3) * (row / 16) + (xb >> 4)) * 128 + ((uint32_t)y & 7) * 16 + (xb & 15);
    else at = (uint32_t)y * row + xb;
    const uint8_t *p = rt_ptr(addr + at);
    if (psm < 3) return expand(*(const uint16_t *)p, psm);
    if (psm == 3) return *(const uint32_t *)p;
    const uint32_t i = psm == 4 ? *p >> (x & 1) * 4 & 15 : psm == 5 ? *p : psm == 6 ? *(const uint16_t *)p : *(const uint32_t *)p;
    const uint32_t m = r[GE_CMODE], v = ((i >> (m >> 2 & 31) & (m >> 8 & 255)) | (m >> 16 & 31) << 4);
    return (m & 3) == 3 ? ((const uint32_t *)ge.clut)[v & 255] : expand(((const uint16_t *)ge.clut)[v & 511], m & 3);
}
#define CH(c, i) ((int)((c) >> (i) * 8 & 255))
static uint32_t sample(float u, float v, int linear) {
    if (!linear) return texel((int)floorf(u), (int)floorf(v));
    const int fu = (int)floorf(u * 16 - 8 + 0.01f), fv = (int)floorf(v * 16 - 8 + 0.01f), x = fu >> 4, y = fv >> 4, a = fu & 15, b = fv & 15;
    const uint32_t t[4] = { texel(x, y), texel(x + 1, y), texel(x, y + 1), texel(x + 1, y + 1) };
    uint32_t o = 0;
    for (int i = 0; i < 4; i++) o |= (uint32_t)((CH(t[0], i) * (16 - a) * (16 - b) + CH(t[1], i) * a * (16 - b) + CH(t[2], i) * (16 - a) * b + CH(t[3], i) * a * b) >> 8) << i * 8;
    return o;
}
static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static int mul(int a, int b) { return (a * 2 + 1) * (b * 2 + 1) >> 10; }
static uint32_t combine(uint32_t t, uint32_t c) {
    const uint32_t f = ge.reg[GE_TFUNC], env = ge.reg[GE_TEC];
    const int ta = f >> 8 & 1, two = f >> 16 & 1;
    int o[4];
    for (int i = 0; i < 3; i++) {
        const int a = CH(t, i), b = CH(c, i), k = CH(t, 3);
        switch (f & 7) {
        case 0: o[i] = a * (b + 1) >> 8; if (two) o[i] = a * (b + 1) >> 7; break;
        case 1: o[i] = ta ? ((a + 1) * k + (b + 1) * (255 - k)) >> 8 : a; if (two) o[i] *= 2; break;
        case 2: o[i] = ((255 - a) * b + a * CH(env, i) + 255) >> 8; if (two) o[i] *= 2; break;
        case 3: o[i] = two ? a * 2 : a; break;
        default: o[i] = two ? (a + b) * 2 : a + b;
        }
    }
    o[3] = (f & 7) == 1 || !ta ? CH(c, 3) : (f & 7) == 3 ? CH(t, 3) : CH(t, 3) * (CH(c, 3) + 1) >> 8;
    return (uint32_t)clamp(o[0]) | (uint32_t)clamp(o[1]) << 8 | (uint32_t)clamp(o[2]) << 16 | (uint32_t)clamp(o[3]) << 24;
}
static int compare(uint32_t f, int a, int b) { switch (f & 7) { case 0: return 0; case 1: return 1; case 2: return a == b; case 3: return a != b; case 4: return a < b; case 5: return a <= b; case 6: return a > b; default: return a >= b; } }
static int factor(uint32_t k, int src, int i, uint32_t s, uint32_t d) {
    const int o = src ? CH(d, i) : CH(s, i), as = CH(s, 3), ad = CH(d, 3);
    switch (k) { case 0: return o; case 1: return 255 - o; case 2: return as; case 3: return 255 - as; case 4: return ad; case 5: return 255 - ad; case 6: return clamp(2 * as); case 7: return clamp(255 - 2 * as);
    case 8: return clamp(2 * ad); case 9: return clamp(255 - 2 * ad); default: return CH(ge.reg[src ? GE_SFIX : GE_DFIX], i); }
}
static uint64_t g_pixels;
static void pixel(int x, int y, uint32_t c, float u, float v, float zf, int linear) {
    const uint32_t *r = ge.reg;
    if (x < (int)(r[GE_SCISSOR1] & 1023) || y < (int)(r[GE_SCISSOR1] >> 10 & 1023) || x > (int)(r[GE_SCISSOR2] & 1023) || y > (int)(r[GE_SCISSOR2] >> 10 & 1023) || x < 0 || y < 0 || x > 479 || y > 271) return;
    const int z = zf < 0 ? 0 : zf > 65535 ? 65535 : (int)zf;
    uint32_t *to = &g_color[y][x], d = *to;
    g_pixels++;
    if (r[GE_CLEAR] & 1) {
        if (r[GE_CLEAR] & 0x400) g_depth[y][x] = (uint16_t)z;
        const uint32_t m = (r[GE_CLEAR] & 0x100 ? 0xFFFFFF : 0) | (r[GE_CLEAR] & 0x200 ? 0xFF000000 : 0);
        *to = (d & ~m) | (c & m);
        return;
    }
    if (r[GE_TME] & 1) c = combine(sample(u, v, linear), c);
    if (r[GE_ATE] & 1 && !compare(r[GE_ATST], CH(c, 3) & (int)(r[GE_ATST] >> 16 & 255), (int)(r[GE_ATST] >> 8 & r[GE_ATST] >> 16 & 255))) return;
    if (r[GE_ZTE] & 1) { if (!compare(r[GE_ZTST], z, g_depth[y][x])) return; if (!(r[GE_ZMSK] & 1)) g_depth[y][x] = (uint16_t)z; }
    if (r[GE_ABE] & 1) {
        const uint32_t a = r[GE_ALPHA];
        uint32_t o = c & 0xFF000000;
        for (int i = 0; i < 3; i++) {
            const int s = CH(c, i), t = CH(d, i), sv = mul(s, factor(a & 15, 1, i, c, d)), dv = mul(t, factor(a >> 4 & 15, 0, i, c, d));
            int q;
            switch (a >> 8 & 7) { case 0: q = sv + dv; break; case 1: q = sv - dv; break; case 2: q = dv - sv; break; case 3: q = s < t ? s : t; break; case 4: q = s > t ? s : t; break; default: q = abs(s - t); }
            o |= (uint32_t)clamp(q) << i * 8;
        }
        c = o;
    }
    const uint32_t keep = (r[GE_PMSKC] & 0xFFFFFF) | 0xFF000000;       /* what is in its place is the stencil */
    *to = (d & keep) | (c & ~keep);
}

typedef struct { float x, y, z, w, u, v, c[4]; } point;
static float edge(const point *a, const point *b, float x, float y) { return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }
static uint32_t pack(const float *c) { uint32_t o = 0; for (int i = 0; i < 4; i++) o |= (uint32_t)clamp((int)(c[i] + 0.01f)) << i * 8; return o; }
static void fill(point a, point b, point c, const float *flat) {
    point p[3] = { a, b, c };
    for (int i = 0; i < 3; i++) { const float q = 1 / p[i].w; p[i].x = floorf(p[i].x * q * 16) / 16; p[i].y = floorf(p[i].y * q * 16) / 16; p[i].z *= q; p[i].u *= q; p[i].v *= q; p[i].w = q; for (int k = 0; k < 4; k++) p[i].c[k] *= q; }
    const float area = edge(&p[0], &p[1], p[2].x, p[2].y), s = area < 0 ? -1.f : 1.f;
    if (area == 0) return;
    if (ge.reg[GE_BCE] & 1 && !(ge.reg[GE_VTYPE] >> 23 & 1) && !(ge.reg[GE_CLEAR] & 1) && (ge.reg[GE_CULL] & 1 ? area < 0 : area > 0)) return;
    const float lx = fminf(p[0].x, fminf(p[1].x, p[2].x)), hx = fmaxf(p[0].x, fmaxf(p[1].x, p[2].x)), ly = fminf(p[0].y, fminf(p[1].y, p[2].y)), hy = fmaxf(p[0].y, fmaxf(p[1].y, p[2].y));
    const int x0 = lx < 0 ? 0 : (int)lx, x1 = hx > 479 ? 479 : (int)hx, y0 = ly < 0 ? 0 : (int)ly, y1 = hy > 271 ? 271 : (int)hy, through = ge.reg[GE_VTYPE] >> 23 & 1;
    /* bigger than a texel on the screen, or smaller? once for the triangle, which is near enough here */
    float steep = 0;
    for (int k = 0; k < 2; k++) {
        const float *o = k ? &p[0].v : &p[0].u, *q = k ? &p[1].v : &p[1].u, *t = k ? &p[2].v : &p[2].u, d1 = *q / p[1].w - *o / p[0].w, d2 = *t / p[2].w - *o / p[0].w;
        steep = fmaxf(steep, fmaxf(fabsf(d1 * (p[2].y - p[0].y) - d2 * (p[1].y - p[0].y)), fabsf(d2 * (p[1].x - p[0].x) - d1 * (p[2].x - p[0].x))));
    }
    const uint32_t flt = ge.reg[GE_TFLT];
    const int linear = steep > 1.0443f * fabsf(area) ? flt & 1 : flt >> 8 & 1;
    (void)through;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float e[3]; int in = 1;
        for (int i = 0; i < 3 && in; i++) {
            const point *f = &p[(i + 1) % 3], *t = &p[(i + 2) % 3];
            e[i] = s * edge(f, t, (float)x + .5f, (float)y + .5f);
            const float dx = s * (t->x - f->x), dy = s * (t->y - f->y);
            in = e[i] > 0 || (e[i] == 0 && (dy < 0 || (dy == 0 && dx > 0)));
        }
        if (!in) continue;
        const float k = 1 / (s * area), l0 = e[0] * k, l1 = e[1] * k, l2 = e[2] * k, w = 1 / (p[0].w * l0 + p[1].w * l1 + p[2].w * l2);
        float col[4];
        for (int i = 0; i < 4; i++) col[i] = ge.reg[GE_SHADE] & 1 ? (p[0].c[i] * l0 + p[1].c[i] * l1 + p[2].c[i] * l2) * w : flat[i];
        pixel(x, y, pack(col), (p[0].u * l0 + p[1].u * l1 + p[2].u * l2) * w, (p[0].v * l0 + p[1].v * l1 + p[2].v * l2) * w, p[0].z * l0 + p[1].z * l1 + p[2].z * l2, linear);
    }
}
static point mixed(const point *a, const point *b, float t) { point o; const float *p = &a->x, *q = &b->x; float *d = &o.x; for (int i = 0; i < 10; i++) d[i] = p[i] + (q[i] - p[i]) * t; return o; }
static void triangle(const point *a, const point *b, const point *c) {
    const point in[3] = { *a, *b, *c };
    point out[4];
    int n = 0;
    if (ge.reg[GE_VTYPE] >> 23 & 1) { fill(*a, *b, *c, c->c); return; }
    for (int i = 0; i < 3; i++) {               /* cut at the near plane, z = -w */
        const point *p = &in[i], *q = &in[(i + 1) % 3];
        const float zs = ge_float(GE_ZSCALE), zc = ge_float(GE_ZPOS), dp = (p->z - p->w * zc) / zs + p->w, dq = (q->z - q->w * zc) / zs + q->w;
        if (dp >= 0) out[n++] = *p;
        if ((dp >= 0) != (dq >= 0)) out[n++] = mixed(p, q, dp / (dp - dq));
    }
    for (int i = 1; i + 1 < n; i++) fill(out[0], out[i], out[i + 1], c->c);
}
static void sprite(const point *a, const point *b) {
    const float ax = a->x / a->w, ay = a->y / a->w, bx = b->x / b->w, by = b->y / b->w, au = a->u, av = a->v, bu = b->u, bv = b->v;
    if (ax == bx || ay == by) return;
    const float du = (bu - au) / (bx - ax), dv = (bv - av) / (by - ay);
    const int x0 = (int)ceilf(fminf(ax, bx) - .5f), x1 = (int)ceilf(fmaxf(ax, bx) - .5f), y0 = (int)ceilf(fminf(ay, by) - .5f), y1 = (int)ceilf(fmaxf(ay, by) - .5f);
    const uint32_t flt = ge.reg[GE_TFLT];
    const int linear = fmaxf(fabsf(du), fabsf(dv)) > 1.0443f ? flt & 1 : flt >> 8 & 1;
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < 272; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < 480; x++)
        pixel(x, y, pack(b->c), au + ((float)x + .5f - ax) * du, av + ((float)y + .5f - ay) * dv, b->z / b->w, linear);
}

int gfx_init(void) { return 0; }
void gfx_finish(void) {}
void gfx_copy(uint32_t from, uint32_t fs, uint32_t to, uint32_t ts, uint32_t w, uint32_t h, uint32_t bpp) { if (g_list) printf("COPY %08X/%u to %08X/%u %ux%u bpp %u\n", from, fs, to, ts, w, h, bpp); for (uint32_t y = 0; y < h; y++) memmove(rt_ptr(to + y * ts * bpp), rt_ptr(from + y * fs * bpp), w * bpp); }
static float number(const uint8_t *p, uint32_t f, int i, int sgn, int through) {
    if (f == 3) { float v; memcpy(&v, p + i * 4, 4); return v; }
    if (f == 2) { const int v = sgn ? ((const int16_t *)p)[i] : ((const uint16_t *)p)[i]; return through ? (float)v : (float)v / 32768; }
    const int v = sgn ? ((const int8_t *)p)[i] : p[i];
    return through ? (float)v : (float)v / 128;
}
void gfx_draw(int prim, uint32_t count, const void *vertices, const void *indices) {
    const uint32_t *r = ge.reg, vt = r[GE_VTYPE], it = vt >> 11 & 3, through = vt >> 23 & 1;
    const ge_layout *l = ge_layout_of(vt);
    static point p[65536];
    float m[16], a[16];
    const float *w = ge.world, *v = ge.view, *pr = ge.proj;
    const int n = g_n++;
    if (n >= g_only_to) return;
    for (int c = 0; c < 4; c++) for (int i = 0; i < 3; i++) a[c * 3 + i] = v[i] * w[c * 3] + v[3 + i] * w[c * 3 + 1] + v[6 + i] * w[c * 3 + 2] + (c == 3 ? v[9 + i] : 0);
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) m[c * 4 + i] = pr[i] * a[c * 3] + pr[4 + i] * a[c * 3 + 1] + pr[8 + i] * a[c * 3 + 2] + (c == 3 ? pr[12 + i] : 0);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *q = (const uint8_t *)vertices + (it == 0 ? i : it == 1 ? ((const uint8_t *)indices)[i] : ((const uint16_t *)indices)[i]) * l->size;
        float x = number(q + l->pos, vt >> 7 & 3, 0, 1, through), y = number(q + l->pos, vt >> 7 & 3, 1, 1, through), z = number(q + l->pos, vt >> 7 & 3, 2, !through, through);
        float tu = vt & 3 ? number(q + l->tex, vt & 3, 0, 0, through) : 0, tv = vt & 3 ? number(q + l->tex, vt & 3, 1, 0, through) : 0;
        const uint32_t cf = vt >> 2 & 7, c = cf == 7 ? *(const uint32_t *)(q + l->color) : cf >= 4 ? expand(*(const uint16_t *)(q + l->color), cf - 4) : (r[GE_AMC] & 0xFFFFFF) | r[GE_AMA] << 24;
        if (l->weights) {
            float o[3] = { 0 };
            for (int b = 0; b < l->weights; b++) { const float k = number(q + l->weight, vt >> 9 & 3, b, 0, 0); const float *bm = ge.bone + b * 12; for (int j = 0; j < 3; j++) o[j] += k * (bm[j] * x + bm[3 + j] * y + bm[6 + j] * z + bm[9 + j]); }
            x = o[0]; y = o[1]; z = o[2];
        }
        point *o = &p[i];
        const float tw = (float)(1u << (r[GE_TSIZE0] & 15)), th = (float)(1u << (r[GE_TSIZE0] >> 8 & 15));
        if (through) { o->x = x; o->y = y; o->z = z; o->w = 1; o->u = tu; o->v = tv; }
        else {
            const float cx = m[0] * x + m[4] * y + m[8] * z + m[12], cy = m[1] * x + m[5] * y + m[9] * z + m[13], cz = m[2] * x + m[6] * y + m[10] * z + m[14], cw = m[3] * x + m[7] * y + m[11] * z + m[15];
            o->w = cw;
            o->x = cx * ge_float(GE_XSCALE) + cw * (ge_float(GE_XPOS) - (float)r[GE_OFFSETX] / 16);
            o->y = cy * ge_float(GE_YSCALE) + cw * (ge_float(GE_YPOS) - (float)r[GE_OFFSETY] / 16);
            o->z = cz * ge_float(GE_ZSCALE) + cw * ge_float(GE_ZPOS);
            o->u = (tu * ge_float(GE_USCALE) + ge_float(GE_UOFFSET)) * tw; o->v = (tv * ge_float(GE_VSCALE) + ge_float(GE_VOFFSET)) * th;
        }
        for (int k = 0; k < 4; k++) o->c[k] = (float)CH(c, k);
    }
    const uint64_t before = g_pixels;
    if (prim == 6) for (uint32_t i = 0; i + 1 < count; i += 2) sprite(&p[i], &p[i + 1]);
    else if (prim == 3) for (uint32_t i = 0; i + 2 < count; i += 3) triangle(&p[i], &p[i + 1], &p[i + 2]);
    else if (prim == 4) for (uint32_t i = 0; i + 2 < count; i++) triangle(&p[i + (i & 1)], &p[i + 1 - (i & 1)], &p[i + 2]);
    else if (prim == 5) for (uint32_t i = 1; i + 1 < count; i++) triangle(&p[0], &p[i], &p[i + 1]);
    if (g_list) printf("%3d prim %d n %5u vt %06X%s fb %06X/%u.%u tex %d:%08X/%u %ux%u psm %u sw %u cm %06X func %05X env %06X flt %03X wrap %03X clamp %u | bl %u:%03X fix %06X %06X at %u:%06X z %u:%u%s cull %u:%u clear %03X lte %u fog %u ste %u lop %u ctest %u mask %06X %02X shade %u | col %08X at %.1f,%.1f,%.0f/%.2f uv %.2f,%.2f to %.1f,%.1f uv %.2f,%.2f sc %u,%u-%u,%u px %llu\n", n, prim, count, vt & 0x7FFFFF, through ? "T" : "", r[GE_FBP], r[GE_FBW] & 0x7FF, r[GE_PSM] & 3,
        (int)(r[GE_TME] & 1), (r[GE_TBP0] & 0xFFFFF0) | (r[GE_TBW0] << 8 & 0x0F000000), r[GE_TBW0] & 0x7FF, 1u << (r[GE_TSIZE0] & 15), 1u << (r[GE_TSIZE0] >> 8 & 15), r[GE_TPSM] & 15, r[GE_TMODE] & 1, r[GE_CMODE], r[GE_TFUNC], r[GE_TEC], r[GE_TFLT], r[GE_TWRAP], r[0x1C] & 1,
        r[GE_ABE] & 1, r[GE_ALPHA], r[GE_SFIX], r[GE_DFIX], r[GE_ATE] & 1, r[GE_ATST], r[GE_ZTE] & 1, r[GE_ZTST] & 7, r[GE_ZMSK] & 1 ? "" : "w", r[GE_BCE] & 1, r[GE_CULL] & 1, r[GE_CLEAR], r[GE_LTE] & 1, r[GE_FGE] & 1, r[GE_STE] & 1, r[GE_LOE] & 1, r[0x27] & 1, r[GE_PMSKC], r[GE_PMSKA], r[GE_SHADE] & 1,
        (uint32_t)CH(0, 0) | pack(p[0].c), p[0].x / p[0].w, p[0].y / p[0].w, p[0].z / p[0].w, p[0].w, p[0].u, p[0].v, p[count > 1].x / p[count > 1].w, p[count > 1].y / p[count > 1].w, p[count > 1].u, p[count > 1].v,
        r[GE_SCISSOR1] & 1023, r[GE_SCISSOR1] >> 10 & 1023, r[GE_SCISSOR2] & 1023, r[GE_SCISSOR2] >> 10 & 1023, (unsigned long long)(g_pixels - before));
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    if (argc > 3) { g_list = strstr(argv[3], "list") != NULL; if (argv[3][0] >= '0' && argv[3][0] <= '9') g_only_to = atoi(argv[3]); }
    (void)g_mark;
    FILE *f = fopen(argv[1], "rb");
    uint32_t head[4];
    if (!f || fread(head, 4, 4, f) != 4 || head[1] != sizeof ge) { fprintf(stderr, "not such a frame\n"); return 1; }
    rt_memory = calloc(1, 0x02100000);
    if (fread(&ge, 1, sizeof ge, f) != sizeof ge) return 1;
    fread(rt_memory + head[3], 1, 0x02000000 - head[3], f);
    fclose(f);
    frame_run(head[2]);
    if (!(f = fopen(argv[2], "wb"))) return 1;
    fprintf(f, "P6\n480 272\n255\n");
    for (int y = 0; y < 272; y++) for (int x = 0; x < 480; x++) fwrite(&g_color[y][x], 1, 3, f);
    fclose(f);
    return 0;
}
