/* The PSP's menu pictures are flat colours with an edge of mixed pixels between them. Each pixel is
 * taken apart into the two colours it is a mix of and how much there is of each. Those amounts are
 * smooth surfaces, whatever the colours are: enlarged, the line where two of them are equal is the
 * outline of the shape, and it is drawn there, sharp. What changes slowly inside a shape, a
 * gradient or a glow, comes from the colours around. */
#include "enlarge.h"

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

uint32_t *enlarge(const uint32_t *px, int w, int h, int k) {
    const int n = w * h, W = w * k, H = h * k;
    colour pal[MOST];
    colour *p = malloc((size_t)n * sizeof *p);
    uint8_t *pure = calloc((size_t)n, 1);
    float *part = calloc((size_t)n * MOST, sizeof *part);        /* of each colour, in each pixel */
    uint32_t *out = malloc((size_t)W * (size_t)H * 4);
    float *kern = malloc((size_t)k * 4 * sizeof *kern);
    float *row = malloc((size_t)w * MOST * sizeof *row);
    if (!p || !pure || !part || !out || !kern || !row) { free(p); free(pure); free(part); free(kern); free(row); free(out); return NULL; }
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
    for (int y = 0; y < H; y++) {
        const int sy = y % k, by = y / k - ((sy * 2 + 1 < k) ? 2 : 1);
        const float *ky = &kern[sy * 4];
        memset(row, 0, (size_t)w * MOST * sizeof *row);
        for (int j = 0; j < 4; j++) {
            const float *from = &part[inside(by + j, h) * w * MOST];
            for (int i = 0; i < w * MOST; i++) row[i] += from[i] * ky[j];
        }
        for (int x = 0; x < W; x++) {
            const int sx = x % k, bx = x / k - ((sx * 2 + 1 < k) ? 2 : 1);
            const float *kx = &kern[sx * 4];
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
                        const float m = part[at * MOST + c], m2 = m * m, weight = m2 * m2 * m2 * fabsf(ky[j] * kx[i]);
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
    free(p); free(pure); free(part); free(kern); free(row);
    return out;
}
