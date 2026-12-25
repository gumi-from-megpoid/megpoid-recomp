/* The PSP's menu pictures are flat colours with an edge of mixed pixels between them. Each pixel is
 * taken apart into the two colours it is a mix of and how much there is of each. Those amounts are
 * smooth surfaces, whatever the colours are: enlarged, the line where two of them are equal is the
 * outline of the shape, and it is drawn there, sharp. What changes slowly inside a shape, a
 * gradient or a glow, comes from the colours around. */
#include "enlarge.h"
#include "../port/port.h"

#define BAND 16          /* rows of a picture that are done at a time */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MOST 14            /* colours of a picture */
typedef struct { float c[4]; } colour;     /* times its alpha */

static float apart(const colour *a, const colour *b) {
    float d = 0;
    for (int i = 0; i < 4; i++) d += (a->c[i] - b->c[i]) * (a->c[i] - b->c[i]);
    return d;
}

static colour colour_of(uint32_t p) {
    const float a = (float)(p >> 24) / 255;
    return (colour){ { (float)(p & 255) / 255 * a, (float)(p >> 8 & 255) / 255 * a, (float)(p >> 16 & 255) / 255 * a, a } };
}

/* The mix of two of the colours that comes nearest: how far off it is, squared. */
static float unmix(const colour *p, const colour *pal, int n, uint32_t allowed, int *a, int *b, float *t) {
    float best = 1e9f;
    for (int i = 0; i < n; i++) {
        if (!(allowed >> i & 1)) continue;
        const float d = apart(p, &pal[i]);
        if (d < best) { best = d; *a = *b = i; *t = 0; }
    }
    if (best < 0.0004f) return best;
    for (int i = 0; i < n; i++) {
        if (!(allowed >> i & 1)) continue;
        for (int j = i + 1; j < n; j++) {
            if (!(allowed >> j & 1)) continue;
            float dot = 0, len = 0;
            for (int k = 0; k < 4; k++) {
                const float e = pal[j].c[k] - pal[i].c[k];
                dot += (p->c[k] - pal[i].c[k]) * e;
                len += e * e;
            }
            float u = len > 0 ? dot / len : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            float d = 0.0006f;       /* one colour is likelier than two */
            for (int k = 0; k < 4; k++) {
                const float e = p->c[k] - pal[i].c[k] - u * (pal[j].c[k] - pal[i].c[k]);
                d += e * e;
            }
            if (d < best) { best = d; *a = i; *b = j; *t = u; }
        }
    }
    return best;
}

/* The picture's own colours: those of flat places first, then whatever no mix of them explains. */
static int palette(const colour *p, int w, int h, colour *pal, uint8_t *pure) {
    enum { NEAR = 40 };
    int n = 0;
    float *seen = calloc((size_t)(w * h), sizeof *seen);
    if (!seen) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int like = 0, all = 0;
            for (int j = y - 1; j <= y + 1; j++)
                for (int i = x - 1; i <= x + 1; i++) {
                    if ((i == x && j == y) || i < 0 || j < 0 || i >= w || j >= h) continue;
                    all++;
                    like += apart(&p[y * w + x], &p[j * w + i]) < 0.0012f;
                }
            pure[y * w + x] = like * 2 >= all;
        }
    /* The commonest colour not yet covered, again and again. */
    while (n < MOST - 4) {
        int count = 0, at = -1;
        for (int s = 0; s < w * h; s += 1 + w * h / 1500) {
            if (!pure[s] || seen[s]) continue;
            int c = 0;
            for (int i = 0; i < w * h; i += 1 + w * h / 6000) c += pure[i] && !seen[i] && apart(&p[s], &p[i]) < 0.004f;
            if (c > count) { count = c; at = s; }
        }
        if (at < 0) break;
        colour sum = { { 0 } };
        int c = 0;
        for (int i = 0; i < w * h; i++) {
            const float d = apart(&p[at], &p[i]);
            if (d < 0.010f) seen[i] = 1;
            if (d < 0.004f && pure[i]) { for (int k = 0; k < 4; k++) sum.c[k] += p[i].c[k]; c++; }
        }
        if (c < 3) continue;
        for (int k = 0; k < 4; k++) sum.c[k] /= (float)c;
        pal[n++] = sum;
    }
    free(seen);
    /* Lines too thin to be flat anywhere. */
    while (n < MOST) {
        float worst = 0.012f;
        int at = -1, a, b;
        float t;
        for (int i = 0; i < w * h; i++) {
            const float d = unmix(&p[i], pal, n, ~0u, &a, &b, &t);
            if (d > worst) { worst = d; at = i; }
        }
        if (at < 0) break;
        pal[n++] = p[at];
    }
    return n;
}

/* Between the B-spline, which smooths, and an interpolating cubic, which keeps corners. */
static float kernel(float x) {
    const float B = 0.6f, C = 0.2f;
    x = fabsf(x);
    if (x < 1) return ((12 - 9 * B - 6 * C) * x * x * x + (-18 + 12 * B + 6 * C) * x * x + (6 - 2 * B)) / 6;
    if (x < 2) return ((-B - 6 * C) * x * x * x + (6 * B + 30 * C) * x * x + (-12 * B - 48 * C) * x + (8 * B + 24 * C)) / 6;
    return 0;
}

static int inside(int v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }

typedef struct { const int w; const int h; const int k; const int W; const int H; const int count; const colour *p; const colour *pal; const float *amounts; const float *weights; uint32_t *out; } enlarge_band_args;
static void enlarge_band(void *arg, int band) {
    const enlarge_band_args *const g = arg;
    const int w = g->w;
    const int h = g->h;
    const int k = g->k;
    const int W = g->W;
    const int H = g->H;
    const int count = g->count;
    const colour *const p = g->p;
    const colour *const pal = g->pal;
    const float *const amounts = g->amounts;
    const float *const weights = g->weights;
    uint32_t *const out = g->out;
    float *row = malloc((size_t)w * MOST * sizeof *row);
    if (!row) { memset(out + (size_t)band * BAND * (size_t)W, 0, (size_t)W * 4); return; }
    const int last = (int)(band + 1) * BAND < H ? (int)(band + 1) * BAND : H;
    for (int y = (int)band * BAND; y < last; y++) {
        const int sy = y % k, by = y / k - ((sy * 2 + 1 < k) ? 2 : 1);
        const float *ky = &weights[sy * 4];
        memset(row, 0, (size_t)w * MOST * sizeof *row);
        for (int j = 0; j < 4; j++) {
            const float *from = &amounts[inside(by + j, h) * w * MOST];
            for (int i = 0; i < w * MOST; i++) row[i] += from[i] * ky[j];
        }
        for (int x = 0; x < W; x++) {
            const int sx = x % k, bx = x / k - ((sx * 2 + 1 < k) ? 2 : 1);
            const float *kx = &weights[sx * 4];
            float v[MOST] = { 0 };
            for (int i = 0; i < 4; i++) {
                const float *from = &row[inside(bx + i, w) * MOST];
                for (int c = 0; c < count; c++) v[c] += from[c] * kx[i];
            }
            int a = 0, b = -1;
            for (int c = 1; c < count; c++) if (v[c] > v[a]) a = c;
            for (int c = 0; c < count; c++) if (c != a && (b < 0 || v[c] > v[b])) b = c;
            float mix = b < 0 ? 1 : 0.5f + (v[a] - v[b]) * (float)k * 0.5f;
            if (mix > 1) mix = 1;
            /* Each side's colour is that of its own pixels around. */
            colour sum = { { 0 } };
            for (int side = 0; side < (mix < 1 ? 2 : 1); side++) {
                const int c = side ? b : a;
                const float share = side ? 1 - mix : mix;
                colour s = { { 0 } };
                float all = 0;
                for (int j = 0; j < 4; j++)
                    for (int i = 0; i < 4; i++) {
                        const int at = inside(by + j, h) * w + inside(bx + i, w);
                        const float m = amounts[at * MOST + c], m2 = m * m, weight = m2 * m2 * m2 * fabsf(ky[j] * kx[i]);
                        if (weight <= 0) continue;
                        for (int q = 0; q < 4; q++) s.c[q] += p[at].c[q] * weight;
                        all += weight;
                    }
                for (int q = 0; q < 4; q++) sum.c[q] += share * (all > 0.02f ? s.c[q] / all : pal[c].c[q]);
            }
            const float alpha = sum.c[3] > 1 ? 1 : sum.c[3];
            uint32_t o = (uint32_t)(alpha * 255 + 0.5f) << 24;
            if (alpha > 0.002f)
                for (int q = 0; q < 3; q++) {
                    const float f = sum.c[q] / alpha;
                    o |= (uint32_t)((f > 1 ? 1 : f) * 255 + 0.5f) << (8 * q);
                }
            out[y * W + x] = o;
        }
    }
    free(row);
}

uint32_t *enlarge(const uint32_t *px, int w, int h, int k) {
    const int n = w * h, W = w * k, H = h * k;
    colour colours[MOST], *const pal = colours;
    colour *p = malloc((size_t)n * sizeof *p);
    uint8_t *pure = calloc((size_t)n, 1);
    float *part = calloc((size_t)n * MOST, sizeof *part);        /* of each colour, in each pixel */
    uint32_t *out = malloc((size_t)W * (size_t)H * 4);
    float *kern = malloc((size_t)k * 4 * sizeof *kern);
    if (!p || !pure || !part || !out || !kern) { free(p); free(pure); free(part); free(kern); free(out); return NULL; }
    for (int i = 0; i < n; i++) p[i] = colour_of(px[i]);
    const int count = palette(p, w, h, pal, pure);

    /* A pixel is a mix of colours that are near it. */
    uint32_t *here = calloc((size_t)n, sizeof *here);
    if (here) {
        for (int i = 0; i < n; i++) {
            float best = 1e9f;
            int which = 0;
            for (int c = 0; c < count; c++) { const float d = apart(&p[i], &pal[c]); if (d < best) { best = d; which = c; } }
            if (best < 0.006f) here[i] = 1u << which;
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint32_t near = 0;
                for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) near |= here[inside(y + j, h) * w + inside(x + i, w)];
                int a = 0, b = 0;
                float t = 0;
                if (!near || unmix(&p[y * w + x], pal, count, near, &a, &b, &t) > 0.01f) {
                    for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) near |= here[inside(y + j, h) * w + inside(x + i, w)];
                    if (!near || unmix(&p[y * w + x], pal, count, near, &a, &b, &t) > 0.01f) unmix(&p[y * w + x], pal, count, ~0u, &a, &b, &t);
                }
                float *m = &part[(y * w + x) * MOST];
                m[a] += 1 - t;
                m[b] += t;
            }
        free(here);
    }

    for (int s = 0; s < k; s++) {
        const float f = ((float)s + 0.5f) / (float)k - 0.5f;     /* from the pixel's middle */
        float all = 0;
        for (int i = 0; i < 4; i++) all += kern[s * 4 + i] = kernel(f - (float)(i - (f < 0 ? 2 : 1)));
        for (int i = 0; i < 4; i++) kern[s * 4 + i] /= all;
    }
    /* A band of rows for each processor: a picture may be waited for. */
    enlarge_band_args all_of = { w, h, k, W, H, count, p, pal, part, kern, out };
    share_out(((H + BAND - 1) / BAND), enlarge_band, &all_of);
    free(p); free(pure); free(part); free(kern);
    return out;
}

typedef struct { const int w; const int h; const int k; const int W; const int H; const uint32_t *px; const float *kern; uint32_t *out; } photo_band_args;
static void photo_band(void *arg, int band) {
    const photo_band_args *const g = arg;
    const int w = g->w;
    const int h = g->h;
    const int k = g->k;
    const int W = g->W;
    const int H = g->H;
    const uint32_t *const px = g->px;
    const float *const kern = g->kern;
    uint32_t *const out = g->out;
    const int last = (int)(band + 1) * BAND < H ? (int)(band + 1) * BAND : H;
    float *row = malloc((size_t)w * 4 * sizeof *row);
    for (int y = (int)band * BAND; y < last; y++) {
        const int by = y / k - (2 * (y % k) + 1 < k ? 2 : 1);
        const float *ky = &kern[y % k * 4];
        if (!row) { memset(out + (size_t)y * (size_t)W, 0, (size_t)W * 4); continue; }
        const uint8_t *from[4];
        for (int j = 0; j < 4; j++) from[j] = (const uint8_t *)&px[inside(by + j, h) * w];
        for (int i = 0; i < w * 4; i++) row[i] = from[0][i] * ky[0] + from[1][i] * ky[1] + from[2][i] * ky[2] + from[3][i] * ky[3];
        uint8_t *to = (uint8_t *)&out[(size_t)y * (size_t)W];
        for (int x = 0; x < W; x++) {
            const int bx = x / k - (2 * (x % k) + 1 < k ? 2 : 1);
            const float *kx = &kern[x % k * 4], *a = &row[inside(bx, w) * 4], *b = &row[inside(bx + 1, w) * 4], *c = &row[inside(bx + 2, w) * 4], *d = &row[inside(bx + 3, w) * 4];
            for (int q = 0; q < 4; q++) {
                const float v = a[q] * kx[0] + b[q] * kx[1] + c[q] * kx[2] + d[q] * kx[3] + 0.5f;
                to[x * 4 + q] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        }
    }
    free(row);
}

/* A photograph has no outlines to follow: a cubic through its pixels, first down, then across. */
uint32_t *enlarge_photo(const uint32_t *px, int w, int h, int k) {
    const int W = w * k, H = h * k;
    uint32_t *out = malloc((size_t)W * (size_t)H * 4);
    float *kern = malloc((size_t)k * 4 * sizeof *kern);
    if (!out || !kern) { free(out); free(kern); return NULL; }
    for (int s = 0; s < k; s++) {
        float t = ((float)s + 0.5f) / (float)k - 0.5f;
        if (t < 0) t += 1;
        const float t2 = t * t, t3 = t2 * t;
        kern[s * 4] = (-t3 + 2 * t2 - t) / 2;
        kern[s * 4 + 1] = (3 * t3 - 5 * t2 + 2) / 2;
        kern[s * 4 + 2] = (-3 * t3 + 4 * t2 + t) / 2;
        kern[s * 4 + 3] = (t3 - t2) / 2;
    }
    photo_band_args all_of = { w, h, k, W, H, px, kern, out };
    share_out(((H + BAND - 1) / BAND), photo_band, &all_of);
    free(kern);
    return out;
}

/* ---- shapes with stripes along their edge ---------------------------------- */

/* The plates of the lists have thin stripes that follow their outline, and are drawn from that: the outline is
 * found first, which is smooth, and with it how far inside each point is. A point's colour is then that of the
 * pixels around it which are as far inside as it is, so it runs along the stripes and not across them. A plate
 * is of several pictures, and by a seam the outline can be in the next: where the colours do not go by the
 * outline, the way the stripes run is taken from the colours themselves. */
#define ALONG  2.2f        /* pixels, the reach along a stripe, */
#define ACROSS 0.32f       /* and across */
#define REACH  4
#define TURNS  4           /* of putting right what the pixels then differ by */

static float spline(float x) {
    x = fabsf(x);
    return x < 1 ? (4 - 6 * x * x + 3 * x * x * x) / 6 : x < 2 ? (2 - x) * (2 - x) * (2 - x) / 6 : 0;
}

typedef struct { const int w; const int h; const int k; const int W; const float *a; float *big; } depth_row_args;
static void depth_row(void *arg, int row) {
    const depth_row_args *const g = arg;
    const int w = g->w;
    const int h = g->h;
    const int k = g->k;
    const int W = g->W;
    const float *const a = g->a;
    float *const big = g->big;
    const float fy = ((float)row + 0.5f) / (float)k - 0.5f;
    const int by = (int)floorf(fy) - 1;
    for (int x = 0; x < W; x++) {
        const float fx = ((float)x + 0.5f) / (float)k - 0.5f;
        const int bx = (int)floorf(fx) - 1;
        float s = 0;
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++)
            s += spline(fy - (float)(by + j)) * spline(fx - (float)(bx + i)) * a[inside(by + j, h) * w + inside(bx + i, w)];
        big[(size_t)row * (size_t)W + (size_t)x] = s - 0.5f;
    }
}

/* How far inside each point is, in pixels of the picture; those outside are below 0. NULL if there is no outline. */
static float *depth_of(const colour *p, int w, int h, int k) {
    const int W = w * k, H = h * k;
    typedef struct { float x, y; } point;
    float *a = malloc((size_t)(w * h) * sizeof *a), *b = malloc((size_t)(w * h) * sizeof *b), *big = malloc((size_t)W * (size_t)H * sizeof *big);
    point *near = malloc((size_t)W * (size_t)H * sizeof *near);
    int found = 0;
    if (a && b && big && near) {
        static const float SOFT[3] = { 0.25f, 0.5f, 0.25f };
        for (int i = 0; i < w * h; i++) a[i] = p[i].c[3];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { float s = 0; for (int i = -1; i <= 1; i++) s += SOFT[i + 1] * a[y * w + inside(x + i, w)]; b[y * w + x] = s; }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { float s = 0; for (int i = -1; i <= 1; i++) s += SOFT[i + 1] * b[inside(y + i, h) * w + x]; a[y * w + x] = s; }
        depth_row_args all_of = { w, h, k, W, a, big };
        share_out(H, depth_row, &all_of);
        /* Where the outline passes between two points, for both; then each point asks its neighbours, there and back. */
        for (int i = 0; i < W * H; i++) near[i] = (point){ 1e6f, 1e6f };
#define FAR(i, u, v) ((near[i].x - (float)(u)) * (near[i].x - (float)(u)) + (near[i].y - (float)(v)) * (near[i].y - (float)(v)))
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int way = 0; way < 2; way++) {
            const int x2 = x + !way, y2 = y + way, i = y * W + x, j = y2 * W + x2;
            if (x2 >= W || y2 >= H || (big[i] < 0) == (big[j] < 0)) continue;
            const float t = big[i] / (big[i] - big[j]);
            const point at = { (float)x + (way ? 0 : t), (float)y + (way ? t : 0) };
            if (t * t < FAR(i, x, y)) near[i] = at;
            if ((1 - t) * (1 - t) < FAR(j, x2, y2)) near[j] = at;
            found = 1;
        }
#define ASK(dx, dy) do { const int u = x + (dx), v = y + (dy); if (u >= 0 && v >= 0 && u < W && v < H) { const int o = v * W + u; if (FAR(o, x, y) < FAR(i, x, y)) near[i] = near[o]; } } while (0)
        for (int turn = 0; found && turn < 2; turn++) {
            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) { const int i = y * W + x; ASK(-1, 0); ASK(0, -1); ASK(-1, -1); ASK(1, -1); }
                for (int x = W - 1; x >= 0; x--) { const int i = y * W + x; ASK(1, 0); }
            }
            for (int y = H - 1; y >= 0; y--) {
                for (int x = W - 1; x >= 0; x--) { const int i = y * W + x; ASK(1, 0); ASK(0, 1); ASK(1, 1); ASK(-1, 1); }
                for (int x = 0; x < W; x++) { const int i = y * W + x; ASK(-1, 0); }
            }
        }
        for (int y = 0; found && y < H; y++) for (int x = 0; x < W; x++) { const int i = y * W + x; big[i] = (big[i] < 0 ? -1 : 1) * sqrtf(FAR(i, x, y)) / (float)k; }
    }
    free(a); free(b); free(near);
    if (!found) { free(big); return NULL; }
    return big;
}

/* Which way the colours change around each pixel: xx, xy and yy, and how far that is the way the outline has it. */
typedef struct { float xx, xy, yy, true_to; } way;
static way *ways_of(const colour *p, const float *in, int w, int h) {
    way *one = calloc((size_t)(w * h), sizeof *one), *all = calloc((size_t)(w * h), sizeof *all);
    if (!one || !all) { free(one); free(all); return NULL; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int l = y * w + inside(x - 1, w), r = y * w + inside(x + 1, w), u = inside(y - 1, h) * w + x, d = inside(y + 1, h) * w + x;
        const float nx = in[r] - in[l], ny = in[d] - in[u], len = nx * nx + ny * ny + 1e-6f;
        way *o = &one[y * w + x];
        for (int c = 0; c < 4; c++) {
            const float gx = p[r].c[c] - p[l].c[c], gy = p[d].c[c] - p[u].c[c];
            o->xx += gx * gx; o->xy += gx * gy; o->yy += gy * gy;
            o->true_to += (gx * nx + gy * ny) * (gx * nx + gy * ny) / len;
        }
    }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        way *o = &all[y * w + x];
        for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
            if (x + i < 0 || y + j < 0 || x + i >= w || y + j >= h) continue;
            const way *f = &one[(y + j) * w + x + i];
            const float weight = expf(-(float)(i * i + j * j) / 3);
            o->xx += f->xx * weight; o->xy += f->xy * weight; o->yy += f->yy * weight; o->true_to += f->true_to * weight;
        }
        const float sum = o->xx + o->yy, part = sum > 1e-4f ? o->true_to / sum : 1;
        o->true_to = part > 0.9f ? 1 : part < 0.7f ? 0 : (part - 0.7f) / 0.2f;
    }
    free(one);
    return all;
}

typedef struct { const int w; const int h; const int k; const int W; const float *depth; const float *in; const way *ways; const colour *off; colour *big; } striped_row_args;
static void striped_row(void *arg, int row) {
    const striped_row_args *const g = arg;
    const int w = g->w;
    const int h = g->h;
    const int k = g->k;
    const int W = g->W;
    const float *const depth = g->depth;
    const float *const in = g->in;
    const way *const ways = g->ways;
    const colour *const off = g->off;
    colour *const big = g->big;
    const int y = (int)row;
    const float fy = ((float)y + 0.5f) / (float)k - 0.5f;
    const int cy = (int)lroundf(fy);
    for (int x = 0; x < W; x++) {
        const float fx = ((float)x + 0.5f) / (float)k - 0.5f, d = depth[y * W + x];
        const int cx = (int)lroundf(fx);
        /* The way here, between those of the four pixels around. */
        const int bx = (int)floorf(fx), by = (int)floorf(fy);
        way o = { 0 };
        for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
            const way *f = &ways[inside(by + j, h) * w + inside(bx + i, w)];
            const float weight = fabsf(1 - (float)i - (fx - (float)bx)) * fabsf(1 - (float)j - (fy - (float)by));
            o.xx += f->xx * weight; o.xy += f->xy * weight; o.yy += f->yy * weight; o.true_to += f->true_to * weight;
        }
        const float half = (o.xx - o.yy) / 2, big_part = sqrtf(half * half + o.xy * o.xy), angle = 0.5f * atan2f(o.xy, half);
        const float nx = cosf(angle), ny = sinf(angle), one_way = o.xx + o.yy > 1e-5f ? 2 * big_part / (o.xx + o.yy) : 0;
        const float along = 0.45f + (1.6f - 0.45f) * one_way * one_way;
        colour sum = { { 0 } };
        float all = 0;
        for (int j = cy - REACH; j <= cy + REACH; j++) for (int i = cx - REACH; i <= cx + REACH; i++) {
            if (i < 0 || j < 0 || i >= w || j >= h) continue;
            const float across = (in[j * w + i] - d) / ACROSS, ex = (float)i - fx, ey = (float)j - fy;
            float weight = o.true_to > 0 ? o.true_to * expf(-0.5f * (across * across + (ex * ex + ey * ey) / (ALONG * ALONG))) : 0;
            if (o.true_to < 1) {
                const float a = (ex * nx + ey * ny) / 0.42f, b = (ey * nx - ex * ny) / along;
                weight += (1 - o.true_to) * expf(-0.5f * (a * a + b * b));
            }
            weight += 1e-9f;
            for (int c = 0; c < 4; c++) sum.c[c] += off[j * w + i].c[c] * weight;
            all += weight;
        }
        colour *b = &big[y * W + x];
        for (int c = 0; c < 4; c++) b->c[c] += sum.c[c] / all;
        b->c[3] = fminf(1, fmaxf(0, b->c[3]));
        for (int c = 0; c < 3; c++) b->c[c] = fminf(b->c[3], fmaxf(0, b->c[c]));
    }
}

uint32_t *enlarge_striped(const uint32_t *px, int w, int h, int k) {
    const int n = w * h, W = w * k, H = h * k;
    uint32_t *out = malloc((size_t)W * (size_t)H * 4);
    colour *p = malloc((size_t)n * sizeof *p), *off = malloc((size_t)n * sizeof *off), *big = calloc((size_t)W * (size_t)H, sizeof *big);
    float *in = malloc((size_t)n * sizeof *in);
    if (p) for (int i = 0; i < n; i++) p[i] = colour_of(px[i]);
    float *depth = p ? depth_of(p, w, h, k) : NULL;
    if (!out || !p || !off || !big || !in || !depth) { free(out); free(p); free(off); free(big); free(in); free(depth); return enlarge(px, w, h, k); }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int at = (y * k + k / 2) * W + x * k + k / 2;
        in[y * w + x] = (depth[at] + depth[at - 1] + depth[at - W] + depth[at - W - 1]) / 4;
    }
    memcpy(off, p, (size_t)n * sizeof *p);
    way *const ways = ways_of(p, in, w, h);
    if (!ways) { free(out); free(p); free(off); free(big); free(in); free(depth); return enlarge(px, w, h, k); }
    for (int turn = 0; turn < TURNS; turn++) {
        striped_row_args all_of = { w, h, k, W, depth, in, ways, off, big };
        share_out(H, striped_row, &all_of);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            colour is = { { 0 } };
            for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) for (int c = 0; c < 4; c++) is.c[c] += big[(y * k + j) * W + x * k + i].c[c];
            for (int c = 0; c < 4; c++) off[y * w + x].c[c] = p[y * w + x].c[c] - is.c[c] / (float)(k * k);
        }
    }
    for (int i = 0; i < W * H; i++) {
        const colour c = big[i];
        uint32_t o = (uint32_t)(c.c[3] * 255 + 0.5f) << 24;
        if (c.c[3] > 0.002f) for (int q = 0; q < 3; q++) o |= (uint32_t)(fminf(1, c.c[q] / c.c[3]) * 255 + 0.5f) << (8 * q);
        out[i] = o;
    }
    free(p); free(off); free(big); free(in); free(depth); free(ways);
    return out;
}
