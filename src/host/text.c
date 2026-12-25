#include "text.h"
#include "art.h"
#include "settings.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/mem.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What a string becomes; both sides are Shift-JIS. Made from src/text/english.tsv. */
typedef struct { uint64_t key; const char *english; } entry;
#include "english.h"

/* The game's text routines. */
#define CLEAR  0x08AEDC38u
#define PRINT  0x08AEC824u
#define UPLOAD 0x08AEE0B8u     /* a box's pixels to its texture */
#define MEASURE 0x08AEC718u
#define STRING_PRINT 0x08B0FD60u /* (string, format, ...) */
#define PERCENT_S    0x08C495E4u /* "%s" */
#define TEXTURE_LOCK   0x08AECCACu   /* where a box's texture has its pixels */
#define TEXTURE_UNLOCK 0x08AECCC8u

/* A text box is a bitmap of 8 bits a pixel: a colour of 16 in the high half, how solid in the low. */
#define BOX_FONT   0x00
#define BOX_TEXTURE 0x04
#define BOX_PIXELS 0x08
#define BOX_STRIDE 0x0C
#define BOX_W      0x14
#define BOX_H      0x18
#define BOX_CLEAR  0x28        /* leaves what glyphs do not cover */

#define MAX_TEXT  1024
#define MAX_LINES 16
#define NARROWEST 0.45f        /* how far letters are squeezed before a line is cut off */

static FILE *g_log;
static int g_own;              /* the game's routines are being called from here */

int text_english(void) { return settings_get(SET_LANGUAGE); }

void text_switch(void) { settings_set(SET_LANGUAGE, !text_english()); }

void text_start(void) {
    const char *want = getenv("MEGPOID_LANG"), *log = getenv("MEGPOID_TEXT_LOG");
    char was[1100], old[8] = "", kept[8];
    /* Where the choice was kept before there were settings. */
    snprintf(was, sizeof was, "%s/language", settings_data_dir());
    FILE *f = fopen(was, "r");
    settings_text("language_moved", kept, sizeof kept);
    if (f) {
        if (!*kept && fgets(old, sizeof old, f)) { settings_set(SET_LANGUAGE, !strncmp(old, "en", 2)); settings_set_text("language_moved", "1"); }
        fclose(f);
    }
    if (want) settings_set(SET_LANGUAGE, !strncmp(want, "en", 2));
    if (log) g_log = fopen(log, "w");
}

uint64_t text_hash(const void *p, uint32_t n) {
    uint64_t h = 0xCBF29CE484222325u;
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 0x100000001B3u;
    return h;
}

/* ---- translation ----------------------------------------------------------- */

static int lead_byte(uint8_t c) { return (c >= 0x81 && c < 0xA0) || c >= 0xE0; }

static const char *guest_string(uint32_t at) {
    const char *s = at ? psp_mem_ptr(at, 1) : NULL;
    return s && psp_mem_ptr(at, MAX_TEXT) ? s : NULL;
}

/* The numbers in a string are taken out of its key, and put back where the English has a '#'. The
 * same key is made by tools/add_english.py. */
static int translate(const char *s, char *out) {
    char key[MAX_TEXT];
    const char *number[16];
    int n = 0, numbers = 0, foreign = 0;
    while (*s == ' ') s++;
    for (const char *p = s; *p; ) {
        if (n >= MAX_TEXT - 2) return 0;
        if (*p == ' ' && p[1] == ' ') { p++; continue; }
        if (*p >= '0' && *p <= '9') {
            if (numbers < 16) number[numbers++] = p;
            while (*p >= '0' && *p <= '9') p++;
            key[n++] = '#';
        } else if (lead_byte((uint8_t)*p) && p[1]) {
            foreign = 1;
            key[n++] = *p++;
            key[n++] = *p++;
        } else {
            foreign |= (uint8_t)*p >= 0x80;
            key[n++] = *p++;
        }
    }
    while (n && (key[n - 1] == ' ' || key[n - 1] == '\n' || key[n - 1] == '\r')) n--;
    if (!foreign) return 0;
    const uint64_t h = text_hash(key, (uint32_t)n);
    int low = 0, high = (int)(sizeof ENGLISH / sizeof *ENGLISH);
    while (low < high) {
        const int mid = (low + high) / 2;
        if (ENGLISH[mid].key < h) low = mid + 1; else high = mid;
    }
    if (low == (int)(sizeof ENGLISH / sizeof *ENGLISH) || ENGLISH[low].key != h) {
        if (!g_log) return 0;
        /* For whoever translates: every string without a translation, once. */
        static uint64_t seen[8192];
        static int count;
        for (int i = 0; i < count; i++) if (seen[i] == h) return 0;
        if (count < 8192) seen[count++] = h;
        fwrite(key, 1, (size_t)n, g_log);
        fputs("\n---\n", g_log);
        fflush(g_log);
        return 0;
    }
    int at = 0, used = 0;
    for (const char *e = ENGLISH[low].english; *e && at < MAX_TEXT - 32; e++) {
        if (*e != '#' || used >= numbers) { out[at++] = *e; continue; }
        for (const char *d = number[used++]; *d >= '0' && *d <= '9' && at < MAX_TEXT - 2; d++) out[at++] = *d;
    }
    out[at] = 0;
    return 1;
}

void text_translated(char *s, int size) {
    char english[MAX_TEXT];
    void *pool = pool_in();
    if (translate(str_to_sjis(s), english)) snprintf(s, (size_t)size, "%s", str_from_sjis(english, strlen(english)));
    pool_out(pool);
}

/* ---- drawing ---------------------------------------------------------------- */

typedef struct { int row_bytes, rows, x, y, advance; const uint8_t *bits; } glyph;

/* The game's font: a header, a table of 16 bytes a glyph, and their pixels, 2 bits each. */
static glyph glyph_of(uint32_t font, uint16_t code) {
    const uint32_t table = psp_read32(font + 4);
#ifdef MEGPOID_CONSOLE                               /* which has not the memory for an index of them all */
    static struct { uint32_t table; uint16_t code, at; } known[256];
    typeof(*known) *k = &known[(code ^ code >> 8 ^ table >> 4) & 255];
    if (k->table != table || k->code != code) {
        const uint32_t count = psp_read32(psp_read32(font) + 4);
        *k = (typeof(*k)){ table, code, 0 };
        for (uint32_t n = 0; n < count && n < 0xFFFF; n++) if (psp_read16(table + n * 16) == code) { k->at = (uint16_t)(n + 1); break; }
    }
    const uint32_t i = k->at;
    if (!i && code != '_') return glyph_of(font, '_');
#else
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;   /* the renderer writes too */
    static uint32_t known;
    static uint16_t index[0x10000];
    pthread_mutex_lock(&lock);
    if (known != table) {
        const uint32_t count = psp_read32(psp_read32(font) + 4);
        memset(index, 0, sizeof index);
        for (uint32_t i = count < 0xFFFF ? count : 0xFFFE; i--; ) index[psp_read16(table + i * 16)] = (uint16_t)(i + 1);
        known = table;
    }
    const uint32_t i = index[code] ? index[code] : index['_'];
    pthread_mutex_unlock(&lock);
#endif
    if (!i) return (glyph){ 0 };
    const uint32_t e = table + (i - 1) * 16;
    glyph g = { psp_read16(e + 2), psp_read8(e + 5), (int8_t)psp_read8(e + 6), (int8_t)psp_read8(e + 7), psp_read8(e + 8), NULL };
    g.bits = psp_mem_ptr(psp_read32(font + 8) + psp_read32(e + 12), (uint32_t)(g.row_bytes * g.rows) + 1);
    if (!g.bits) g.rows = 0;
    return g;
}

static const char *next_code(const char *s, uint16_t *code) {
    if (lead_byte((uint8_t)*s) && s[1]) { *code = (uint16_t)((uint8_t)s[0] | (uint8_t)s[1] << 8); return s + 2; }
    *code = (uint8_t)*s;
    return s + 1;
}

static int width_of(uint32_t font, const char *s, const char *end) {
    int w = 0;
    uint16_t code;
    while (s < end) { s = next_code(s, &code); w += glyph_of(font, code).advance; }
    return w;
}

typedef struct { const char *from, *to; int w; } line;

/* Breaks at the text's own line ends, and between words where a line would pass `limit`. */
static int break_lines(uint32_t font, const char *s, int limit, line *out) {
    int n = 0;
    while (n < MAX_LINES) {
        const char *end = s + strcspn(s, "\n"), *from = s;
        while (n < MAX_LINES) {
            const char *cut = end;
            while (width_of(font, from, cut) > limit) {
                const char *space = cut;
                while (space > from && *--space != ' ') {}
                if (space == from) break;
                cut = space;
            }
            out[n++] = (line){ from, cut, width_of(font, from, cut) };
            from = cut;
            while (from < end && *from == ' ') from++;
            if (from >= end) break;
        }
        if (!*end) break;
        s = end + 1;
    }
    return n;
}

/* How `s` goes into a room `w` wide and `most` lines high: as little squeezed as will fit. */
static float lay_out(uint32_t font, const char *s, int w, int most, line *lines, int *count) {
    for (float squeeze = 1; ; squeeze -= 0.05f) {
        *count = break_lines(font, s, (int)((float)w / squeeze), lines);
        int widest = 1;
        for (int i = 0; i < *count; i++) if (lines[i].w > widest) widest = lines[i].w;
        const float fit = (float)w / (float)widest;
        if (*count <= most && fit >= squeeze - 0.01f) return fit > 1 ? 1 : fit;
        if (squeeze > NARROWEST) continue;
        if (*count > most) *count = most;
        return squeeze;
    }
}

/* The lines there is room for. A message box prints line by line, from 3 above its top. */
static int room_below(uint32_t box, int y) {
    const int tall = psp_read16(psp_read32(psp_read32(box + BOX_FONT)) + 8), h = (int)psp_read32(box + BOX_H);
    if (!tall || (y + 3) % 16 == 0) return 1;
    return (h - (y > 0 ? y : 0)) / tall > 1 ? (h - (y > 0 ? y : 0)) / tall : 1;
}

static void draw_line(uint32_t box, const line *l, int x, int y, float squeeze, int colour) {
    enum { WIDE = 2048 };
    static float row[WIDE + 2];
    const uint32_t font = psp_read32(box + BOX_FONT);
    const int w = (int)psp_read32(box + BOX_W), h = (int)psp_read32(box + BOX_H), stride = (int)psp_read32(box + BOX_STRIDE);
    uint8_t *px = psp_mem_ptr(psp_read32(box + BOX_PIXELS), (uint32_t)(stride * h));
    if (!px) return;
    for (int r = 0; r < 32; r++) {
        if (y + r < 0 || y + r >= h) continue;
        int pen = 1, any = 0;
        uint16_t code;
        memset(row, 0, sizeof row);
        for (const char *s = l->from; s < l->to; ) {
            s = next_code(s, &code);
            const glyph g = glyph_of(font, code);
            const int gr = r - g.y;
            if (gr >= 0 && gr < g.rows)
                for (int i = 0; i < g.row_bytes * 4; i++) {
                    const int v = g.bits[gr * g.row_bytes + i / 4] >> (i & 3) * 2 & 3, at = pen + g.x + i;
                    if (v && at >= 0 && at < WIDE) { any = 1; if (row[at] < (float)v) row[at] = (float)v; }
                }
            pen += g.advance;
        }
        if (!any) continue;
        const int out = (int)((float)pen * squeeze) + 2;
        for (int i = -1; i < out; i++) {
            if (x + i < 0 || x + i >= w) continue;
            float v = 0;
            if (squeeze > 0.999f) v = i + 1 < WIDE ? row[i + 1] : 0;
            else {                                   /* the average of what this pixel covers */
                const float a = (float)i / squeeze + 1, b = a + 1 / squeeze;
                for (int k = a < 0 ? 0 : (int)a; k < b && k < WIDE; k++) {
                    const float from = a > (float)k ? a : (float)k, to = b < (float)(k + 1) ? b : (float)(k + 1);
                    if (to > from) v += row[k] * (to - from) * squeeze;
                }
                v *= 1.15f;                          /* thin strokes lose too much otherwise */
            }
            const int level = v >= 3 ? 12 : (int)(v * 4 + 0.5f);
            uint8_t *p = &px[(y + r) * stride + x + i];
            if (level > (*p & 15) || ((*p & 15) == 15 && level)) *p = (uint8_t)(colour << 4 | level);
        }
    }
}

/* The room for a string placed at x: to the box's edge, or what the translation asks for. */
static int room(uint32_t box, int x, int place, const char **text) {
    int w = (int)psp_read32(box + BOX_W);
    if (**text == '{') {                             /* {26}Select: no wider than that */
        char *end;
        const int most = (int)strtol(*text + 1, &end, 10);
        *text = end + 1;
        if (most < w) w = most;
    }
    return place == LEFT && x > 0 && x < w ? w - x : w;
}

static void draw_english(uint32_t box, int x, int y, int colour, int place, const char *text) {
    const uint32_t font = psp_read32(box + BOX_FONT);
    const int w = room(box, x, place, &text);
    const int tall = psp_read16(psp_read32(font) + 8);
    line lines[MAX_LINES];
    int count;
    const float squeeze = lay_out(font, text, w, room_below(box, y), lines, &count);
    for (int i = 0; i < count; i++) {
        const int wide = (int)((float)lines[i].w * squeeze);
        const int at = place == LEFT ? x : place == CENTRE ? (w - wide) / 2 : w - wide;
        draw_line(box, &lines[i], at, y + i * tall, squeeze, colour);
    }
}

/* ---- what is on screen ------------------------------------------------------- */

/* Every text box in use and what was printed in it, so that it can be printed again. */
typedef struct { int x, y, colour, place; char *text; } printed;
typedef struct { uint32_t box; int transparent, count, measured, measured_w, unknown; printed print[8]; } record;
#ifdef MEGPOID_CONSOLE
enum { MORE_BOXES = 32 };
#else
enum { MORE_BOXES = 256 };
#endif
static record *g_box;
static int g_boxes, g_room;

static record *find(uint32_t box, int add) {
    for (int i = 0; i < g_boxes; i++) if (g_box[i].box == box) return &g_box[i];
    if (!add) return NULL;
    if (g_boxes == g_room) {
        record *more = realloc(g_box, (size_t)(g_room + MORE_BOXES) * sizeof *more);
        if (!more) return NULL;
        g_box = more;
        g_room += MORE_BOXES;
    }
    g_box[g_boxes] = (record){ .box = box };
    return &g_box[g_boxes++];
}
static void forget(record *r) {
    for (int i = 0; i < r->count; i++) free(r->print[i].text);
    r->count = 0;
    r->unknown = 0;
}

static uint32_t call(uint32_t routine, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    uint32_t keep[32];
    memcpy(keep, psp_cpu.r, sizeof keep);
    psp_cpu.r[4] = a; psp_cpu.r[5] = b; psp_cpu.r[6] = c; psp_cpu.r[7] = d; psp_cpu.r[8] = e;
    psp_cpu.r[29] -= 64;
    g_own++;
    psp_call_from_host(routine);
    g_own--;
    const uint32_t v = psp_cpu.r[2];
    memcpy(psp_cpu.r, keep, sizeof keep);
    return v;
}

int text_on_print(void) {
    if (g_own) return 0;
    const uint32_t box = psp_cpu.r[4];
    const int x = (int)psp_cpu.r[5], y = (int)psp_cpu.r[6], colour = (int)psp_cpu.r[7];
    const char *s = guest_string(psp_cpu.r[8]);
    record *r = find(box, 1);
    /* Of what the firmware's font writes, neither the letters nor their places are known. */
    if (r && (!s || psp_read32(psp_read32(box + BOX_FONT) + 0x14))) r->unknown = 1;
    if (!s || !r) return 0;
    const int w = (int)psp_read32(box + BOX_W);
    int place = LEFT;
    if (r->measured && x > 0) {
        if (abs(x - (w / 2 - r->measured_w / 2)) <= 1) place = CENTRE;
        else if (abs(x - (w - r->measured_w)) <= 1) place = RIGHT;
    } else if (r->measured && r->measured_w >= w - 1) place = CENTRE;   /* fills the box */
    if (r->count == 8) { free(r->print[0].text); memmove(r->print, r->print + 1, 7 * sizeof *r->print); r->count = 7; }
    r->print[r->count++] = (printed){ x, y, colour, place, strdup(s) };

    char english[MAX_TEXT];
    if (!text_english() || psp_read32(psp_read32(box + BOX_FONT) + 0x14)) { if (g_log) translate(s, english); return 0; }
    if (!translate(s, english)) return 0;
    draw_english(box, x, y, colour, place, english);
    return 1;
}

/* ---- the diary ---------------------------------------------------------------- */

/* The diary has pictures in its lines, as "||||name||||", and "%%-8%%" to move one: the game takes those
 * out, leaves two spaces for a picture, and places each by the width of what is before it, with "__" for
 * the pictures there. So the English goes in before that, and those widths are of the letters drawn here. */
#define PICTURE_WIDE 16

static void ink(uint32_t font, uint16_t code, int *top, int *bottom);

/* The latest, without spaces and pictures. */
enum { DIARY_KEPT = 8 };
static char g_diary[DIARY_KEPT][MAX_TEXT];
static int g_diaries;

static void letters_only(const char *s, char *out) {
    while (*s) {
        if (!strncmp(s, "||||", 4)) { const char *e = strstr(s + 4, "||||"); if (e) { s = e + 4; continue; } }
        if (*s == ' ' || *s == '_') s++;
        else if ((uint8_t)s[0] == 0x81 && s[1] == 0x40) s += 2;   /* a wide space */
        else if (lead_byte((uint8_t)*s) && s[1]) { *out++ = *s++; *out++ = *s++; }
        else *out++ = *s++;
    }
    *out = 0;
}

/* Whether a string is one of those, or (`part`) how a line of one begins. */
static int in_diary(const char *s, int part) {
    char t[MAX_TEXT];
    if (!g_diaries || !text_english() || strlen(s) >= MAX_TEXT) return 0;
    letters_only(s, t);
    const size_t n = strlen(t);
    for (int i = 0; i < DIARY_KEPT; i++) {
        if (!g_diary[i][0]) continue;
        if (!part) { if (!strcmp(t, g_diary[i])) return 1; continue; }
        for (const char *l = g_diary[i]; l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) if (!strncmp(l, t, n)) return 1;
    }
    return 0;
}

static float letters_wide(uint32_t font, const char *s, const char *end) {
    int top, bottom;
    if (!settings_get(SET_GRAPHICS)) return (float)width_of(font, s, end);
    ink(font, 'H', &top, &bottom);
    return art_text_width(s, (int)(end - s), bottom + 1 - top);
}

/* The next picture in a line, in either form, or its end; `after` is what follows. */
static const char *next_picture(const char *s, const char *end, const char **after) {
    for (; s < end; s++) {
        if (s + 1 < end && ((s[0] == ' ' && s[1] == ' ') || (s[0] == '_' && s[1] == '_'))) { *after = s + 2; return s; }
        if (!strncmp(s, "||||", 4)) { const char *e = strstr(s + 4, "||||"); if (e) { *after = e + 4; return s; } }
        if (lead_byte((uint8_t)*s)) s++;
    }
    *after = end;
    return end;
}

static float diary_wide(uint32_t font, const char *s, const char *end) {
    float w = 0;
    while (s < end) {
        const char *after, *p = next_picture(s, end, &after);
        w += letters_wide(font, s, p) + (after > p ? PICTURE_WIDE : 0);
        s = after;
    }
    return w;
}

int text_on_pictured(void) {
    const uint32_t string = psp_mem_ptr(psp_cpu.r[5], 4) ? psp_read32(psp_cpu.r[5]) : 0;
    const char *s = string && psp_mem_ptr(string, 8) ? guest_string(psp_read32(string)) : NULL;
    char english[MAX_TEXT];
    if (!s || !text_english() || !translate(s, english)) return 0;
    letters_only(english, g_diary[g_diaries++ % DIARY_KEPT]);
    const uint32_t n = (uint32_t)strlen(english) + 1, at = (psp_cpu.r[29] - 4096 - n) & ~15u;
    char *to = psp_mem_ptr(at, n);
    if (!to) return 0;
    memcpy(to, english, n);
    const uint32_t stack = psp_cpu.r[29];
    psp_cpu.r[29] = at - 64;
    call(STRING_PRINT, string, PERCENT_S, at, 0, 0);
    psp_cpu.r[29] = stack;
    return 0;
}

int text_on_measure(void) {
    if (g_own) return 0;
    const uint32_t box = psp_cpu.r[4];
    const char *s = guest_string(psp_cpu.r[5]);
    record *r = find(box, 1);
    if (!s || !r) return 0;
    char english[MAX_TEXT];
    if (text_english() && translate(s, english)) {
        /* As drawn: the game cuts off what is wider than the box. */
        const uint32_t font = psp_read32(box + BOX_FONT);
        line lines[MAX_LINES];
        int count, widest = 0;
        const char *text = english;
        const int most = room(box, 0, LEFT, &text);
        const float squeeze = lay_out(font, text, most, room_below(box, 0), lines, &count);
        for (int i = 0; i < count; i++) if (lines[i].w > widest) widest = lines[i].w;
        const int w = (int)((float)widest * squeeze);
        psp_cpu.r[2] = (uint32_t)(w < most ? w : most);
    } else if (*s && in_diary(s, 1)) {
        float most = 0;                              /* it is several lines when the game looks where to break it */
        for (const char *l = s, *end; ; l = end + 1) {
            end = l + strcspn(l, "\n");
            const float w = diary_wide(psp_read32(box + BOX_FONT), l, end);
            if (w > most) most = w;
            if (!*end) break;
        }
        psp_cpu.r[2] = (uint32_t)(most + 0.5f);
    } else {
        psp_cpu.r[2] = call(MEASURE, box, psp_cpu.r[5], 0, 0, 0);
    }
    r = find(box, 1);
    if (r) { r->measured = 1; r->measured_w = (int)psp_cpu.r[2]; }
    return 1;
}

int text_on_clear(void) {
    if (g_own) return 0;
    record *r = find(psp_cpu.r[4], 0);
    if (r) { forget(r); r->transparent = (int)psp_cpu.r[5]; }
    return 0;
}

int text_on_destroy(void) {
    record *r = find(psp_cpu.r[4], 0);
    if (r) { forget(r); *r = g_box[--g_boxes]; }
    return 0;
}

/* ---- boxes as text, for whoever draws them larger ----------------------------- */

#define KEPT 1024
static struct { uint32_t data; uint64_t used; text_box *box; } g_kept[KEPT];
static pthread_mutex_t g_kept_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_uses;

/* The rows of a letter that have ink, from the top of its line. */
static void ink(uint32_t font, uint16_t code, int *top, int *bottom) {
    const glyph g = glyph_of(font, code);
    *top = 99;
    *bottom = -1;
    for (int y = 0; y < g.rows; y++)
        for (int i = 0; i < g.row_bytes; i++)
            if (g.bits[y * g.row_bytes + i]) {
                if (g.y + y < *top) *top = g.y + y;
                if (g.y + y > *bottom) *bottom = g.y + y;
            }
}

static void add_run(text_box *b, uint32_t font, const line *l, float x, int y, float squeeze, int place, int colour, int english) {
    if (b->count == TEXT_RUNS || l->to <= l->from) return;
    text_run *r = &b->run[b->count++];
    *r = (text_run){ .x = x, .y = (float)y, .width = (float)l->w * squeeze, .place = place, .colour = colour, .english = english };
    int n = 0, letters = 0;
    uint16_t code;
    float pen = 0;
    for (const char *s = l->from; s < l->to && letters < TEXT_LETTERS; ) {
        const char *from = s;
        s = next_code(s, &code);
        if (n + (s - from) >= (int)sizeof r->text) break;
        const float wide = (float)glyph_of(font, code).advance * squeeze;
        r->pen[letters] = pen + wide / 2;
        letters++;
        pen += wide;
        while (from < s) r->text[n++] = *from++;
    }
    r->letters = letters;
}

/* Before the game copies a box's pixels to its texture: what they say. */
int text_on_upload(void) {
    if (g_own > 1) return 0;
    const uint32_t box = psp_cpu.r[4], font = psp_read32(box + BOX_FONT);
    const record *r = find(box, 0);
    const uint32_t data = call(TEXTURE_LOCK, psp_read32(box + BOX_TEXTURE), 0, 0, 0, 0);
    if (!data) return 0;
    call(TEXTURE_UNLOCK, psp_read32(box + BOX_TEXTURE), 0, 0, 0, 0);
    text_box *b = r && r->count && font && !r->unknown ? calloc(1, sizeof *b) : NULL;
    if (b) {
        b->w = (int)psp_read32(box + BOX_W);
        b->h = (int)psp_read32(box + BOX_H);
        ink(font, 'H', &b->cap_top, &b->baseline);
        const int tall = psp_read16(psp_read32(font) + 8);
        for (int i = 0; i < r->count; i++) {
            const printed *p = &r->print[i];
            char english[MAX_TEXT];
            line lines[MAX_LINES];
            int count;
            if (text_english() && translate(p->text, english)) {
                const char *text = english;
                const int w = room(box, p->x, p->place, &text);
                const float squeeze = lay_out(font, text, w, room_below(box, p->y), lines, &count);
                for (int k = 0; k < count; k++) {
                    const int wide = (int)((float)lines[k].w * squeeze);
                    add_run(b, font, &lines[k], (float)(p->place == LEFT ? p->x : p->place == CENTRE ? (w - wide) / 2 : w - wide), p->y + k * tall, squeeze, p->place, p->colour, 1);
                }
            } else {
                const int diary = in_diary(p->text, 0);
                count = break_lines(font, p->text, 1 << 20, lines);
                for (int k = 0; k < count; k++) {
                    if (!diary) { add_run(b, font, &lines[k], (float)p->x, p->y + k * tall, 1, LEFT, p->colour, 0); continue; }
                    for (const char *from = lines[k].from, *after; from < lines[k].to; from = after) {
                        const char *to = next_picture(from, lines[k].to, &after);
                        add_run(b, font, &(line){ from, to, width_of(font, from, to) }, (float)p->x + diary_wide(font, lines[k].from, from), p->y + k * tall, 1, LEFT, p->colour, 1);
                    }
                }
            }
        }
    }
    pthread_mutex_lock(&g_kept_lock);
    int at = 0;
    for (int i = 0; i < KEPT; i++) {
        if (g_kept[i].data == data) { at = i; break; }
        if (g_kept[i].used < g_kept[at].used) at = i;
    }
    free(g_kept[at].box);
    g_kept[at].data = data;
    g_kept[at].box = b;
    g_kept[at].used = ++g_uses;
    pthread_mutex_unlock(&g_kept_lock);
    return 0;
}

text_box *text_box_at(uint32_t data) {
    text_box *copy = NULL;
    pthread_mutex_lock(&g_kept_lock);
    for (int i = 0; i < KEPT; i++) {
        if (g_kept[i].data != data || !g_kept[i].box) continue;
        g_kept[i].used = ++g_uses;
        copy = malloc(sizeof *copy);
        if (copy) *copy = *g_kept[i].box;
        break;
    }
    pthread_mutex_unlock(&g_kept_lock);
    return copy;
}

/* The language changed: print every box again. */
static void redraw(record *r) {
    const uint32_t box = r->box;
    char english[MAX_TEXT];
    if (!r->count || !psp_read32(box + BOX_FONT) || !psp_read32(box + BOX_PIXELS)) return;
    call(CLEAR, box, (uint32_t)r->transparent, 0, 0, 0);
    for (int i = 0; i < r->count; i++) {
        const printed *p = &r->print[i];
        if (text_english() && translate(p->text, english)) { draw_english(box, p->x, p->y, p->colour, p->place, english); continue; }
        /* The game's routines want the string in its own memory: under its stack. */
        const uint32_t n = (uint32_t)strlen(p->text) + 1, at = (psp_cpu.r[29] - 4096 - n) & ~15u;
        char *to = psp_mem_ptr(at, n);
        if (!to) continue;
        memcpy(to, p->text, n);
        psp_cpu.r[29] -= 8192;
        const int w = (int)psp_read32(box + BOX_W), wide = (int)call(MEASURE, box, at, 0, 0, 0);
        const int x = p->place == LEFT ? p->x : p->place == CENTRE ? w / 2 - wide / 2 : w - wide;
        call(PRINT, box, (uint32_t)x, (uint32_t)p->y, (uint32_t)p->colour, at);
        psp_cpu.r[29] += 8192;
    }
    call(UPLOAD, box, 0, 0, 0, 0);
}

void text_frame(void) {
    static int was = -1;
    const int now = text_english(), changed = was >= 0 && was != now;
    was = now;
    if (changed) for (int i = 0; i < g_boxes; i++) redraw(&g_box[i]);
}
