/* The game's pictures with English on them (src/text/pictures.tsv), for a console: drawn here by src/host/art.c, and kept
 * as what is to change in the game's own, in its own colours. So a console draws them as it draws the others.
 *     pictures <USRDIR> <out.s> [<folder for pictures to look at>]
 * What comes out: for each picture what tells it apart (console/ps2/english.h) and its bytes, and a list of pieces: 0nnnnnnn nnnnnnnn as the game's own are;
 * 10nnnnnn v: n + 1 times v; 11nnnnnn: n + 1 that follow. Of what: bytes, or whole pixels of a picture of 32 bits. */
#include "../../src/host/art.c"
#include "../ps2/english.h"
#include <stdio.h>

/* what art.c asks of the rest of the program */
int settings_get(setting s) { return s == SET_LANGUAGE; }
int text_english(void) { return 1; }
uint64_t text_hash(const void *p, uint32_t n) { uint64_t h = 0xCBF29CE484222325u; for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 0x100000001B3u; return h; }
text_box *text_box_at(uint32_t data) { (void)data; return NULL; }
unsigned mods_changes(void) { return 0; }
char *mods_texture(uint32_t data, uint32_t bytes) { (void)data; (void)bytes; return NULL; }
void mods_dump(uint32_t data, uint32_t bytes, const uint32_t *px, int w, int h) { (void)data; (void)bytes; (void)px; (void)w; (void)h; }
const char *lyric_find(uint64_t key, uint32_t bytes) { (void)key; (void)bytes; return NULL; }
input_sign input_sign_of(input_button b) { (void)b; return (input_sign){ 0 }; }
input_kind_t input_kind(void) { return 0; }
unsigned input_changes(void) { return 0; }
void *psp_mem_ptr(uint32_t a, uint32_t n) { (void)a; (void)n; return NULL; }

#define LABEL_COUNT (sizeof LABELS / sizeof *LABELS)
static int g_done[LABEL_COUNT];
static FILE *g_out;
static uint32_t g_at;
static struct { uint32_t sum, all, at, unit; } g_swap[LABEL_COUNT];
static const char *g_look;
static double g_worst;

static uint32_t le(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static void put(uint8_t b) { fprintf(g_out, g_at++ % 32 ? ",%u" : "\n\t.byte %u", b); }

static void pack(const uint8_t *was, const uint8_t *now, uint32_t n, uint32_t u) {      /* n units of u bytes */
    uint32_t held = 0, i = 0;
    #define ONE(q) for (uint32_t z = 0; z < u; z++) put(now[(q) * u + z])
    #define LET_GO() do { if (held) { put((uint8_t)(0xC0 | (held - 1))); for (uint32_t q = i - held; q < i; q++) ONE(q); held = 0; } } while (0)
    while (i < n) {
        uint32_t same = 0, run = 1;
        while (i + same < n && same < 0x7FFF && !memcmp(was + (i + same) * u, now + (i + same) * u, u)) same++;
        while (i + run < n && run < 64 && !memcmp(now + (i + run) * u, now + i * u, u)) run++;
        if (same > 2 && same >= run) { LET_GO(); put((uint8_t)(same >> 8)); put((uint8_t)same); i += same; continue; }
        if (run > 2 || (u > 1 && run > 1)) { LET_GO(); put((uint8_t)(0x80 | (run - 1))); ONE(i); i += run; continue; }
        if (held == 64) LET_GO();
        held++; i++;
    }
    LET_GO();
    #undef LET_GO
    #undef ONE
}

static void picture(const uint8_t *px, uint32_t bytes, int row, int w, int h, int bits, int swizzled, const uint32_t *colours, int which) {
    const int k = 8;
    uint32_t *plain = malloc((size_t)(w * h) * 4);
    uint32_t *place = malloc((size_t)(w * h) * 4);          /* of a pixel's byte */
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const int b = x * bits / 8;
        place[y * w + x] = (uint32_t)(swizzled ? y / 8 * 8 * row + b / 16 * 128 + y % 8 * 16 + b % 16 : y * row + b);
        const uint8_t v = px[place[y * w + x]];
        plain[y * w + x] = bits == 32 ? le(px + place[y * w + x], 4) : colours[bits == 8 ? v : x & 1 ? v >> 4 : v & 15];
    }
    art_job *j = calloc(1, sizeof *j);
    *j = (art_job){ .kind = JOB_LABEL, .w = w, .h = h, .label = &LABELS[which] };
    j->px = malloc((size_t)(w * h) * 4);
    memcpy(j->px, plain, (size_t)(w * h) * 4);
    atomic_store(&g_scale, k);
    int ow, oh;
    uint32_t *large = art_make(j, &ow, &oh);
    const int by = ow / w;
    /* the parts that are written anew */
    uint8_t *in = calloc((size_t)(w * h), 1);
    const char *s = LABELS[which].english;
    if (*s != '[') memset(in, 1, (size_t)(w * h));
    while (*s == '[') {
        char *end = (char *)s;
        int at[4] = { 0, w, 0, h };
        for (int i = 0; i < 4 && *end != ']'; i++) at[i] = (int)strtol(end + 1, &end, 10);
        for (int y = at[2]; y < at[3] && y < h; y++) for (int x = at[0]; x < at[1] && x < w; x++) in[y * w + x] = 1;
        s = end + 1 + strcspn(end + 1, "[");
    }
    uint8_t *now = malloc(bytes);
    memcpy(now, px, bytes);
    double wrong = 0; int count = 0;
    for (int i = 0; i < w * h; i++) {
        if (!in[i]) continue;
        uint32_t sum[4] = { 0 };
        for (int y = 0; y < by; y++) for (int x = 0; x < by; x++) {
            const uint32_t p = large[(i / w * by + y) * ow + i % w * by + x], a = p >> 24;
            sum[3] += a;
            for (int c = 0; c < 3; c++) sum[c] += (p >> c * 8 & 255) * a;
        }
        const int alpha = (int)(sum[3] / (uint32_t)(by * by));
        int is[3];
        for (int c = 0; c < 3; c++) is[c] = sum[3] ? (int)(sum[c] / sum[3]) : 0;
        if (bits == 32) { const uint32_t v = (uint32_t)alpha << 24 | (uint32_t)is[2] << 16 | (uint32_t)is[1] << 8 | (uint32_t)is[0]; for (int z = 0; z < 4; z++) now[place[i] + (uint32_t)z] = (uint8_t)(v >> z * 8); plain[i] = v; continue; }
        int best = 0; long least = -1;
        for (int q = 0; q < 1 << bits; q++) {
            const int a = (int)(colours[q] >> 24);
            long d = 3L * (a - alpha) * (a - alpha) * 255;
            for (int c = 0; c < 3; c++) { const int e = (int)(colours[q] >> c * 8 & 255) - is[c]; d += (long)e * e * (alpha < a ? alpha : a); }
            if (least < 0 || d < least) { least = d; best = q; }
        }
        wrong += (double)least / 255; count++;
        uint8_t *to = &now[place[i]];
        if (bits == 8) *to = (uint8_t)best; else *to = (uint8_t)(i % w & 1 ? (*to & 15) | best << 4 : (*to & 0xF0) | best);
        plain[i] = colours[best];
    }
    wrong = sqrt(wrong / (count ? count : 1) / 3);
    if (wrong > g_worst) g_worst = wrong;
    g_swap[which].at = g_at;
    g_swap[which].unit = bits == 32 ? 4 : 1;
    g_swap[which].sum = look((const uint32_t *)(const void *)px, bytes, 32);
    g_swap[which].all = look((const uint32_t *)(const void *)px, bytes, ~0u);
    pack(px, now, bits == 32 ? bytes / 4 : bytes, bits == 32 ? 4 : 1);
    printf("%016llx %3dx%-3d %d bits%s: %5u bytes, colours off by %.1f\n", (unsigned long long)LABELS[which].key, w, h, bits, swizzled ? " swizzled" : "", g_at - g_swap[which].at, wrong);
    if (g_look) { char path[1200]; snprintf(path, sizeof path, "%s/%016llx.png", g_look, (unsigned long long)LABELS[which].key); art_save(path, plain, w, h); }
    free(now); free(in); free(large); free(plain); free(place);
    g_done[which] = 1;
}

/* A GIM file: where its pixels and its colours are. */
static void gim(const uint8_t *d, size_t n) {
    const uint8_t *px = NULL, *pal = NULL;
    int w = 0, h = 0, bits = 0, order = 0, format = 0;
    uint32_t bytes = 0, many = 0;
    for (size_t p = 16; p + 16 <= n; ) {
        const uint32_t kind = le(d + p, 2), size = le(d + p + 4, 4), next = le(d + p + 8, 4), data = le(d + p + 12, 4);
        if (kind == 2 || kind == 3) { p += data ? data : 16; continue; }
        if ((kind != 4 && kind != 5) || p + data + 0x40 > n) break;
        const uint8_t *q = d + p + data;
        const uint32_t at = le(q + 0x1C, 4);
        if (kind == 4) {
            w = (int)le(q + 8, 2); h = (int)le(q + 10, 2); bits = (int)le(q + 12, 2); order = (int)le(q + 6, 2);
            const uint32_t across = le(q + 14, 2), down = le(q + 16, 2);
            if (!across || !down) return;
            bytes = (((uint32_t)(w * bits) + 7) / 8 + across - 1) / across * across * (((uint32_t)h + down - 1) / down * down);
            px = q + at;
            if (px + bytes > d + n) return;
        } else { pal = q + at; format = (int)le(q + 4, 2); many = le(q + 8, 2); }
        (void)next;
        if (!size) break;
        p += size;
        if (px && (pal || bits == 32)) break;
    }
    if (!px || (!pal && bits != 32) || (bits != 4 && bits != 8 && bits != 32)) return;
    for (size_t i = 0; i < LABEL_COUNT; i++) {
        if (g_done[i] || LABELS[i].bytes > bytes || LABELS[i].bytes * 2 < bytes) continue;
        if (text_hash(px, LABELS[i].bytes) != LABELS[i].key) continue;
        if (LABELS[i].bytes != bytes || bytes < (uint32_t)(w * h * bits / 8) || bytes % (uint32_t)h) { printf("%016llx: %u bytes, but the picture has %u: %dx%d, %d bits\n", (unsigned long long)LABELS[i].key, LABELS[i].bytes, bytes, w, h, bits); continue; }
        uint32_t colours[256] = { 0 };
        if (bits != 32 && format != 3) { printf("%016llx: its colours are of another kind, %d\n", (unsigned long long)LABELS[i].key, format); continue; }
        for (uint32_t c = 0; pal && c < many && c < 256; c++) colours[c] = le(pal + c * 4, 4);
        picture(px, bytes, (int)bytes / h, w, h, bits, order, colours, (int)i);
        return;
    }
}

int pictures_main(int argc, char **argv) {
    static const char *const FROM[] = { "DATA.ZIP", "STATIC.ZIP" };
    if (argc < 3) return 2;
    g_look = argc > 3 ? argv[3] : NULL;
    if (!(g_out = fopen(argv[2], "wb"))) return 1;
    fprintf(g_out, "# Made of the game's pictures by console/tools/pictures.c. Not to be given to anybody.\n\t.section .rodata\n\t.globl game_pieces, game_swaps, game_swap_count\ngame_pieces:");
    for (int f = 0; f < 2; f++) {
        char path[1200];
        size_t n;
        snprintf(path, sizeof path, "%s/%s", argv[1], FROM[f]);
        uint8_t *d = (uint8_t *)read_file(path, &n);
        if (!d) { fprintf(stderr, "pictures: no %s\n", path); return 1; }
        for (const uint8_t *p = d, *e = d + n; (p = memchr(p, 'M', (size_t)(e - p))); p++)
            if (e - p > 128 && !memcmp(p, "MIG.00.1PSP", 11)) gim(p, (size_t)(e - p));
        free(d);
    }
    fprintf(g_out, "\n\t.balign 4\ngame_swaps:\n");
    int missing = 0;
    for (size_t i = 0; i < LABEL_COUNT; i++) {
        if (g_done[i]) fprintf(g_out, "\t.word 0x%08X, 0x%08X, %u, %u, %u\n", g_swap[i].sum, g_swap[i].all, LABELS[i].bytes, g_swap[i].at, g_swap[i].unit);
        else { missing++; printf("%016llx: not found, %u bytes\n", (unsigned long long)LABELS[i].key, LABELS[i].bytes); }
    }
    fprintf(g_out, "game_swap_count: .word %u\n", (unsigned)LABEL_COUNT - (unsigned)missing);
    printf("%zu pictures, %d not found; %u bytes in all; colours off by %.1f at most\n", LABEL_COUNT, missing, g_at, g_worst);
    return fclose(g_out) != 0;
}
