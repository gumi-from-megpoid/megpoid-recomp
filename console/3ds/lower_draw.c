#include "lower_draw.h"
#include "lower_sjis.h"
#include <math.h>
#include <string.h>

uint8_t draw_canvas[LOWER_W * LOWER_H * 3];
area draw_clip = { 0, 0, LOWER_W, LOWER_H };

static inline uint8_t *at(int x, int y) { return draw_canvas + (x * LOWER_H + LOWER_H - 1 - y) * 3; }
static inline void put(uint8_t *p, uint32_t c, int a) {
    if (a >= 256) { p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = (uint8_t)(c >> 16); return; }
    p[0] = (uint8_t)(p[0] + (((int)(c & 255) - p[0]) * a >> 8));
    p[1] = (uint8_t)(p[1] + (((int)(c >> 8 & 255) - p[1]) * a >> 8));
    p[2] = (uint8_t)(p[2] + (((int)(c >> 16 & 255) - p[2]) * a >> 8));
}

/* What is left of it inside the clip: 0 if nothing. */
static int cut(int *x0, int *y0, int *x1, int *y1) {
    const area k = draw_clip;
    if (*x0 < k.x) *x0 = k.x;
    if (*y0 < k.y) *y0 = k.y;
    if (*x1 > k.x + k.w) *x1 = k.x + k.w;
    if (*y1 > k.y + k.h) *y1 = k.y + k.h;
    return *x0 < *x1 && *y0 < *y1;
}

uint32_t draw_mix(uint32_t a, uint32_t b, int part) {
    uint32_t c = 0;
    for (int s = 0; s < 24; s += 8) { const int p = (int)(a >> s & 255), q = (int)(b >> s & 255); c |= (uint32_t)(p + ((q - p) * part >> 8)) << s; }
    return c;
}

void draw_box(int x, int y, int w, int h, uint32_t c, int a) {
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (!cut(&x0, &y0, &x1, &y1)) return;
    for (int i = x0; i < x1; i++) { uint8_t *p = at(i, y1 - 1); for (int j = y0; j < y1; j++, p += 3) put(p, c, a); }
}

void draw_round(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom, int a) {
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (!cut(&x0, &y0, &x1, &y1)) return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    uint32_t row[LOWER_H];
    for (int j = y0; j < y1; j++) row[j] = top == bottom ? top : draw_mix(top, bottom, (j - y) * 256 / (h > 1 ? h - 1 : 1));
    for (int i = x0; i < x1; i++) {
        const int side = i < x + r ? x + r - i : i >= x + w - r ? i - (x + w - r) + 1 : 0;
        uint8_t *p = at(i, y1 - 1);
        for (int j = y1 - 1; j >= y0; j--, p += 3) {
            int k = a;
            if (side) {
                const int up = j < y + r ? y + r - j : j >= y + h - r ? j - (y + h - r) + 1 : 0;
                if (up) {
                    const float dx = (float)side - .5f, dy = (float)up - .5f, in = (float)r - sqrtf(dx * dx + dy * dy) + .5f;
                    if (in <= 0) continue;
                    if (in < 1) k = (int)((float)a * in);
                }
            }
            put(p, row[j], k);
        }
    }
}

void draw_dot(int x, int y, int d, uint32_t c, int a) { draw_round(x, y, d, d, d / 2 + (d & 1), c, c, a); }

void draw_slant(int x, int y, int w, int h, int lean, uint32_t c, int a) {
    for (int j = 0; j < h; j++) {
        const int off = lean * j * 256 / h;             /* its place in 1/256 of a pixel, for a smooth edge */
        draw_box(x + (off >> 8), y + j, 1, 1, c, a * (256 - (off & 255)) >> 8);
        draw_box(x + (off >> 8) + 1, y + j, w - (off >> 8) - 1, 1, c, a);
    }
}

static void draw_mask(const uint8_t *px, int w, int h, int x, int y, uint32_t c, int a) {
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (!cut(&x0, &y0, &x1, &y1)) return;
    for (int i = x0; i < x1; i++) {
        uint8_t *p = at(i, y1 - 1);
        const uint8_t *m = px + (y1 - 1 - y) * w + i - x;
        for (int j = y0; j < y1; j++, p += 3, m -= w) if (*m) put(p, c, (*m + (*m >> 7)) * a >> 8);
    }
}
void draw_shape(int shape, int x, int y, uint32_t c, int a) { const art_shape *s = &ART_SHAPE[shape]; draw_mask(ART_PIXELS + s->at, s->w, s->h, x, y, c, a); }
void draw_shape_middle(int shape, int x, int y, uint32_t c, int a) { draw_shape(shape, x - ART_SHAPE[shape].w / 2, y - ART_SHAPE[shape].h / 2, c, a); }
void draw_logo(int small, int x, int y) {
    const art_picture *s = &ART_LOGO[small];
    int x0 = x, y0 = y, x1 = x + s->w, y1 = y + s->h;
    if (!cut(&x0, &y0, &x1, &y1)) return;
    for (int i = x0; i < x1; i++) {
        uint8_t *p = at(i, y1 - 1);
        const uint8_t *m = ART_PIXELS + s->at + ((y1 - 1 - y) * s->w + i - x) * 4;
        for (int j = y0; j < y1; j++, p += 3, m -= s->w * 4) for (int k = 0; k < 3; k++) p[k] = (uint8_t)(m[k] + p[k] * (255 - m[3]) / 255);
    }
}

/* ---- text */
static uint32_t next(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3Fu >> more;
    for (int i = 0; i < more && *p; i++) c = c << 6 | (*p++ & 63);
    *s = (const char *)p;
    return c;
}
static const art_glyph *glyph(int font, uint32_t c) {
    const art_font *f = &ART_FONT[font];
    int low = 0, high = f->count;
    while (low < high) { const int m = (low + high) / 2; if (f->glyph[m].code < c) low = m + 1; else high = m; }
    return low < f->count && f->glyph[low].code == c ? &f->glyph[low] : NULL;
}
static int width8(int font, const char *s) {
    int w = 0;
    while (*s) { const art_glyph *g = glyph(font, next(&s)); if (g) w += g->advance; }
    return w;
}
int text_width(int font, const char *s) { return (width8(font, s) + 7) / 8; }

static void line(int font, const char *s, int x, int y, int most, uint32_t c, int cutting) {
    const int base = y + ART_FONT[font].size, dots = cutting ? width8(font, "...") : 0;
    int pen = x * 8;
    while (*s) {
        const art_glyph *g = glyph(font, next(&s));
        if (!g) continue;
        if (cutting && pen + g->advance + dots > (x + most) * 8) { s = "..."; cutting = 0; continue; }
        draw_mask(ART_PIXELS + g->at, g->w, g->h, ((pen + 4) >> 3) + g->x, base + g->y, c, 256);
        pen += g->advance;
    }
}
static int placed(int font, const char *s, int x, int most, int side, int *cutting) {
    int w = text_width(font, s);
    *cutting = w > most;
    if (w > most) w = most;
    return side == AT_MIDDLE ? x - w / 2 : side == AT_RIGHT ? x - w : x;
}
void draw_text(int font, const char *s, int x, int y, int most, int side, uint32_t c) {
    int cutting;
    x = placed(font, s, x, most, side, &cutting);
    line(font, s, x, y, most, c, cutting);
}
void draw_rimmed(int font, const char *s, int x, int y, int most, int side, uint32_t c, uint32_t rim) {
    static const int8_t OFF[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
    int cutting;
    x = placed(font, s, x, most, side, &cutting);
    for (int i = 0; i < 8; i++) line(font, s, x + OFF[i][0], y + OFF[i][1], most, rim, cutting);
    line(font, s, x, y, most, c, cutting);
}

void text_from_sjis(const char *from, char *to, int size) {
    const uint8_t *p = (const uint8_t *)from;
    int n = 0;
    while (*p && n + 4 < size) {
        uint32_t c = *p++;
        if (c >= 0x81 && !(c >= 0xA1 && c <= 0xDF)) {
            if (!*p) break;
            const uint32_t code = c << 8 | *p++;
            int low = 0, high = (int)(sizeof SJIS / sizeof *SJIS);
            while (low < high) { const int m = (low + high) / 2; if (SJIS[m][0] < code) low = m + 1; else high = m; }
            if (low == (int)(sizeof SJIS / sizeof *SJIS) || SJIS[low][0] != code) continue;
            c = SJIS[low][1];
        } else if (c >= 0x80 || c < ' ') continue;
        if (c < 0x80) to[n++] = (char)c;
        else if (c < 0x800) { to[n++] = (char)(0xC0 | c >> 6); to[n++] = (char)(0x80 | (c & 63)); }
        else { to[n++] = (char)(0xE0 | c >> 12); to[n++] = (char)(0x80 | (c >> 6 & 63)); to[n++] = (char)(0x80 | (c & 63)); }
    }
    to[n] = 0;
}
