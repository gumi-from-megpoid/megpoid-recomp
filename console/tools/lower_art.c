/* Draws the letters and shapes of the 3DS version's lower screen, once, when that is built: tools/3ds.sh runs it.
 *   lower_art <fonts folder> <lower_text.h> <lower_chars.txt> <out.c>
 * All of them are only coverage, a byte a pixel; the colours come later (console/3ds/lower_draw.c). Nothing is the game's. */
#include <math.h>
#include <plutovg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <plutovg-stb-truetype.h>

static uint8_t *g_bytes;
static size_t g_n, g_room;
static size_t keep(const uint8_t *p, size_t n) {
    if (g_n + n > g_room && !(g_bytes = realloc(g_bytes, g_room = (g_n + n) * 2))) abort();
    memcpy(g_bytes + g_n, p, n);
    g_n += n;
    return g_n - n;
}

static char *whole(const char *path, long *size) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    char *p = malloc((size_t)n + 1);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) exit(1);
    p[n] = 0;
    fclose(f);
    if (size) *size = n;
    return p;
}

/* ---- letters */
static uint8_t g_want[0x10000];
static void want(const char *s) {
    for (const uint8_t *p = (const uint8_t *)s; *p; ) {
        uint32_t c = *p++;
        const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3Fu >> more;
        for (int i = 0; i < more; i++) c = c << 6 | (*p++ & 63);
        if (c >= ' ' && c < 0x10000) g_want[c] = 1;
    }
}

static void font(FILE *out, const char *name, const char *file, float size) {
    char *data = whole(file, NULL);
    stbtt_fontinfo f;
    if (!stbtt_InitFont(&f, (uint8_t *)data, 0)) exit(1);
    const float k = stbtt_ScaleForMappingEmToPixels(&f, size);
    int n = 0;
    fprintf(out, "static const art_glyph %s[] = {\n", name);
    for (int c = ' '; c < 0x10000; c++) {
        if (!g_want[c]) continue;
        const int g = stbtt_FindGlyphIndex(&f, c);
        if (!g) { fprintf(stderr, "lower_art: the font has no U+%04X\n", c); continue; }
        int x0, y0, x1, y1, advance, left;
        stbtt_GetGlyphHMetrics(&f, g, &advance, &left);
        stbtt_GetGlyphBitmapBox(&f, g, k, k, &x0, &y0, &x1, &y1);
        const int w = x1 - x0, h = y1 - y0;
        uint8_t *px = calloc(1, (size_t)(w * h + 1));
        if (w && h) stbtt_MakeGlyphBitmap(&f, px, w, h, w, k, k, g);
        fprintf(out, "    { 0x%04X, %d, %d, %d, %d, %d, %zu },\n", c, x0, y0, w, h, (int)lroundf((float)advance * k * 8), keep(px, (size_t)(w * h)));
        free(px);
        n++;
    }
    fprintf(out, "};\n#define %s_COUNT %d\n", name, n);
    free(data);
}

/* ---- shapes, in a square of 100 */
typedef void (*drawer)(plutovg_canvas_t *c, float w, float h);
static void shape(FILE *out, const char *name, int w, int h, drawer d) {
    plutovg_surface_t *s = plutovg_surface_create(w, h);
    plutovg_canvas_t *c = plutovg_canvas_create(s);
    plutovg_canvas_set_rgba(c, 1, 1, 1, 1);
    plutovg_canvas_set_line_cap(c, PLUTOVG_LINE_CAP_ROUND);
    plutovg_canvas_set_line_join(c, PLUTOVG_LINE_JOIN_ROUND);
    d(c, (float)w, (float)h);
    uint8_t *px = malloc((size_t)(w * h));
    const uint8_t *from = plutovg_surface_get_data(s);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) px[y * w + x] = from[y * plutovg_surface_get_stride(s) + x * 4 + 3];
    fprintf(out, "    { \"%s\", %d, %d, %zu },\n", name, w, h, keep(px, (size_t)(w * h)));
    free(px);
    plutovg_canvas_destroy(c);
    plutovg_surface_destroy(s);
}

static void heart_path(plutovg_canvas_t *c, float x, float y, float w, float h) {
    const float m = x + w / 2;
    plutovg_canvas_move_to(c, m, y + h);
    plutovg_canvas_cubic_to(c, x + w * .30f, y + h * .84f, x, y + h * .62f, x, y + h * .32f);
    plutovg_canvas_cubic_to(c, x, y + h * .10f, x + w * .13f, y, x + w * .27f, y);
    plutovg_canvas_cubic_to(c, x + w * .38f, y, x + w * .46f, y + h * .06f, m, y + h * .19f);
    plutovg_canvas_cubic_to(c, x + w * .54f, y + h * .06f, x + w * .62f, y, x + w * .73f, y);
    plutovg_canvas_cubic_to(c, x + w * .87f, y, x + w, y + h * .10f, x + w, y + h * .32f);
    plutovg_canvas_cubic_to(c, x + w, y + h * .62f, x + w * .70f, y + h * .84f, m, y + h);
    plutovg_canvas_close_path(c);
}
/* The game's button: a long pill that ends in a heart, which leans. Its rims are the same, smaller. */
static float g_in;
static void take_off(plutovg_canvas_t *c, float by) {
    if (by <= 0) return;
    plutovg_canvas_set_operator(c, PLUTOVG_OPERATOR_DST_OUT);
    plutovg_canvas_set_line_width(c, by * 2);
}
static void pill(plutovg_canvas_t *c, float w, float h, int cut) {
    const float ph = h * .58f, hw = h * 1.08f;
    plutovg_canvas_new_path(c);
    plutovg_canvas_round_rect(c, 0, h * .22f, w - hw * .45f, ph, ph / 2, ph / 2);
    if (cut) plutovg_canvas_stroke(c); else plutovg_canvas_fill(c);
}
static void hearts(plutovg_canvas_t *c, float w, float h, int cut) {
    const float hw = h * 1.08f;
    plutovg_canvas_save(c);
    plutovg_canvas_translate(c, w - hw * .53f, h * .5f);
    plutovg_canvas_rotate(c, .16f);
    plutovg_canvas_scale(c, .93f, .93f);
    plutovg_canvas_new_path(c);
    heart_path(c, -hw / 2, -h * .5f, hw, h);
    if (cut) plutovg_canvas_stroke(c); else plutovg_canvas_fill(c);
    plutovg_canvas_restore(c);
}
static void heart_button(plutovg_canvas_t *c, float w, float h) {
    /* Each of the two gets smaller by itself; what one took from the other is put back by drawing them apart. */
    plutovg_surface_t *s[2];
    for (int i = 0; i < 2; i++) {
        s[i] = plutovg_surface_create((int)w, (int)h);
        plutovg_canvas_t *k = plutovg_canvas_create(s[i]);
        plutovg_canvas_set_rgba(k, 1, 1, 1, 1);
        plutovg_canvas_set_line_join(k, PLUTOVG_LINE_JOIN_ROUND);
        (i ? hearts : pill)(k, w, h, 0);
        if (g_in > 0) { take_off(k, g_in); (i ? hearts : pill)(k, w, h, 1); }
        plutovg_canvas_destroy(k);
        plutovg_canvas_set_texture(c, s[i], PLUTOVG_TEXTURE_TYPE_PLAIN, 1, NULL);
        plutovg_canvas_new_path(c);
        plutovg_canvas_rect(c, 0, 0, w, h);
        plutovg_canvas_fill(c);
        plutovg_surface_destroy(s[i]);
    }
}
static void heart(plutovg_canvas_t *c, float w, float h) { plutovg_canvas_new_path(c); heart_path(c, w * .03f, h * .05f, w * .94f, h * .92f); plutovg_canvas_fill(c); }

static void circle(plutovg_canvas_t *c, float w, float h) { plutovg_canvas_set_line_width(c, w * .13f); plutovg_canvas_circle(c, w / 2, h / 2, w * .36f); plutovg_canvas_stroke(c); }
static void cross(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_set_line_width(c, w * .14f);
    plutovg_canvas_move_to(c, w * .2f, h * .2f); plutovg_canvas_line_to(c, w * .8f, h * .8f);
    plutovg_canvas_move_to(c, w * .8f, h * .2f); plutovg_canvas_line_to(c, w * .2f, h * .8f);
    plutovg_canvas_stroke(c);
}
static void square(plutovg_canvas_t *c, float w, float h) { plutovg_canvas_set_line_width(c, w * .13f); plutovg_canvas_rect(c, w * .19f, h * .19f, w * .62f, h * .62f); plutovg_canvas_stroke(c); }
static void triangle(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_set_line_width(c, w * .13f);
    plutovg_canvas_move_to(c, w * .5f, h * .15f); plutovg_canvas_line_to(c, w * .87f, h * .77f); plutovg_canvas_line_to(c, w * .13f, h * .77f);
    plutovg_canvas_close_path(c);
    plutovg_canvas_stroke(c);
}
static float g_turn;
static void arrow(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_translate(c, w / 2, h / 2);
    plutovg_canvas_rotate(c, g_turn * (float)M_PI / 2);
    plutovg_canvas_scale(c, w / 100, h / 100);
    plutovg_canvas_move_to(c, 42, 0); plutovg_canvas_line_to(c, 4, -36); plutovg_canvas_line_to(c, 4, -14); plutovg_canvas_line_to(c, -38, -14);
    plutovg_canvas_line_to(c, -38, 14); plutovg_canvas_line_to(c, 4, 14); plutovg_canvas_line_to(c, 4, 36);
    plutovg_canvas_close_path(c);
    plutovg_canvas_fill_preserve(c);
    plutovg_canvas_set_line_width(c, 8);
    plutovg_canvas_stroke(c);
}
static void point(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_translate(c, w / 2, h / 2);
    plutovg_canvas_rotate(c, g_turn * (float)M_PI / 2);
    plutovg_canvas_scale(c, w / 100, h / 100);
    plutovg_canvas_move_to(c, 30, 0); plutovg_canvas_line_to(c, -22, -34); plutovg_canvas_line_to(c, -22, 34);
    plutovg_canvas_close_path(c);
    plutovg_canvas_fill_preserve(c);
    plutovg_canvas_set_line_width(c, 16);
    plutovg_canvas_stroke(c);
}
static void star(plutovg_canvas_t *c, float w, float h) {
    for (int i = 0; i < 10; i++) {
        const float a = (float)i * (float)M_PI / 5 - (float)M_PI / 2, r = i % 2 ? .24f : .47f;
        (i ? plutovg_canvas_line_to : plutovg_canvas_move_to)(c, w * .5f + cosf(a) * r * w, h * .53f + sinf(a) * r * h);
    }
    plutovg_canvas_close_path(c);
    plutovg_canvas_fill(c);
}
static void note(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_scale(c, w / 100, h / 100);
    plutovg_canvas_ellipse(c, 28, 78, 19, 14); plutovg_canvas_ellipse(c, 74, 68, 19, 14);
    plutovg_canvas_fill(c);
    plutovg_canvas_set_line_width(c, 9);
    plutovg_canvas_move_to(c, 43, 76); plutovg_canvas_line_to(c, 43, 20); plutovg_canvas_line_to(c, 89, 10); plutovg_canvas_line_to(c, 89, 66);
    plutovg_canvas_stroke(c);
    plutovg_canvas_set_line_width(c, 16);
    plutovg_canvas_move_to(c, 45, 28); plutovg_canvas_line_to(c, 87, 19);
    plutovg_canvas_stroke(c);
}
static void lock(plutovg_canvas_t *c, float w, float h) {
    plutovg_canvas_scale(c, w / 100, h / 100);
    plutovg_canvas_round_rect(c, 16, 44, 68, 48, 10, 10);
    plutovg_canvas_fill(c);
    plutovg_canvas_set_line_width(c, 12);
    plutovg_canvas_move_to(c, 30, 46); plutovg_canvas_line_to(c, 30, 32);
    plutovg_canvas_cubic_to(c, 30, 4, 70, 4, 70, 32); plutovg_canvas_line_to(c, 70, 46);
    plutovg_canvas_stroke(c);
}
static void sparkle(plutovg_canvas_t *c, float w, float h) {
    const float m = w / 2, n = h / 2;
    plutovg_canvas_move_to(c, m, 0);
    plutovg_canvas_quad_to(c, m, n, w, n); plutovg_canvas_quad_to(c, m, n, m, h); plutovg_canvas_quad_to(c, m, n, 0, n); plutovg_canvas_quad_to(c, m, n, m, 0);
    plutovg_canvas_close_path(c);
    plutovg_canvas_fill(c);
}

int main(int argc, char **argv) {
    if (argc != 5) { fprintf(stderr, "lower_art <fonts> <lower_text.h> <lower_chars.txt> <out.c>\n"); return 2; }
    char bold[1024], extra[1024], ascii[96];
    snprintf(bold, sizeof bold, "%s/MPLUSRounded1c-Bold.ttf", argv[1]);
    snprintf(extra, sizeof extra, "%s/MPLUSRounded1c-ExtraBold.ttf", argv[1]);
    for (int i = 0; i < 95; i++) ascii[i] = (char)(' ' + i);
    ascii[95] = 0;
    want(ascii); want(whole(argv[2], NULL)); want(whole(argv[3], NULL));
    FILE *out = fopen(argv[4], "w");
    if (!out) { perror(argv[4]); return 1; }
    fprintf(out, "/* Made by console/tools/lower_art.c. */\n#include \"lower_draw.h\"\n");
    font(out, "OF_SMALL", bold, 11);
    font(out, "OF_MIDDLE", bold, 14);
    font(out, "OF_LARGE", extra, 19);
    memset(g_want, 0, sizeof g_want);
    want("0123456789,.%-/ ");
    font(out, "OF_DIGITS", extra, 28);
    fprintf(out, "const art_font ART_FONT[4] = { { OF_SMALL, OF_SMALL_COUNT, 11 }, { OF_MIDDLE, OF_MIDDLE_COUNT, 14 }, { OF_LARGE, OF_LARGE_COUNT, 19 }, { OF_DIGITS, OF_DIGITS_COUNT, 28 } };\n");

    /* In the order of lower_draw.h. */
    fprintf(out, "const art_shape ART_SHAPE[] = {\n");
    static const struct { int w, h; } BUTTON[2] = { { 150, 44 }, { 112, 52 } };
    for (int b = 0; b < 2; b++) for (int i = 0; i < 3; i++) { g_in = (float[]){ 0, 2.2f, 4.6f }[i]; shape(out, "button", BUTTON[b].w, BUTTON[b].h, heart_button); }
    static const int SIZE[3] = { 14, 22, 52 };
    for (int s = 0; s < 3; s++) {
        const int n = SIZE[s];
        shape(out, "circle", n, n, circle); shape(out, "cross", n, n, cross); shape(out, "square", n, n, square); shape(out, "triangle", n, n, triangle);
        for (int t = 0; t < 4; t++) { g_turn = (float)t; shape(out, "arrow", n, n, arrow); }
    }
    for (int t = 0; t < 4; t++) { g_turn = (float)t; shape(out, "point", 22, 22, point); }
    shape(out, "star", 12, 12, star); shape(out, "star", 28, 28, star);
    shape(out, "note", 24, 24, note); shape(out, "note", 64, 64, note);
    shape(out, "lock", 14, 14, lock); shape(out, "lock", 48, 48, lock);
    shape(out, "heart", 16, 15, heart); shape(out, "heart", 90, 82, heart);
    shape(out, "sparkle", 13, 13, sparkle);
    fprintf(out, "};\n");

    fprintf(out, "const uint8_t ART_PIXELS[] = {");
    for (size_t i = 0; i < g_n; i++) fprintf(out, "%s%d,", i % 40 ? "" : "\n", g_bytes[i]);
    fprintf(out, "\n};\n");
    if (fclose(out)) return 1;
    printf("the lower screen's letters and shapes: %zu KB\n", g_n / 1024);
    return 0;
}
