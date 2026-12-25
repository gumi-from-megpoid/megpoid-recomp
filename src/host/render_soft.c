/* The software renderer, with 3D triangles of its own.
 *
 * psprecomp's drops every triangle that reaches behind the eye, which empties any room the camera
 * stands in, and stretches textures without perspective. This takes the place of its render.c in
 * the build, includes it, and draws those triangles here: cut where they pass the eye, placed to a
 * sixteenth of a pixel, textures in perspective. Flat drawing, texels and blending stay its own. */
#include "tex_row.h"

#include <psprecomp/render.h>

/* Lets render.c offer its renderer by the name psprecomp has for a hardware one, "gl". */
#define PSPRECOMP_HAS_GL 1

static void sw_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *st);
/* With arguments only: renames the definition, and the table of functions gets the one below. */
#define sw_draw(prim, v, count, st) toolkit_draw(prim, v, count, st)
#include "../../third_party/psprecomp/src/render.c"
#undef sw_draw

#include <math.h>

#define NEAREST 1e-3f        /* the least w kept */
#define SUB 16               /* steps in a pixel */
#define FAR_OFF (1 << 26)    /* keeps the products of edges within 64 bits */

static int64_t snap(float v) {
    v = floorf(v * SUB + 0.5f);
    return (int64_t)(v > FAR_OFF ? FAR_OFF : v < -FAR_OFF ? -FAR_OFF : v);
}

static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t c = 0;
    for (int s = 0; s < 32; s += 8)
        c |= (uint32_t)(lerp((float)(a >> s & 255), (float)(b >> s & 255), t) + 0.5f) << s;
    return c;
}

/* A triangle in front of the eye. `flat` is the colour when it is not blended between corners. */
static void fill(const psp_vertex *a, const psp_vertex *b, const psp_vertex *c, uint32_t flat,
                 const psp_draw_state *st, int flip) {
    const psp_vertex *p[3] = { a, b, c };
    int64_t x[3], y[3];
    float iw[3], z[3], u[3], v[3], k[3][4];
    for (int i = 0; i < 3; i++) {
        iw[i] = 1.0f / p[i]->pw;
        x[i] = snap(p[i]->px * iw[i]);
        y[i] = snap(p[i]->py * iw[i]);
        z[i] = p[i]->pz * iw[i];
        u[i] = p[i]->u * iw[i];
        v[i] = p[i]->v * iw[i];
        for (int n = 0; n < 4; n++) k[i][n] = (float)(p[i]->rgba >> (8 * n) & 255) * iw[i];
    }
    int64_t area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    if (!area) return;
    const int clockwise = flip ? area < 0 : area > 0;   /* y grows downwards */
    if (st->cull == PSP_CULL_CW ? clockwise : st->cull == PSP_CULL_CCW ? !clockwise : 0) return;
    const int sign = area < 0 ? -1 : 1;
    area *= sign;

    int64_t lo_x = x[0], hi_x = x[0], lo_y = y[0], hi_y = y[0];
    for (int i = 1; i < 3; i++) {
        if (x[i] < lo_x) lo_x = x[i];
        if (x[i] > hi_x) hi_x = x[i];
        if (y[i] < lo_y) lo_y = y[i];
        if (y[i] > hi_y) hi_y = y[i];
    }
    int x0 = (int)(lo_x >> 4), x1 = (int)(hi_x >> 4), y0 = (int)(lo_y >> 4), y1 = (int)(hi_y >> 4);
    if (x0 < st->sc_x0) x0 = st->sc_x0;
    if (y0 < st->sc_y0) y0 = st->sc_y0;
    if (x1 > st->sc_x1) x1 = st->sc_x1;
    if (y1 > st->sc_y1) y1 = st->sc_y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 479) x1 = 479;
    if (y1 > 271) y1 = 271;

    /* e[i] is the weight of corner i: the edge across from it, at a pixel's centre. A pixel on an
     * edge that two triangles share goes to the one that has it on its left or top. */
    int64_t row[3], dx[3], dy[3];
    for (int i = 0; i < 3; i++) {
        const int f = (i + 1) % 3, t = (i + 2) % 3;
        const int64_t ex = (x[t] - x[f]) * sign, ey = (y[t] - y[f]) * sign;
        const int mine = ey < 0 || (ey == 0 && ex > 0);
        row[i] = ex * ((int64_t)y0 * SUB + SUB / 2 - y[f]) - ey * ((int64_t)x0 * SUB + SUB / 2 - x[f]) - !mine;
        dx[i] = -ey * SUB;
        dy[i] = ex * SUB;
    }
    const float inv = 1.0f / (float)area;
    for (int py = y0; py <= y1; py++) {
        int64_t e0 = row[0], e1 = row[1], e2 = row[2];
        for (int px = x0; px <= x1; px++, e0 += dx[0], e1 += dx[1], e2 += dx[2]) {
            if ((e0 | e1 | e2) < 0) continue;
            const float l0 = (float)e0 * inv, l1 = (float)e1 * inv, l2 = 1.0f - l0 - l1;
            const float w = 1.0f / (iw[0] * l0 + iw[1] * l1 + iw[2] * l2);
            uint32_t col = flat;
            if (st->gouraud) {
                col = 0;
                for (int n = 0; n < 4; n++) {
                    const float s = (k[0][n] * l0 + k[1][n] * l1 + k[2][n] * l2) * w + 0.5f;
                    col |= (uint32_t)(s < 0 ? 0 : s > 255 ? 255 : s) << (8 * n);
                }
            }
            fragment(st, px, py, col, (u[0] * l0 + u[1] * l1 + u[2] * l2) * w,
                     (v[0] * l0 + v[1] * l1 + v[2] * l2) * w, z[0] * l0 + z[1] * l1 + z[2] * l2);
        }
        for (int i = 0; i < 3; i++) row[i] += dy[i];
    }
}

/* Cut off what is behind the eye, leaving three or four corners. */
static void triangle(const psp_vertex *a, const psp_vertex *b, const psp_vertex *c,
                     const psp_draw_state *st, int flip) {
    const psp_vertex *in[3] = { a, b, c };
    if (a->pw >= NEAREST && b->pw >= NEAREST && c->pw >= NEAREST) { fill(a, b, c, c->rgba, st, flip); return; }
    psp_vertex out[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const psp_vertex *p = in[i], *q = in[(i + 1) % 3];
        const int p_in = p->pw >= NEAREST, q_in = q->pw >= NEAREST;
        if (p_in) out[n++] = *p;
        if (p_in == q_in) continue;
        const float t = (NEAREST - p->pw) / (q->pw - p->pw);
        out[n++] = (psp_vertex){
            .px = lerp(p->px, q->px, t), .py = lerp(p->py, q->py, t), .pz = lerp(p->pz, q->pz, t), .pw = NEAREST,
            .u = lerp(p->u, q->u, t), .v = lerp(p->v, q->v, t), .rgba = mix(p->rgba, q->rgba, t) };
    }
    for (int i = 1; i + 1 < n; i++) fill(&out[0], &out[i], &out[i + 1], c->rgba, st, flip);
}

static void draw(int prim, const psp_vertex *v, int count, const psp_draw_state *st) {
    if (!st->through && g_fb_addr) switch (prim) {
    case PSP_PRIM_TRIANGLES:
        for (int i = 0; i + 2 < count; i += 3) triangle(&v[i], &v[i + 1], &v[i + 2], st, 0);
        return;
    case PSP_PRIM_TRIANGLE_STRIP:
        for (int i = 0; i + 2 < count; i++) triangle(&v[i], &v[i + 1], &v[i + 2], st, i & 1);
        return;
    case PSP_PRIM_TRIANGLE_FAN:
        for (int i = 1; i + 1 < count; i++) triangle(&v[0], &v[i], &v[i + 1], st, 0);
        return;
    }
    toolkit_draw(prim, v, count, st);
}

static void sw_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *given) {
    const psp_draw_state fixed = tex_row_fixed(given), *st = &fixed;
#ifdef TRACE_DRAWS
    const uint64_t before = g_pixels;
    draw(prim, v, count, st);
    fprintf(stderr, "DR p%d n%d thr%d tex%08X %dx%d f%d z%d/%d/%d cull%d bl%d at%d/%d/%d gr%d col%08X fb%08X v0(%.0f %.0f %.0f w%.2f) px%llu\n", prim, count, st->through,
        st->tex_enable ? st->tex_addr : 0, st->tex_w, st->tex_h, st->tex_fmt, st->ztest, st->zfunc, st->zwrite, st->cull, st->blend, st->atest, st->atest_func, st->atest_ref, st->gouraud, v->rgba, g_fb_addr,
        v->px / v->pw, v->py / v->pw, v->pz / v->pw, v->pw, (unsigned long long)(g_pixels - before));
#else
    draw(prim, v, count, st);
#endif
}

/* psprecomp tells its own window, which is left out, that somebody else draws. */
void psp_window_set_external(int on) { (void)on; }
