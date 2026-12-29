/* See art.h. Text is set in M PLUS Rounded 1c, whose Latin and Japanese are of one hand with the game's
 * own font; what is drawn here is drawn at the size of the PSP's pixels times `k`. */
#include "art.h"
#include "art_draw.h"
#include "enlarge.h"
#include "input.h"
#include "lyric.h"
#include "mods.h"
#include "settings.h"
#include "text.h"
#include "../art/logo.h"
#include "../port/port.h"

#include <psprecomp/mem.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

/* src/art/art.tsv: how to draw a picture anew; and src/text/pictures.tsv: what it says in English. */
typedef struct { uint64_t key; uint32_t bytes; const char *recipe; } drawing;
typedef struct { uint64_t key; uint32_t bytes; int32_t fill, edge; const char *english; } label;
#include "art_table.h"

#define MOST_PIXELS (8 << 20)

struct art_job {
    enum { JOB_TEXT, JOB_LABEL, JOB_DRAWING, JOB_FILE, JOB_LYRIC } kind;
    uint32_t *px;
    int w, h;
    uint32_t colours[256];
    text_box *box;
    const label *label;
    const char *recipe, *words;
    input_sign sign[IN_COUNT];
    input_kind_t device;
    char file[1024];
};

static atomic_int g_scale = 8;

void art_scale(float times) { atomic_store(&g_scale, times <= 2 ? 2 : times <= 4 ? 4 : 8); }

int art_scaled(void) { return atomic_load(&g_scale); }

unsigned art_generation(void) {
    static atomic_uint generation;
    static _Atomic uint64_t was;
    const uint64_t now = (uint64_t)settings_get(SET_GRAPHICS) | (uint64_t)settings_get(SET_LANGUAGE) << 1 | (uint64_t)settings_get(SET_ICONS) << 2 |
                         (uint64_t)atomic_load(&g_scale) << 5 | (uint64_t)input_changes() << 12 | (uint64_t)mods_changes() << 40 | (uint64_t)settings_get(SET_LYRICS) << 60 | 1ull << 63;
    if (atomic_exchange(&was, now) != now) atomic_fetch_add(&generation, 1);
    return atomic_load(&generation);
}

static int lyric_width(const char *s, int least);

/* ---- finding --------------------------------------------------------------- */

art_job *art_find(const art_source *s) {
    const int redrawn = settings_get(SET_GRAPHICS);
    art_job job = { .w = s->w, .h = s->h };
    int found = 0;
    mods_dump(s->data, s->bytes, s->px, s->w, s->h);
    /* A new song's lines are drawn for it too, but only as they are written. */
    char *file = s->h == 16 && settings_get(SET_LYRICS) ? NULL : mods_texture(s->data, s->bytes);
    if (file) {
        job.kind = JOB_FILE;
        snprintf(job.file, sizeof job.file, "%s", file);
        free(file);
        found = 1;
    }
    if (!found && s->colours && s->h == 16 && (redrawn || settings_get(SET_LYRICS))) {
        const uint32_t n = (uint32_t)(s->w * s->h);
        const void *at = psp_mem_ptr(s->data, n);
        if (at && (job.words = lyric_find(text_hash(at, n), n))) { job.kind = JOB_LYRIC; job.w = lyric_width(job.words, s->w); found = 1; }
    }
    if (!found && s->colours && redrawn && (job.box = text_box_at(s->data))) { job.kind = JOB_TEXT; found = 1; }
    if (!found) {
        /* Its own length first: a shorter picture may begin like it. */
        const size_t lengths = sizeof LENGTHS / sizeof *LENGTHS;
        for (size_t i = 0; !found && i < 2 * lengths; i++) {
            const uint32_t n = LENGTHS[i % lengths];
            if ((n == s->bytes) != (i < lengths) || n * 4 < s->bytes || n > s->bytes * 4) continue;
            const void *at = psp_mem_ptr(s->data, n);
            if (!at) continue;
            const uint64_t key = text_hash(at, n);
            if (text_english())
                for (size_t k = 0; k < sizeof LABELS / sizeof *LABELS; k++)
                    if (LABELS[k].bytes == n && LABELS[k].key == key) { job.kind = JOB_LABEL; job.label = &LABELS[k]; found = 1; }
            if (found || !redrawn) continue;
            int low = 0, high = (int)(sizeof DRAWINGS / sizeof *DRAWINGS);
            while (low < high) {
                const int mid = (low + high) / 2;
                if (DRAWINGS[mid].bytes < n || (DRAWINGS[mid].bytes == n && DRAWINGS[mid].key < key)) low = mid + 1; else high = mid;
            }
            if (low < (int)(sizeof DRAWINGS / sizeof *DRAWINGS) && DRAWINGS[low].bytes == n && DRAWINGS[low].key == key) {
                job.kind = JOB_DRAWING;
                job.recipe = DRAWINGS[low].recipe;
                found = 1;
            }
        }
    }
    if (!found) return NULL;
    art_job *j = malloc(sizeof *j);
    if (!j) { free(job.box); return NULL; }
    if (job.kind != JOB_FILE && job.kind != JOB_LYRIC) {
        const size_t size = (size_t)s->w * (size_t)s->h * 4;
        if ((job.px = malloc(size))) memcpy(job.px, s->px, size);
    }
    if (s->colours) memcpy(job.colours, s->colours, sizeof job.colours);
    job.device = input_kind();
    for (int b = 0; b < IN_COUNT; b++) job.sign[b] = input_sign_of((input_button)b);
    *j = job;
    return j;
}

int art_width(const art_job *job) { return job->w; }

int art_urgent(const art_job *job) { return job->kind == JOB_FILE ? 0 : job->kind == JOB_DRAWING ? 1 : 2; }

/* ---- drawing ---------------------------------------------------------------- */

static cg_face *g_face[3];
static void open_faces(void) {
    static const char *const FILE_OF[3] = { "Medium", "Bold", "ExtraBold" };
    for (int i = 0; i < 3; i++) {
        char path[2200];
        snprintf(path, sizeof path, "%s/fonts/MPLUSRounded1c-%s.ttf", port_resources(), FILE_OF[i]);
        g_face[i] = cg_face_open(path);
        if (!g_face[i]) fprintf(stderr, "art: no font %s\n", path);
    }
}
CTFontRef art_font(art_weight how, CGFloat size) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, open_faces);
    return cg_font(g_face[how], size);
}
#define RGB(r, g, b) (0xFF000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))

/* What is clear takes the colour beside it, or a dark rim would show when the picture is drawn smaller. */
static void fill_clear(uint32_t *px, int w, int h) {
    for (int y = 0; y < h; y++) {
        uint32_t *r = px + y * w;
        uint32_t last = 0;
        for (int x = 0; x < w; x++) { if (r[x] >> 24) last = r[x] & 0xFFFFFF; else if (last) r[x] = last; }
        last = 0;
        for (int x = w; x--; ) { if (r[x] >> 24) last = r[x] & 0xFFFFFF; else if (last && !r[x]) r[x] = last; }
    }
    for (int y = 1; y < h; y++) for (int x = 0; x < w; x++) if (!px[y * w + x]) px[y * w + x] = px[(y - 1) * w + x] & 0xFFFFFF;
    for (int y = h - 1; y--; ) for (int x = 0; x < w; x++) if (!px[y * w + x]) px[y * w + x] = px[(y + 1) * w + x] & 0xFFFFFF;
}

/* From colours times their alpha to plain ones. */
static void tidy(uint32_t *px, int w, int h) {
    for (int i = 0; i < w * h; i++) {
        const uint32_t p = px[i], a = p >> 24;
        if (!a || a == 255) continue;
        uint32_t o = a << 24;
        for (int s = 0; s < 24; s += 8) { const uint32_t v = ((p >> s & 255) * 255 + a / 2) / a; o |= (v > 255 ? 255 : v) << s; }
        px[i] = o;
    }
    fill_clear(px, w, h);
}

void art_fill(CGContextRef c, CGPathRef p, uint32_t colour) {
    CGContextAddPath(c, p);
    cg_fill_colour(c, colour);
    CGContextFillPath(c);
}

/* ---- the words of a song --------------------------------------------------- */

#define LYRIC_SIZE 13.0
#define LYRIC_RIM  1.5
#define LYRIC_MOST 408          /* from where the game puts them to the edge of the screen */

static int lyric_width(const char *s, int least) {
    CGFloat w;
    void *pool = pool_in();
    CTFontRef font = art_font(ART_BOLD, LYRIC_SIZE);
    CGPathRelease(cg_outline(s, font, &w));
    cg_font_release(font);
    pool_out(pool);
    w = ceil(w + 2 * LYRIC_RIM + 1);
    return w < least ? least : w > LYRIC_MOST ? LYRIC_MOST : (int)w;
}

static void draw_lyric(CGContextRef c, const art_job *j) {
    CGFloat w;
    CTFontRef font = art_font(ART_BOLD, LYRIC_SIZE);
    CGPathRef p = cg_outline(j->words, font, &w);
    cg_font_release(font);
    const CGFloat room = j->w - 2 * LYRIC_RIM - 1, k = w > room ? room / w : 1;
    const CGAffineTransform t = { k, 0, 0, 1, LYRIC_RIM + 0.5, 12.2 };
    CGPathRef q = CGPathCreateCopyByTransformingPath(p, &t);
    CGContextAddPath(c, q);
    cg_stroke_colour(c, RGB(20, 20, 20));
    CGContextSetLineWidth(c, 2 * LYRIC_RIM);
    CGContextStrokePath(c);
    art_fill(c, q, RGB(255, 255, 255));
    CGPathRelease(q);
    CGPathRelease(p);
}

/* ---- text boxes ------------------------------------------------------------- */

static void draw_run(CGContextRef c, const text_box *box, const text_run *r, uint32_t colour) {
    CTFontRef unit = art_font(ART_BOLD, 100);
    /* As tall as the game's: its capitals are the measure. */
    const CGFloat size = (box->baseline + 1 - box->cap_top) / (CTFontGetCapHeight(unit) / 100), base = r->y + box->baseline + 1;
    cg_font_release(unit);
    CTFontRef font = art_font(ART_BOLD, size);
    const char *s = str_from_sjis(r->text, strlen(r->text));
    CGFloat width;
    if (r->english) {
        CGPathRef p = cg_outline(s, font, &width);
        const CGFloat squeeze = width > r->width && width > 0 ? r->width / width : 1, wide = width * squeeze;
        const CGFloat x = r->place == LEFT ? r->x + 0.5 : r->place == CENTRE ? r->x + (r->width - wide) / 2 : r->x + r->width - wide;
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, x, base);
        CGContextScaleCTM(c, squeeze, 1);
        art_fill(c, p, colour);
        CGContextRestoreGState(c);
        CGPathRelease(p);
    } else {
        /* Each letter in the middle of its place, so that columns stay columns. */
        for (int at = 0; *s && at < r->letters; at++) {
            char letter[5];
            str_put(str_letter(&s), letter);
            CGFloat w;
            CGPathRef p = cg_outline(letter, font, &w);
            const CGFloat room = at ? r->pen[at] - r->pen[at - 1] : 2 * r->pen[0];
            const CGFloat squeeze = w > size * 0.9 && room < w * 0.8 ? room / w : 1;
            CGContextSaveGState(c);
            CGContextTranslateCTM(c, r->x + r->pen[at] - w * squeeze / 2, base);
            CGContextScaleCTM(c, squeeze, 1);
            art_fill(c, p, colour);
            CGContextRestoreGState(c);
            CGPathRelease(p);
        }
    }
    cg_font_release(font);
}

float art_text_width(const char *sjis, int bytes, int cap) {
    char s[TEXT_LETTERS * 2 + 1];
    CGFloat width = 0;
    if (bytes <= 0) return 0;
    snprintf(s, sizeof s, "%.*s", bytes, sjis);
    void *pool = pool_in();
    CTFontRef unit = art_font(ART_BOLD, 100), font = art_font(ART_BOLD, cap / (CTFontGetCapHeight(unit) / 100));
    CGPathRelease(cg_outline(str_from_sjis(s, strlen(s)), font, &width));
    cg_font_release(unit);
    cg_font_release(font);
    pool_out(pool);
    return (float)width;
}

/* ---- labels ------------------------------------------------------------------ */

/* Clears a part of the picture and writes there, about the middle of what was there. */
#define HEART 160
static void write_over(CGContextRef c, const art_job *j, const char *sjis, int x0, int x1, int y0, int y1) {
    int left = x1, right = -1, top = y1, bottom = -1, best = 0;
    uint32_t fill = 0xFFFFFFFF;
    uint16_t *count = calloc(1 << 15, sizeof *count);
    for (int y = y0; count && y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const uint32_t p = j->px[y * j->w + x];
            if (p >> 24 < 40) continue;
            if (x < left) left = x;
            if (x > right) right = x;
            if (y < top) top = y;
            if (y > bottom) bottom = y;
            const uint32_t q = (p >> 3 & 31) | (p >> 11 & 31) << 5 | (p >> 19 & 31) << 10;
            if (p >> 24 > 200 && ++count[q] > best) { best = count[q]; fill = p; }
        }
    free(count);
    if (right < 0) return;
    if (j->label->fill >= 0) fill = (uint32_t)j->label->fill;
    fill |= 0xFF000000;
    CGContextClearRect(c, CGRectMake(x0, y0, x1 - x0, y1 - y0));
    const char *text = str_from_sjis(sjis, strlen(sjis)), *line[8];
    int lines = 0;
    while (lines < 8 && (line[lines] = str_cut(&text, "\n"))) lines++;
    const CGFloat middle = (left + right + 1) / 2.0, rim = j->label->edge >= 0 ? 1.4 : 0;
    CTFontRef unit = art_font(ART_BOLD, 100);
    const CGFloat cap = CTFontGetCapHeight(unit) / 100;
    cg_font_release(unit);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(x0, y0, x1 - x0, y1 - y0));
    for (int i = 0; i < lines; i++) {
        /* A second line is a song's artist, in small letters. */
        const int one = lines == 1, small = one && y1 - y0 <= 16;
        const CGFloat ky = i ? 0.66 : 1;
        CGFloat size = 13.6 * ky, w;
        CTFontRef font = art_font(j->label->edge >= 0 ? ART_HEAVY : ART_BOLD, size);
        CGPathRef p = cg_outline(line[i], font, &w);
        cg_font_release(font);
        /* A song in the list has the room that its heart leaves. */
        const CGFloat within = lines > 1 && x1 - x0 == 256 ? HEART : x1 - x0;
        if (!small && w > within - 4) {
            /* Smaller letters first, and only then narrower ones. */
            const CGFloat less = fmax((within - 4) / w, 0.78);
            CGPathRelease(p);
            font = art_font(j->label->edge >= 0 ? ART_HEAVY : ART_BOLD, size *= less);
            p = cg_outline(line[i], font, &w);
            cg_font_release(font);
        }
        CGFloat around = 2 * fmin(middle - x0, x1 - middle) - 2 - 2 * rim, all = fmin(x1 - x0 - 2, within) - 2 * rim;
        around = fmin(around, all);
        CGFloat base = (one ? (top + bottom + 1) / 2.0 : i ? bottom + 1 - 4.5 : top + 7.5) + cap * size / 2;
        CGFloat down = 1;
        if (small) {
            /* A button or a title: the game shows little more of the picture than what was written there,
             * so the line, with what hangs below it, has to fit in the same rows. */
            const CGRect box = CGPathGetPathBoundingBox(p);
            const CGFloat high = bottom + 1 - top - 2 * rim;
            if (!CGRectIsNull(box) && box.size.height > high) down = high / box.size.height;
            base = fmin(base, bottom + 1 - rim - CGRectGetMaxY(box) * down);
            base = fmax(base, top + rim - CGRectGetMinY(box) * down);
            all = fmin(all, right + 1 - left + 14);
            around = fmin(around, all);
        } else base = fmin(base, y1 - 3.5 * ky);
        const CGFloat have = w * 0.8 <= around ? around : all, across = w > have ? have / w : 1;
        CGFloat x = middle - w * across / 2;
        if (x + w * across > x1 - 1 - rim) x = x1 - 1 - rim - w * across;
        if (x < x0 + 1 + rim) x = x0 + 1 + rim;
        const CGAffineTransform t = { across, 0, 0, down, x, base };
        CGPathRef placed = CGPathCreateCopyByTransformingPath(p, &t);
        if (j->label->edge >= 0) {
            CGContextAddPath(c, placed);
            cg_stroke_colour(c, (uint32_t)j->label->edge | 0xFF000000);
            CGContextSetLineWidth(c, 2.8);
            CGContextStrokePath(c);
        }
        art_fill(c, placed, fill);
        CGPathRelease(placed);
        CGPathRelease(p);
    }
    CGContextRestoreGState(c);
}

static void draw_label(CGContextRef c, const art_job *j) {
    const char *s = j->label->english;
    if (*s != '[') { write_over(c, j, s, 0, j->w, 0, j->h); return; }
    /* Parts of the picture alone: [left,right]text[left,right,top,bottom]text */
    while (*s == '[') {
        char part[128];
        char *end = (char *)s;
        int at[4] = { 0, j->w, 0, j->h };
        for (int i = 0; i < 4 && *end != ']'; i++) at[i] = (int)strtol(end + 1, &end, 10);
        const size_t n = strcspn(end + 1, "[");
        snprintf(part, sizeof part, "%.*s", (int)n, end + 1);
        if (at[0] >= 0 && at[0] < at[1] && at[1] <= j->w && at[2] >= 0 && at[2] < at[3] && at[3] <= j->h) write_over(c, j, part, at[0], at[1], at[2], at[3]);
        s = end + 1 + n;
    }
}

/* ---- button pictures ---------------------------------------------------------- */

static void line_path(CGContextRef c, const CGFloat (*p)[2], int n, int closed) {
    CGContextMoveToPoint(c, p[0][0], p[0][1]);
    for (int i = 1; i < n; i++) CGContextAddLineToPoint(c, p[i][0], p[i][1]);
    if (closed) CGContextClosePath(c);
}

/* A symbol about x, y, `r` from its middle to its edge, in lines `thick`. */
static void draw_symbol(CGContextRef c, input_symbol s, CGFloat x, CGFloat y, CGFloat r, CGFloat thick, uint32_t colour) {
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, x, y);
    cg_stroke_colour(c, colour);
    cg_fill_colour(c, colour);
    CGContextSetLineWidth(c, thick);
    const CGFloat q = r - thick / 2;
    switch (s) {
    case SIGN_CIRCLE: CGContextStrokeEllipseInRect(c, CGRectMake(-q, -q, 2 * q, 2 * q)); break;
    case SIGN_SQUARE: { const CGFloat a = q * 0.86; CGContextStrokeRect(c, CGRectMake(-a, -a, 2 * a, 2 * a)); break; }
    case SIGN_CROSS: {
        const CGFloat a = q * 0.78;
        CGContextMoveToPoint(c, -a, -a); CGContextAddLineToPoint(c, a, a);
        CGContextMoveToPoint(c, a, -a); CGContextAddLineToPoint(c, -a, a);
        CGContextStrokePath(c);
        break;
    }
    case SIGN_TRIANGLE: {
        const CGFloat p[3][2] = { { 0, -q }, { q * 0.94, q * 0.68 }, { -q * 0.94, q * 0.68 } };
        line_path(c, p, 3, 1);
        CGContextStrokePath(c);
        break;
    }
    case SIGN_UP: case SIGN_DOWN: case SIGN_LEFT: case SIGN_RIGHT: {
        CGContextRotateCTM(c, s == SIGN_UP ? 0 : s == SIGN_DOWN ? M_PI : s == SIGN_LEFT ? -M_PI_2 : M_PI_2);
        const CGFloat p[3][2] = { { -q * 0.72, -q * 0.14 }, { 0, -q * 0.86 }, { q * 0.72, -q * 0.14 } };
        CGContextMoveToPoint(c, 0, q * 0.86); CGContextAddLineToPoint(c, 0, -q * 0.7);
        line_path(c, p, 3, 0);
        CGContextStrokePath(c);
        break;
    }
    case SIGN_TEXT: break;
    }
    CGContextRestoreGState(c);
}

/* A few letters in the middle of a room, as large as go in. */
static void draw_letters(CGContextRef c, const char *s, CGFloat x, CGFloat y, CGFloat w, CGFloat h, uint32_t colour) {
    CGFloat wide;
    CTFontRef font = art_font(ART_HEAVY, 100);
    CGPathRef p = cg_outline(s, font, &wide);
    const CGFloat cap = CTFontGetCapHeight(font);
    cg_font_release(font);
    const CGRect b = CGPathGetPathBoundingBox(p);
    if (!CGRectIsNull(b) && b.size.width > 0) {
        const CGFloat ky = h / cap, kx = fmin(ky, w / b.size.width), k = fmax(kx, ky * 0.62) < ky ? fmin(ky, kx * 1.25) : ky;
        const CGAffineTransform t = { kx, 0, 0, k, x - CGRectGetMidX(b) * kx, y + (strlen(s) == 1 && b.size.height < cap * 0.6 ? -CGRectGetMidY(b) : cap / 2) * k };
        CGPathRef q = CGPathCreateCopyByTransformingPath(p, &t);
        art_fill(c, q, colour);
        CGPathRelease(q);
    }
    CGPathRelease(p);
}

static void shade(CGContextRef c, CGPathRef p, uint32_t top, uint32_t bottom) {
    const CGRect b = CGPathGetPathBoundingBox(p);
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    cg_line_gradient(c, (const uint32_t[]){ top, bottom }, 2, CGPointMake(0, CGRectGetMinY(b)), CGPointMake(0, CGRectGetMaxY(b)));
    CGContextRestoreGState(c);
}

static CGPathRef round_rect(CGFloat x, CGFloat y, CGFloat w, CGFloat h, CGFloat r) {
    return CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), fmin(r, w / 2), fmin(r, h / 2), NULL);
}

/* The colour that a controller's maker gives a button. */
static uint32_t own_colour(input_kind_t device, const input_sign *s, uint32_t other) {
    if (device == KIND_XBOX && s->symbol == SIGN_TEXT && !s->text[1]) switch (s->text[0]) {
        case 'A': return RGB(122, 214, 80);
        case 'B': return RGB(255, 92, 84);
        case 'X': return RGB(84, 170, 255);
        case 'Y': return RGB(255, 206, 60);
    }
    return other;
}

static const uint32_t DARK = RGB(44, 50, 54), DARKER = RGB(22, 26, 29), PALE = RGB(236, 238, 240);

/* A hint's button, in the room the PSP's had. */
void art_button(CGContextRef c, const input_sign *s, input_kind_t device, input_button which, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1) {
    const CGFloat w = x1 - x0, h = y1 - y0, x = (x0 + x1) / 2, y = (y0 + y1) / 2;
    CGPathRef p;
    if (device == KIND_KEYBOARD) {
        /* A key: its side below its face. */
        const int wide = s->symbol == SIGN_TEXT && strlen(s->text) > 1;
        const CGFloat kw = wide || which == IN_L || which == IN_R || which == IN_START ? w : fmin(w, h), a = x - kw / 2;
        p = round_rect(a, y0, kw, h, h * 0.22);
        art_fill(c, p, DARKER);
        CGPathRelease(p);
        p = round_rect(a + 0.6, y0 + 0.4, kw - 1.2, h - h * 0.16, h * 0.18);
        shade(c, p, RGB(92, 98, 104), RGB(60, 66, 71));
        CGPathRelease(p);
        const CGFloat ky = y0 + (h - h * 0.12) / 2;
        if (s->symbol == SIGN_TEXT) draw_letters(c, s->text, x, ky, kw - 3, h * (wide ? 0.44 : 0.52), PALE);
        else draw_symbol(c, s->symbol, x, ky, h * 0.32, h * 0.09, PALE);
        return;
    }
    if (which == IN_START || which == IN_SELECT || which == IN_L || which == IN_R) {
        if (which == IN_L || which == IN_R) {
            const CGFloat big = h * 0.62, small = h * 0.2;
            const int left = which == IN_L;
            CGMutablePathRef m = CGPathCreateMutable();
            CGPathMoveToPoint(m, NULL, x, y0);
            CGPathAddArcToPoint(m, NULL, x1, y0, x1, y1, left ? small : big);
            CGPathAddArcToPoint(m, NULL, x1, y1, x0, y1, left ? big : small);
            CGPathAddArcToPoint(m, NULL, x0, y1, x0, y0, left ? small : big);
            CGPathAddArcToPoint(m, NULL, x0, y0, x1, y0, left ? big : small);
            CGPathCloseSubpath(m);
            p = m;
        } else p = round_rect(x0, y0, w, h, h / 2);
        shade(c, p, RGB(74, 81, 86), DARKER);
        CGPathRelease(p);
        if (s->symbol == SIGN_TEXT) draw_letters(c, s->text, x, y, w - h * 0.5, h * 0.5, PALE);
        else draw_symbol(c, s->symbol, x, y, h * 0.36, h * 0.1, PALE);
        return;
    }
    const CGFloat r = fmin(w, h) / 2;
    p = CGPathCreateWithEllipseInRect(CGRectMake(x - r, y - r, 2 * r, 2 * r), NULL);
    shade(c, p, RGB(74, 81, 86), DARKER);
    CGPathRelease(p);
    p = CGPathCreateWithEllipseInRect(CGRectMake(x - r * 0.9, y - r * 0.9, 1.8 * r, 1.8 * r), NULL);
    art_fill(c, p, DARK);
    CGPathRelease(p);
    if (s->symbol == SIGN_TEXT) draw_letters(c, s->text, x, y, r * 1.35, r * (s->text[1] ? 0.7 : 0.98), own_colour(device, s, PALE));
    else draw_symbol(c, s->symbol, x, y, r * 0.62, r * 0.15, PALE);
}

/* Arrows of the pad: "updown", "leftright" or all four. */
static void draw_arrows(CGContextRef c, const art_job *j, const char *which, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1) {
    static const CGFloat AT[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
    const CGFloat x = (x0 + x1) / 2, y = (y0 + y1) / 2;
    const int up = !strcmp(which, "updown"), side = !strcmp(which, "leftright");
    /* Whole, whatever was around them. */
    if (up || side) CGContextClearRect(c, CGRectMake(0, 0, j->w, j->h));
    const CGFloat size = up ? (x1 - x0) : side ? (y1 - y0) : (x1 - x0) * 0.42, far = up ? (y1 - y0) / 2 - size / 2 : (x1 - x0) / 2 - size / 2;
    for (int i = 0; i < 4; i++) {
        if ((up && i > 1) || (side && i < 2)) continue;
        const input_sign *s = &j->sign[IN_UP + i];
        const CGFloat cx = x + AT[i][0] * far, cy = y + AT[i][1] * far;
        CGPathRef p = round_rect(cx - size / 2, cy - size / 2, size, size, size * 0.24);
        shade(c, p, RGB(74, 81, 86), DARKER);
        CGPathRelease(p);
        if (s->symbol == SIGN_TEXT) { draw_letters(c, s->text, cx, cy, size * 0.8, size * 0.62, PALE); continue; }
        /* A solid head: a stem would be lost at this size. */
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, cx, cy);
        CGContextRotateCTM(c, s->symbol == SIGN_UP ? 0 : s->symbol == SIGN_DOWN ? M_PI : s->symbol == SIGN_LEFT ? -M_PI_2 : M_PI_2);
        const CGFloat t[3][2] = { { 0, -size * 0.33 }, { size * 0.36, size * 0.24 }, { -size * 0.36, size * 0.24 } };
        line_path(c, t, 3, 1);
        cg_fill_colour(c, PALE);
        CGContextFillPath(c);
        CGContextRestoreGState(c);
    }
}

/* A note of a song. Its colour says as much as its shape, and stays. */
static void draw_note(CGContextRef c, const art_job *j, input_button which, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1) {
    static const uint32_t COLOUR[8] = { RGB(8, 164, 112), RGB(112, 200, 236), RGB(236, 116, 172), RGB(234, 14, 52),
                                        RGB(234, 14, 52), RGB(112, 200, 236), RGB(236, 116, 172), RGB(8, 164, 112) };
    const input_sign *s = &j->sign[which];
    const CGFloat x = (x0 + x1) / 2, y = (y0 + y1) / 2, r = fmin(x1 - x0, y1 - y0) / 2;
    const uint32_t colour = COLOUR[which];
    const int arrow = which <= IN_RIGHT;
    CGPathRef p = CGPathCreateWithEllipseInRect(CGRectMake(x - r, y - r, 2 * r, 2 * r), NULL);
    shade(c, p, RGB(255, 255, 255), RGB(232, 234, 240));
    CGPathRelease(p);
    const CGFloat in = r * 0.8;
    if (!arrow) {
        if (j->device == KIND_KEYBOARD) p = round_rect(x - in * 0.86, y - in * 0.86, in * 1.72, in * 1.72, in * 0.36);
        else p = CGPathCreateWithEllipseInRect(CGRectMake(x - in, y - in, 2 * in, 2 * in), NULL);
        shade(c, p, RGB(58, 64, 68), RGB(20, 23, 26));
        CGPathRelease(p);
    }
    if (s->symbol == SIGN_TEXT) draw_letters(c, s->text, x, y, in * 1.4, in * (s->text[1] ? 0.7 : 1.04), colour);
    else draw_symbol(c, s->symbol, x, y, in * (arrow ? 0.98 : 0.84), in * (arrow ? 0.38 : 0.3), colour);
}

/* ---- lettering ----------------------------------------------------------------- */

typedef struct { const char *name; uint32_t top, bottom, edge, glow; CGFloat rim; int rainbow, lean; } style;
static const style STYLE[] = {
    { "normal", RGB(250, 255, 240), RGB(158, 204, 74), RGB(180, 0, 96), 0, 1.3, 0, 0 },
    { "expert", RGB(255, 246, 250), RGB(240, 124, 136), RGB(180, 0, 96), 0, 1.3, 0, 0 },
    { "easy", RGB(255, 255, 255), RGB(160, 208, 240), RGB(180, 0, 96), 0, 1.3, 0, 0 },
    { "challenge", RGB(255, 255, 250), RGB(250, 200, 110), RGB(180, 0, 96), 0, 1.3, 0, 0 },
    { "maxcombo", RGB(255, 255, 255), RGB(226, 222, 238), RGB(134, 72, 140), 0, 0.9, 0, 0 },
    { "brilliant", 0, 0, RGB(134, 72, 140), 0, 0.9, 1, 0 },
    { "great", RGB(252, 224, 238), RGB(240, 190, 218), RGB(134, 72, 140), 0, 0.9, 0, 0 },
    { "good", RGB(255, 238, 218), RGB(252, 210, 172), RGB(134, 72, 140), 0, 0.9, 0, 0 },
    { "fine", RGB(242, 250, 218), RGB(218, 234, 176), RGB(134, 72, 140), 0, 0.9, 0, 0 },
    { "miss", RGB(240, 230, 246), RGB(214, 200, 230), RGB(134, 72, 140), 0, 0.9, 0, 0 },
    { "score", RGB(206, 220, 255), RGB(244, 140, 170), RGB(214, 30, 118), 0, 1.4, 0, 0 },
    { "total", RGB(255, 190, 244), RGB(206, 214, 255), RGB(180, 96, 226), 0, 1.4, 0, 0 },
    { "push", RGB(255, 160, 214), RGB(255, 20, 160), RGB(255, 255, 255), 0, 1.3, 0, 0 },
    { "start", RGB(255, 188, 110), RGB(238, 112, 0), RGB(86, 48, 22), 0, 1.2, 0, 0 },
    { "startlit", RGB(255, 255, 255), RGB(255, 214, 120), RGB(238, 112, 0), 0, 1.2, 0, 0 },
    { "teal", RGB(64, 192, 206), RGB(0, 118, 134), RGB(255, 246, 150), 0, 1.5, 0, 0 },
    { "orange", RGB(255, 200, 110), RGB(244, 130, 20), RGB(255, 255, 255), 0, 1.5, 0, 0 },
    { "bad", RGB(20, 70, 170), RGB(0, 40, 120), RGB(255, 255, 255), 0x60000000, 1.7, 0, 1 },
    { "well", RGB(98, 200, 60), RGB(50, 160, 36), RGB(255, 255, 255), 0x60000000, 1.7, 0, 1 },
    { "perfect", 0, 0, RGB(255, 255, 255), 0x60000000, 1.7, 2, 1 },
    { "excellent", RGB(250, 150, 50), RGB(238, 104, 22), RGB(255, 255, 255), 0x60000000, 1.7, 0, 1 },
    { "wonderful", RGB(244, 30, 80), RGB(214, 0, 46), RGB(255, 255, 255), 0x60000000, 1.7, 0, 1 },
    { "combo", RGB(250, 150, 180), RGB(240, 100, 146), RGB(42, 20, 20), 0, 1.1, 0, 0 },
    { "flatbrilliant", 0, 0, 0, 0, 0, 1, 0 },
    { "flatgood", RGB(255, 236, 214), RGB(250, 220, 192), 0, 0, 0, 0, 0 },
    { "flatgreat", RGB(248, 216, 232), RGB(240, 196, 220), 0, 0, 0, 0, 0 },
    { "flatmiss", RGB(232, 218, 242), RGB(216, 200, 232), 0, 0, 0, 0, 0 },
    { "flatfine", RGB(236, 246, 208), RGB(220, 236, 184), 0, 0, 0, 0, 0 },
    { "hitbrilliant", 0, 0, RGB(255, 255, 255), 0, 1.5, 2, 0 },
    { "hitgreat", RGB(244, 30, 80), RGB(214, 0, 46), RGB(255, 255, 255), 0, 1.5, 0, 0 },
    { "hitgood", RGB(250, 150, 50), RGB(238, 104, 22), RGB(255, 255, 255), 0, 1.5, 0, 0 },
    { "hitfine", RGB(98, 200, 60), RGB(50, 160, 36), RGB(255, 255, 255), 0, 1.5, 0, 0 },
    { "hitmiss", RGB(20, 80, 180), RGB(0, 44, 130), RGB(255, 255, 255), 0, 1.5, 0, 0 },
    { "digit", RGB(255, 255, 255), RGB(255, 255, 255), 0, 0xC05B00B6, 0, 0, 0 },
    { "new", RGB(255, 255, 255), RGB(255, 255, 255), RGB(228, 0, 120), 0, 0, 0, 0 },
};

typedef struct { CGMutablePathRef path; CGFloat mid, half, rise; } bend;
static void bend_one(void *info, const CGPathElement *e) {
    static const int N[5] = { 1, 1, 2, 3, 0 };
    const bend *b = info;
    CGPoint v[3];
    for (int i = 0; i < N[e->type]; i++) {
        const CGFloat u = (e->points[i].x - b->mid) / b->half;
        v[i] = CGPointMake(e->points[i].x, e->points[i].y - b->rise * (1 - u * u));
    }
    switch (e->type) {
    case kCGPathElementMoveToPoint: CGPathMoveToPoint(b->path, NULL, v[0].x, v[0].y); break;
    case kCGPathElementAddLineToPoint: CGPathAddLineToPoint(b->path, NULL, v[0].x, v[0].y); break;
    case kCGPathElementAddQuadCurveToPoint: CGPathAddQuadCurveToPoint(b->path, NULL, v[0].x, v[0].y, v[1].x, v[1].y); break;
    case kCGPathElementAddCurveToPoint: CGPathAddCurveToPoint(b->path, NULL, v[0].x, v[0].y, v[1].x, v[1].y, v[2].x, v[2].y); break;
    case kCGPathElementCloseSubpath: CGPathCloseSubpath(b->path); break;
    }
}

static void draw_word(CGContextRef c, const char *name, const char *text, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1, int arc) {
    const style *s = &STYLE[0];
    for (size_t i = 0; i < sizeof STYLE / sizeof *STYLE; i++) if (!strcmp(STYLE[i].name, name)) s = &STYLE[i];
    CGFloat wide;
    CTFontRef font = art_font(ART_HEAVY, 100);
    CGPathRef p = cg_outline(text, font, &wide);
    cg_font_release(font);
    const CGRect b = CGPathGetPathBoundingBox(p);
    if (CGRectIsNull(b) || b.size.width <= 0) { CGPathRelease(p); return; }
    if (!strcmp(name, "new")) {
        CGPathRef plate = round_rect(x0, y0, x1 - x0, y1 - y0, 3);
        shade(c, plate, RGB(240, 30, 140), RGB(206, 0, 104));
        CGPathRelease(plate);
        x0 += 2; x1 -= 2; y0 += 2.6; y1 -= 2.6;
    }
    const CGFloat rim = s->rim, shadow = s->glow && rim > 0 ? 1.2 : 0;
    const CGFloat w = x1 - x0 - 2 * rim - shadow, h = (y1 - y0) * (arc ? 0.72 : 1) - 2 * rim - shadow, lean = s->lean ? -0.12 : 0;
    const CGFloat kx = w / (b.size.width - lean * b.size.height), ky = h / b.size.height;
    const CGAffineTransform t = { kx, 0, lean * ky * kx / ky, ky, x0 + rim - CGRectGetMinX(b) * kx - lean * kx * CGRectGetMaxY(b), y1 - rim - shadow - CGRectGetMaxY(b) * ky };
    CGPathRef q = CGPathCreateCopyByTransformingPath(p, &t);
    CGPathRelease(p);
    if (arc) {
        /* Bent upwards in the middle, point by point. */
        bend to = { CGPathCreateMutable(), (x0 + x1) / 2, (x1 - x0) / 2, (y1 - y0) * 0.28 };
        CGPathApply(q, &to, bend_one);
        CGPathRelease(q);
        q = to.path;
    }
    if (rim > 0) {
        CGContextSaveGState(c);
        if (s->glow) cg_shadow(c, 0, -4, 6, s->glow);
        CGContextAddPath(c, q);
        cg_stroke_colour(c, s->edge);
        CGContextSetLineWidth(c, 2 * rim);
        CGContextStrokePath(c);
        CGContextRestoreGState(c);
    }
    if (s->glow && !(rim > 0)) {
        const CGFloat k = CGContextGetUserSpaceToDeviceSpaceTransform(c).a;
        CGContextSaveGState(c);
        cg_shadow(c, 1.6 * k, -3 * k, 1.8 * k, s->glow);
        art_fill(c, q, s->top);
        CGContextRestoreGState(c);
    }
    if (s->rainbow) {
        static const uint32_t PASTEL[6] = { RGB(250, 130, 160), RGB(250, 170, 190), RGB(130, 224, 240), RGB(180, 240, 170), RGB(252, 240, 130), RGB(252, 160, 150) };
        static const uint32_t VIVID[6] = { RGB(140, 170, 60), RGB(226, 90, 50), RGB(226, 30, 90), RGB(70, 130, 200), RGB(100, 190, 150), RGB(250, 206, 30) };
        const uint32_t *set = s->rainbow == 1 ? PASTEL : VIVID;
        CGContextSaveGState(c);
        CGContextAddPath(c, q);
        CGContextClip(c);
        cg_line_gradient(c, set, 6, CGPointMake(x0, 0), CGPointMake(x1, 0));
        CGContextRestoreGState(c);
    } else shade(c, q, s->top, s->bottom);
    CGPathRelease(q);
}

/* NOW LOADING: letters of thick strokes with round ends, a light line between one stroke and the next. */
typedef struct { const char *name; uint32_t colour; float line[4][4]; float thick; } stroked;
static const stroked STROKED[] = {
    { "N", RGB(0, 172, 208), { { 3.6f, 3.8f, 3.6f, 12.2f }, { 12, 3.8f, 12, 12.2f }, { 3.6f, 3.8f, 12, 12.2f } }, 7 },
    { "W", RGB(124, 190, 40), { { 16, 3.8f, 16, 12.2f }, { 24.5f, 3.8f, 24.5f, 12.2f }, { 7.5f, 3.8f, 15.6f, 12.2f }, { 16.4f, 3.8f, 24.5f, 12.2f } }, 7 },
    { "L", RGB(0, 166, 154), { { 5.6f, 11.4f, 9.4f, 11.4f }, { 5.6f, 3.6f, 5.6f, 11.4f } }, 7 },
    { "A", RGB(0, 172, 208), { { 4.3f, 3.8f, 4.3f, 12.2f }, { 4.3f, 3.8f, 12.2f, 12.2f } }, 7 },
    { "I", RGB(0, 166, 154), { { 3.6f, 3.6f, 3.6f, 11.6f } }, 6.8f },
    { "dot", RGB(0, 166, 154), { { 3.6f, 3.5f, 3.6f, 3.5f } }, 4.8f },
};

static void draw_stroked(CGContextRef c, const char *name) {
    const uint32_t green = RGB(124, 190, 40), light = 0x60FFFFFF;
    CGContextSetLineCap(c, kCGLineCapRound);
    for (size_t i = 0; i < sizeof STROKED / sizeof *STROKED; i++) {
        const stroked *s = &STROKED[i];
        if (strcmp(s->name, name)) continue;
        for (int k = 0; k < 4 && s->line[k][0] > 0; k++)
            for (int inner = k == 0; inner < 2; inner++) {
                /* The light line only where there is another stroke below. */
                CGContextSaveGState(c);
                if (!inner) CGContextSetBlendMode(c, kCGBlendModeSourceAtop);
                cg_stroke_colour(c, inner ? s->colour : light);
                CGContextSetLineWidth(c, s->thick + (inner ? 0 : 0.9));
                CGContextMoveToPoint(c, s->line[k][0], s->line[k][1]);
                CGContextAddLineToPoint(c, s->line[k][2], s->line[k][3]);
                CGContextStrokePath(c);
                CGContextRestoreGState(c);
            }
        return;
    }
    CGMutablePathRef p = CGPathCreateMutable();
    if (!strcmp(name, "O")) {
        CGPathAddEllipseInRect(p, NULL, CGRectMake(0.4, 0.4, 15.2, 15.2));
        shade(c, p, RGB(0, 96, 56), RGB(112, 196, 66));
        cg_fill_colour(c, RGB(255, 255, 255));
        CGContextFillEllipseInRect(c, CGRectMake(4.6, 5.8, 8.4, 8.4));
        cg_fill_colour(c, RGB(255, 240, 70));
        CGContextFillEllipseInRect(c, CGRectMake(5.6, 3.8, 3, 1.1));
    } else if (!strcmp(name, "D")) {
        CGPathMoveToPoint(p, NULL, 3.6, 0.7);
        CGPathAddLineToPoint(p, NULL, 7.8, 0.7);
        CGPathAddArc(p, NULL, 7.8, 8, 7.3, -M_PI_2, M_PI_2, 0);
        CGPathAddLineToPoint(p, NULL, 3.6, 15.3);
        CGPathAddArc(p, NULL, 3.6, 12, 3.3, M_PI_2, M_PI, 0);
        CGPathAddArc(p, NULL, 3.6, 4, 3.3, M_PI, 3 * M_PI_2, 0);
        CGPathCloseSubpath(p);
        art_fill(c, p, green);
    } else if (!strcmp(name, "G")) {
        CGPathMoveToPoint(p, NULL, 8, 0.7);
        CGPathAddLineToPoint(p, NULL, 11.6, 0.7);
        CGPathAddArc(p, NULL, 11.6, 3.7, 3, -M_PI_2, M_PI_4, 0);
        CGPathAddLineToPoint(p, NULL, 12.4, 7.4);
        CGPathAddLineToPoint(p, NULL, 14.8, 8.4);
        CGPathAddLineToPoint(p, NULL, 14.8, 12.2);
        CGPathAddArc(p, NULL, 11.7, 12.2, 3.1, 0, M_PI_2, 0);
        CGPathAddLineToPoint(p, NULL, 8, 15.3);
        CGPathAddArc(p, NULL, 8, 8, 7.3, M_PI_2, 3 * M_PI_2, 0);
        CGPathCloseSubpath(p);
        art_fill(c, p, green);
    }
    if (strcmp(name, "O")) {
        cg_fill_colour(c, light);
        CGContextFillRect(c, name[0] == 'D' ? CGRectMake(7.2, 0.9, 0.5, 14.2) : CGRectMake(8.2, 0.9, 0.5, 6.8));
    }
    CGPathRelease(p);
}

/* ---- pixels, dots and small shapes ----------------------------------------------- */

/* Pixel art is squares, however large it is shown: each pixel as it is. `out` is k times j's picture. */
static void draw_pixels(uint32_t *out, const art_job *j, int k, int x0, int y0, int x1, int y1) {
    const int wide = j->w * k;
    x0 = x0 < 0 ? 0 : x0; y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > j->w ? j->w : x1; y1 = y1 > j->h ? j->h : y1;
    if (x0 >= x1) return;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = out + (size_t)(y * k) * (size_t)wide;
        for (int x = x0; x < x1; x++) for (int i = 0; i < k; i++) row[x * k + i] = j->px[y * j->w + x];
        for (int i = 1; i < k; i++) memcpy(row + i * wide + x0 * k, row + x0 * k, (size_t)((x1 - x0) * k) * 4);
    }
}

/* The panels of lamps behind the menus and the song: round lamps, lit or not, on near black. They are not quite in
 * even rows, and the pictures are laid side by side with lamps across the seams, so each lamp is measured. */
#define PANEL 0xFF151823u
static float lamp_part(uint32_t p, uint32_t lamp) {        /* how much of the pixel it covers */
    float dot = 0, len = 0;
    for (int s = 0; s < 24; s += 8) {
        const float under = (float)(PANEL >> s & 255), e = (float)(lamp >> s & 255) - under;
        dot += ((float)(p >> s & 255) - under) * e;
        len += e * e;
    }
    return len > 0 ? fminf(1, fmaxf(0, dot / len)) : 0;
}

static void draw_dots(CGContextRef c, const art_job *j) {
    static const uint32_t LAMP[3] = { RGB(105, 83, 80), RGB(167, 206, 88), RGB(188, 24, 134) };
    const int w = j->w, h = j->h;
    int8_t *is = malloc((size_t)(w * h));
    int *stack = malloc((size_t)(w * h) * sizeof *stack), lamps = 0;
    struct { double left, right, top, bottom; int lamp; } *found = malloc((size_t)(w * h) * sizeof *found);
    if (!is || !stack || !found) { free(is); free(stack); free(found); return; }
    double wide = 0;
    int whole = 0;
    for (int i = 0; i < w * h; i++) {
        is[i] = -1;
        for (int l = 0; l < 3; l++) {
            int off = 0;
            for (int s = 0; s < 24; s += 8) off += abs((int)(j->px[i] >> s & 255) - (int)(LAMP[l] >> s & 255));
            if (off < 24) is[i] = (int8_t)l;
        }
    }
    cg_fill_colour(c, PANEL);
    CGContextFillRect(c, CGRectMake(0, 0, w, h));
    for (int i = 0; i < w * h; i++) {
        if (is[i] < 0) continue;
        const int lamp = is[i];
        int n = 0, x0 = w, x1 = -1, y0 = h, y1 = -1;
        stack[n++] = i;
        is[i] = -1;
        while (n) {
            const int at = stack[--n], x = at % w, y = at / w;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
            if (x > 0 && is[at - 1] == lamp) { is[at - 1] = -1; stack[n++] = at - 1; }
            if (x < w - 1 && is[at + 1] == lamp) { is[at + 1] = -1; stack[n++] = at + 1; }
            if (y > 0 && is[at - w] == lamp) { is[at - w] = -1; stack[n++] = at - w; }
            if (y < h - 1 && is[at + w] == lamp) { is[at + w] = -1; stack[n++] = at + w; }
        }
        /* Its sides, by what it covers of the pixels next to its whole ones. */
        const int mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
        const double left = x0 - (x0 > 0 ? lamp_part(j->px[my * w + x0 - 1], LAMP[lamp]) : 0);
        const double right = x1 + 1 + (x1 < w - 1 ? lamp_part(j->px[my * w + x1 + 1], LAMP[lamp]) : 0);
        const double top = y0 - (y0 > 0 ? lamp_part(j->px[(y0 - 1) * w + mx], LAMP[lamp]) : 0);
        const double bottom = y1 + 1 + (y1 < h - 1 ? lamp_part(j->px[(y1 + 1) * w + mx], LAMP[lamp]) : 0);
        found[lamps].left = x0 > 0 ? left : -1;
        found[lamps].right = x1 < w - 1 ? right : w + 1;
        found[lamps].top = y0 > 0 ? top : -1;
        found[lamps].bottom = y1 < h - 1 ? bottom : h + 1;
        found[lamps++].lamp = lamp;
        if (x0 > 0 && x1 < w - 1 && y0 > 0 && y1 < h - 1) { wide += (right - left + bottom - top) / 2; whole++; }
    }
    /* All of a panel's are of a size, and those cut by an edge show where they are by their other side. */
    const double R = whole ? wide / whole / 2 : 3.2;
    for (int i = 0; i < lamps; i++) {
        const double x = found[i].left < 0 ? found[i].right - R : found[i].right > w ? found[i].left + R : (found[i].left + found[i].right) / 2;
        const double y = found[i].top < 0 ? found[i].bottom - R : found[i].bottom > h ? found[i].top + R : (found[i].top + found[i].bottom) / 2;
        cg_fill_colour(c, LAMP[found[i].lamp]);
        CGContextFillEllipseInRect(c, CGRectMake(x - R, y - R, 2 * R, 2 * R));
    }
    free(found);
    free(is);
    free(stack);
}

static CGPathRef star_path(CGFloat x, CGFloat y, CGFloat r, CGFloat inner, int points) {
    CGMutablePathRef p = CGPathCreateMutable();
    for (int i = 0; i < 2 * points; i++) {
        const CGFloat a = M_PI * i / points, d = i & 1 ? r * inner : r;
        if (i) CGPathAddLineToPoint(p, NULL, x + d * sin(a), y - d * cos(a)); else CGPathMoveToPoint(p, NULL, x, y - d);
    }
    CGPathCloseSubpath(p);
    return p;
}

/* Lit from within, on a shadow of its own. */
static void draw_golden(CGContextRef c, CGPathRef p, CGFloat x, CGFloat y, CGFloat r, CGFloat round) {
    static const CGFloat AT[3] = { 0, 0.45, 1 };
    CGContextSaveGState(c);
    const CGFloat k = CGContextGetUserSpaceToDeviceSpaceTransform(c).a;
    cg_shadow(c, 0, -r * 0.12 * k, r * 0.6 * k, RGB(120, 52, 8));
    for (int i = 0; i < 2; i++) {                       /* twice: one shadow is too pale */
        CGContextAddPath(c, p);
        cg_fill_colour(c, RGB(236, 190, 58));
        cg_stroke_colour(c, RGB(236, 190, 58));
        CGContextSetLineWidth(c, round);
        CGContextDrawPath(c, kCGPathFillStroke);
    }
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    cg_round_gradient(c, (const uint32_t[]){ RGB(255, 253, 240), RGB(255, 234, 150), RGB(246, 208, 80) }, AT, 3, CGPointMake(x, y), r);
    CGContextRestoreGState(c);
}

/* Small pictures with too few pixels to follow: the star and the dot of a song's level, the note beside its
 * name, and the parts of the song's effects. The last are light to be added, on black. */
static void draw_shape(CGContextRef c, const char *name, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1) {
    const CGFloat x = (x0 + x1) / 2, y = (y0 + y1) / 2, r = (x1 - x0) / 2;
    const CGRect all = CGRectMake(x0, y0, x1 - x0, y1 - y0);
    const uint32_t white = RGB(255, 255, 255);
    CGPathRef p;
    CGContextSaveGState(c);
    CGContextClipToRect(c, all);
    if (!strncmp(name, "light", 5)) { cg_fill_colour(c, RGB(0, 0, 0)); CGContextFillRect(c, all); }
    if (!strcmp(name, "star")) {
        p = star_path(x, y, r * 0.61, 0.5, 5);
        draw_golden(c, p, x, y, r * 0.61, r * 0.1);
        CGPathRelease(p);
    } else if (!strcmp(name, "dot")) {
        p = CGPathCreateWithEllipseInRect(CGRectMake(x - r * 0.5, y - r * 0.5, r, r), NULL);
        draw_golden(c, p, x, y, r * 0.5, r * 0.04);
        CGPathRelease(p);
    } else if (!strcmp(name, "lives")) {
        /* The lamps of the life bar, ten each for low, middling and good. */
        static const uint32_t LIFE[] = { RGB(169, 0, 68), RGB(233, 75, 36), RGB(242, 145, 0) };
        for (int i = 0; i < 30; i++) {
            cg_fill_colour(c, LIFE[i / 10]);
            CGContextFillEllipseInRect(c, CGRectMake(x0 + i / 10 * 40 + i % 5 * 6.5 + 3.5 - 2.7, y0 + (i % 10 / 5) * 6 + 3.5 - 2.7, 5.4, 5.4));
        }
    } else if (!strcmp(name, "score")) {
        /* The digits of the score, of upright and level bars: left, top, right, bottom. */
        static const float T = 0.8f, A = 5.7f, M = 6.7f, N = 8.7f, U = 9.6f, B = 14.7f;
        static const float BAR[][4] = {
            { 1.75, T, 9.9, A }, { 1.75, U, 9.9, B }, { 1.75, T, 4, B }, { 7.7, T, 9.9, B },
            { 14, T, 17.65, A }, { 15.5, T, 17.65, B },
            { 22, T, 30.2, A }, { 27.3, T, 30.2, N }, { 22, M, 30.2, N }, { 22, M, 24.7, B }, { 22, U, 30.2, B },
            { 34, T, 42.4, A }, { 34, M, 42.4, N }, { 34, U, 42.4, B }, { 39.8, T, 42.4, B },
            { 47.2, T, 49.4, 10 }, { 47.2, 5, 55.4, 10 }, { 53.2, T, 55.4, B },
            { 60.5, T, 68.7, A }, { 60.5, T, 63, N }, { 60.5, M, 68.7, N }, { 66, M, 68.7, B }, { 60.5, U, 68.7, B },
            { 73.6, T, 81.9, A }, { 73.6, T, 76.1, B }, { 73.6, M, 81.9, N }, { 79.3, M, 81.9, B }, { 73.6, U, 81.9, B },
            { 85.75, T, 94, A }, { 91.75, T, 94, B },
            { 96.95, T, 105.2, A }, { 96.95, M, 105.2, N }, { 96.95, U, 105.2, B }, { 96.95, T, 99.5, B }, { 102.6, T, 105.2, B },
            { 110, T, 118.25, A }, { 110, T, 112.6, N }, { 110, M, 118.25, N }, { 116, T, 118.25, B } };
        const CGFloat round = 2;
        CGContextSetLineJoin(c, kCGLineJoinRound);
        for (int white_now = 0; white_now < 2; white_now++) {
            cg_fill_colour(c, white_now ? white : RGB(35, 23, 21));
            cg_stroke_colour(c, white_now ? white : RGB(35, 23, 21));
            CGContextSetLineWidth(c, white_now ? round : round + 2.4);
            for (size_t i = 0; i < sizeof BAR / sizeof *BAR; i++) {
                const CGRect bar = CGRectInset(CGRectMake(x0 + BAR[i][0], y0 + BAR[i][1], BAR[i][2] - BAR[i][0], BAR[i][3] - BAR[i][1]), round / 2, round / 2);
                CGContextFillRect(c, bar);
                CGContextStrokeRect(c, bar);
            }
        }
    } else if (!strcmp(name, "rscore")) {
        /* Sharp HD vector version of the chunky blocky results-screen digits 0..9 (128x16 sheet). */
        static const float T = 1.0f, A = 5.0f, M = 6.4f, N = 8.4f, U = 9.8f, B = 14.0f;
        static const float BAR[][4] = {
            /* 0 */ { 1.2f, T, 3.3f, B }, { 6.7f, T, 8.8f, B }, { 1.2f, T, 8.8f, 5.2f }, { 1.2f, 9.8f, 8.8f, B },
            /* 1 */ { 12.0f, T, 15.8f, 4.8f }, { 13.5f, T, 15.8f, B },
            /* 2 */ { 19.2f, T, 26.8f, A }, { 24.5f, T, 26.8f, N }, { 19.2f, M, 26.8f, N }, { 19.2f, M, 21.6f, B }, { 19.2f, U, 26.8f, B },
            /* 3 */ { 30.2f, T, 37.8f, A }, { 30.2f, M, 37.8f, N }, { 30.2f, U, 37.8f, B }, { 35.5f, T, 37.8f, B },
            /* 4 */ { 41.2f, T, 43.6f, 9.6f }, { 41.2f, 5.6f, 48.8f, 9.6f }, { 46.5f, T, 48.8f, B },
            /* 5 */ { 52.2f, T, 59.8f, A }, { 52.2f, T, 54.5f, N }, { 52.2f, M, 59.8f, N }, { 57.5f, M, 59.8f, B }, { 52.2f, U, 59.8f, B },
            /* 6 */ { 63.2f, T, 70.8f, A }, { 63.2f, T, 65.5f, B }, { 63.2f, M, 70.8f, N }, { 68.5f, M, 70.8f, B }, { 63.2f, U, 70.8f, B },
            /* 7 */ { 74.2f, T, 81.8f, 5.4f }, { 79.5f, T, 81.8f, B },
            /* 8 */ { 85.2f, T, 92.8f, A }, { 85.2f, M, 92.8f, N }, { 85.2f, U, 92.8f, B }, { 85.2f, T, 87.5f, B }, { 90.5f, T, 92.8f, B },
            /* 9 */ { 96.2f, T, 103.8f, A }, { 96.2f, T, 98.5f, 9.2f }, { 96.2f, 6.8f, 103.8f, 9.2f }, { 101.5f, T, 103.8f, B },
        };
        const CGFloat round = 1.0;
        CGContextSetLineJoin(c, kCGLineJoinRound);
        cg_fill_colour(c, white);
        cg_stroke_colour(c, white);
        CGContextSetLineWidth(c, round);
        for (size_t i = 0; i < sizeof BAR / sizeof *BAR; i++) {
            const CGRect bar = CGRectInset(CGRectMake(x0 + BAR[i][0], y0 + BAR[i][1], BAR[i][2] - BAR[i][0], BAR[i][3] - BAR[i][1]), round / 2, round / 2);
            CGContextFillRect(c, bar);
            CGContextStrokeRect(c, bar);
        }
    } else if (!strcmp(name, "note")) {
        /* In a room of 16 by 17. */
        CGMutablePathRef m = CGPathCreateMutable();
        CGContextTranslateCTM(c, x0, y0);
        CGContextScaleCTM(c, (x1 - x0) / 16, (y1 - y0) / 17);
        CGPathMoveToPoint(m, NULL, 5.2, 8);
        CGPathAddLineToPoint(m, NULL, 5.2, 3.2);
        CGPathAddQuadCurveToPoint(m, NULL, 5.2, 1, 7.4, 1);
        CGPathAddLineToPoint(m, NULL, 9.6, 1);
        CGPathAddQuadCurveToPoint(m, NULL, 11.4, 1.1, 11.9, 2.9);
        CGPathAddQuadCurveToPoint(m, NULL, 12.4, 4.6, 14.2, 4.8);
        CGPathAddLineToPoint(m, NULL, 15, 4.9);
        CGPathAddQuadCurveToPoint(m, NULL, 15.9, 5.1, 15.6, 6);
        CGPathAddQuadCurveToPoint(m, NULL, 14.9, 7.8, 13, 7.6);
        CGPathAddLineToPoint(m, NULL, 9.9, 7.4);
        CGPathAddLineToPoint(m, NULL, 9.9, 12.2);
        CGPathAddQuadCurveToPoint(m, NULL, 9.9, 15.4, 6.8, 15.4);
        CGPathAddLineToPoint(m, NULL, 4, 15.4);
        CGPathAddQuadCurveToPoint(m, NULL, 0.7, 15.4, 0.7, 11.7);
        CGPathAddQuadCurveToPoint(m, NULL, 0.7, 8, 4, 8);
        CGPathCloseSubpath(m);
        const CGFloat k = CGContextGetUserSpaceToDeviceSpaceTransform(c).a;
        CGContextSaveGState(c);
        cg_shadow(c, 0.7 * k, -0.7 * k, 2.6 * k, RGB(182, 0, 91));
        art_fill(c, m, RGB(182, 0, 91));
        CGContextRestoreGState(c);
        shade(c, m, RGB(255, 252, 253), RGB(238, 146, 168));
        cg_stroke_colour(c, RGB(228, 126, 158));
        CGContextSetLineWidth(c, 0.7);
        CGContextMoveToPoint(c, 5.4, 8.4);
        CGContextAddLineToPoint(c, 5.4, 14.9);
        CGContextStrokePath(c);
        CGPathRelease(m);
    } else if (!strncmp(name, "aim", 3)) {
        /* Where a note is to be hit. */
        static const struct { const char *name; uint32_t line, glow; float thick; } AIM[] = {
            { "aimgreen", RGB(200, 236, 222), RGB(0, 154, 112), 0.09f }, { "aimred", RGB(244, 128, 146), RGB(200, 0, 63), 0.09f },
            { "aimblue", RGB(140, 208, 255), RGB(10, 124, 206), 0.09f }, { "aimpink", RGB(246, 193, 216), RGB(200, 0, 63), 0.14f } };
        const CGFloat k = CGContextGetUserSpaceToDeviceSpaceTransform(c).a, around = r * 0.7125;
        for (size_t i = 0; i < sizeof AIM / sizeof *AIM; i++) {
            if (strcmp(AIM[i].name, name)) continue;
            const CGFloat thick = r * AIM[i].thick;
            for (int line = 0; line < 2; line++) {
                /* The glow first, all of it, then the lines. */
                CGContextSaveGState(c);
                cg_stroke_colour(c, line ? AIM[i].line : AIM[i].glow);
                cg_fill_colour(c, line && AIM[i].thick < 0.1f ? AIM[i].glow : AIM[i].line);
                CGContextSetLineWidth(c, line ? thick : thick * 1.7);
                CGContextSetLineCap(c, line ? kCGLineCapButt : kCGLineCapRound);
                if (!line) cg_shadow(c, 0, 0, r * 0.12 * k, AIM[i].glow);
                for (int q = 0; q < 4; q++) {
                    const CGFloat a = M_PI_4 + q * M_PI_2;
                    CGContextAddArc(c, x, y, around, a + 0.13, a + M_PI_2 - 0.13, 0);
                    CGContextStrokePath(c);
                    CGContextMoveToPoint(c, x + cos(a) * r * 0.66, y + sin(a) * r * 0.66);
                    CGContextAddLineToPoint(c, x + cos(a) * r * 0.95, y + sin(a) * r * 0.95);
                    CGContextStrokePath(c);
                }
                if (line) CGContextFillEllipseInRect(c, CGRectMake(x - r * 0.085, y - r * 0.085, r * 0.17, r * 0.17));
                CGContextRestoreGState(c);
            }
        }
    } else if (!strcmp(name, "lightspark")) {
        CGMutablePathRef m = CGPathCreateMutable();
        const CGFloat far = r * 0.9, thin = r * 0.07;
        for (int i = 0; i < 4; i++) {
            const CGAffineTransform t = CGAffineTransformRotate(CGAffineTransformMakeTranslation(x, y), i * M_PI_2);
            if (i) CGPathAddLineToPoint(m, &t, -thin, -far); else CGPathMoveToPoint(m, &t, -thin, -far);
            CGPathAddLineToPoint(m, &t, thin, -far);
            CGPathAddQuadCurveToPoint(m, &t, r * 0.04, -r * 0.04, far, -thin);
        }
        CGPathCloseSubpath(m);
        art_fill(c, m, white);
        CGPathRelease(m);
    } else if (!strcmp(name, "lightring")) {
        cg_stroke_colour(c, white);
        CGContextSetLineWidth(c, r * 0.13);
        CGContextStrokeEllipseInRect(c, CGRectMake(x - r * 0.75, y - r * 0.75, r * 1.5, r * 1.5));
    } else if (!strcmp(name, "lightstar")) {
        p = star_path(x, y + r * 0.06, r * 0.8, 0.52, 5);
        CGContextAddPath(c, p);
        cg_stroke_colour(c, RGB(236, 236, 236));
        CGContextSetLineWidth(c, r * 0.2);
        CGContextStrokePath(c);
        CGPathRelease(p);
    } else if (!strcmp(name, "lightdisc")) {
        cg_fill_colour(c, white);
        CGContextFillEllipseInRect(c, CGRectMake(x - r * 0.91, y - r * 0.91, r * 1.82, r * 1.82));
    } else if (!strcmp(name, "lightnote")) {
        /* In a room of 32 by 32: grey, with a white line about it. */
        CGMutablePathRef m = CGPathCreateMutable();
        const CGAffineTransform t = CGAffineTransformRotate(CGAffineTransformMakeTranslation(9.6, 24.6), -0.25);
        CGContextTranslateCTM(c, x0, y0);
        CGContextScaleCTM(c, r / 16, r / 16);
        CGPathMoveToPoint(m, NULL, 13.7, 25);
        CGPathAddLineToPoint(m, NULL, 13.7, 3.8);
        CGPathAddLineToPoint(m, NULL, 15.4, 3.8);
        CGPathAddCurveToPoint(m, NULL, 16, 9.5, 26.5, 10, 24.4, 19);
        CGPathAddQuadCurveToPoint(m, NULL, 23.6, 22.4, 21.2, 23);
        CGPathAddCurveToPoint(m, NULL, 23.6, 17, 21.2, 14, 15.4, 12.6);
        CGPathAddLineToPoint(m, NULL, 15.4, 25);
        CGPathCloseSubpath(m);
        for (int i = 0; i < 2; i++) {
            CGContextAddPath(c, m);
            CGPathRef head = CGPathCreateWithEllipseInRect(CGRectMake(-5.4, -3.6, 10.8, 7.2), &t);
            CGContextAddPath(c, head);
            CGPathRelease(head);
            const uint32_t colour = i ? RGB(112, 112, 112) : RGB(236, 236, 236);
            cg_stroke_colour(c, colour);
            cg_fill_colour(c, colour);
            CGContextSetLineWidth(c, 2);
            CGContextDrawPath(c, i ? kCGPathFill : kCGPathFillStroke);
        }
        CGPathRelease(m);
    } else if (!strcmp(name, "lightfade") || !strcmp(name, "lightfire")) {
        /* From nothing at the top to all of the colour, and on down. */
        const int fire = !strcmp(name, "lightfire");
        const CGFloat from = y0 + (y1 - y0) * (fire ? 0 : 0.17), to = y0 + (y1 - y0) * (fire ? 0.3 : 0.6);
        CGPathRef top = CGPathCreateWithRect(CGRectMake(x0, from, x1 - x0, to - from), NULL), rest = CGPathCreateWithRect(CGRectMake(x0, to - 0.02, x1 - x0, y1 - to + 0.02), NULL);
        const uint32_t colour = fire ? RGB(255, 60, 30) : white;
        shade(c, top, RGB(0, 0, 0), colour);
        art_fill(c, rest, colour);
        CGPathRelease(top);
        CGPathRelease(rest);
    } else if (!strcmp(name, "lightred") || !strcmp(name, "lightgreen")) {
        cg_fill_colour(c, name[5] == 'r' ? RGB(100, 50, 20) : RGB(20, 100, 20));
        CGContextFillEllipseInRect(c, CGRectMake(x - 4, y - 4, 8, 8));
    }
    CGContextRestoreGState(c);
}

/* A recipe is parts with '|' between: button, arrows, note, stroke, shape, pixels, dots, word or arc, its name, where it
 * goes (left, top, right, bottom), and for the last two what it says. The rest of the picture is enlarged, but
 * for "blank" as the first part: then there is no rest. "sheet" alone is a song's picture: see is_sheet.
 * "striped" alone is one of the plates of the lists: see enlarge_striped. */
/* The game's logo, over its picture: see tools/logo.py. */
static CGMutablePathRef logo_path(const char *s) {
    CGMutablePathRef p = CGPathCreateMutable();
    while (*s) {
        const char kind = *s++;
        double v[6];
        char *end;
        for (int i = 0, n = kind == 'Z' ? 0 : kind == 'C' ? 6 : 2; i < n; i++) { v[i] = strtod(s, &end); s = end; }
        if (kind == 'M') CGPathMoveToPoint(p, NULL, v[0], v[1]);
        else if (kind == 'L') CGPathAddLineToPoint(p, NULL, v[0], v[1]);
        else if (kind == 'C') CGPathAddCurveToPoint(p, NULL, v[0], v[1], v[2], v[3], v[4], v[5]);
        else CGPathCloseSubpath(p);
    }
    return p;
}
static void draw_logo(CGContextRef c) {
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, LOGO_X, LOGO_Y);
    CGContextScaleCTM(c, LOGO_SCALE, LOGO_SCALE);
    for (size_t i = 0; i < sizeof LOGO / sizeof *LOGO; i++) {
        const logo_step *s = &LOGO[i];
        CGMutablePathRef p = logo_path(s->path);
        CGContextSaveGState(c);
        if (s->kind == LOGO_INSIDE || s->kind == LOGO_SHADE) { CGContextAddPath(c, p); CGContextClip(c); }
        if (s->kind == LOGO_SHADE) {
            cg_line_gradient(c, (const uint32_t[]){ s->colour, s->colour, s->to, s->to }, 4, CGPointMake(s->v[0] * 2 - s->v[2], s->v[1] * 2 - s->v[3]), CGPointMake(s->v[2] * 2 - s->v[0], s->v[3] * 2 - s->v[1]));
        } else {
            CGContextAddPath(c, p);
            cg_fill_colour(c, s->colour);
            cg_stroke_colour(c, s->colour);
            CGContextSetLineWidth(c, s->v[0]);
            CGContextSetLineJoin(c, s->kind == LOGO_ROUND ? kCGLineJoinRound : kCGLineJoinMiter);
            if (s->kind == LOGO_FILL) CGContextFillPath(c); else CGContextStrokePath(c);
        }
        CGContextRestoreGState(c);
        CGPathRelease(p);
    }
    CGContextRestoreGState(c);
}

static void draw_recipe(CGContextRef c, const art_job *j) {
    static const char *const BUTTON[] = { "up", "down", "left", "right", "circle", "cross", "square", "triangle", "l", "r", "start", "select" };
    for (const char *s = j->recipe; s && *s; ) {
        char kind[16], name[16], text[64] = "";
        float x0, y0, x1, y1;
        int used = 0;
        if (sscanf(s, "%15s %15s %f %f %f %f%n", kind, name, &x0, &y0, &x1, &y1, &used) < 6) return;
        const char *end = s + used, *stop = strchr(end, '|');
        const int whole = x0 <= 0 && y0 <= 0 && x1 >= (float)j->w && y1 >= (float)j->h;
        if (!strcmp(kind, "pixels") || !strcmp(kind, "blank")) { s = stop ? stop + 1 : NULL; continue; }      /* see art_make */
        if (*end == ' ') snprintf(text, sizeof text, "%.*s", (int)(stop ? stop - end - 1 : (long)strlen(end + 1)), end + 1);
        const float round = !strcmp(kind, "shape") ? 0 : 1;
        if (!whole) CGContextClearRect(c, CGRectMake(x0 - round, y0 - round, x1 - x0 + 2 * round, y1 - y0 + 2 * round));
        int which = -1;
        for (int i = 0; i < 12; i++) if (!strcmp(name, BUTTON[i])) which = i;
        if (!strcmp(kind, "word") || !strcmp(kind, "arc")) draw_word(c, name, text, x0, y0, x1, y1, kind[0] == 'a');
        else if (!strcmp(kind, "stroke")) draw_stroked(c, name);
        else if (!strcmp(kind, "dots")) draw_dots(c, j);
        else if (!strcmp(kind, "logo")) draw_logo(c);
        else if (!strcmp(kind, "shape")) draw_shape(c, name, x0, y0, x1, y1);
        else if (!strcmp(kind, "arrows")) draw_arrows(c, j, name, x0, y0, x1, y1);
        else if (which >= 0 && !strcmp(kind, "note")) draw_note(c, j, (input_button)which, x0, y0, x1, y1);
        else if (which >= 0) art_button(c, &j->sign[which], j->device, (input_button)which, x0, y0, x1, y1);
        s = stop ? stop + 1 : NULL;
    }
}

/* ---- making ---------------------------------------------------------------------- */

uint32_t *art_file(const char *path, int *w, int *h) {
    uint32_t *px = cg_read_picture(path, w, h);
    if (px) tidy(px, *w, *h);
    return px;
}

int art_save(const char *path, const uint32_t *px, int w, int h) { return cg_write_png(path, px, w, h); }

/* A song's picture is a sheet, a photograph above and its title, on green, below. */
#define SHEET 256
#define TITLE_AT 192
static int is_sheet(const art_job *j) {
    return j->w == SHEET && j->h == SHEET && (j->kind == JOB_LABEL ? j->label->edge >= 0 && j->label->english[0] == '[' : !strcmp(j->recipe, "sheet"));
}

static uint32_t *enlarge_sheet(const art_job *j, int k) {
    const size_t wide = (size_t)(j->w * k), above = wide * (size_t)(TITLE_AT * k), below = wide * (size_t)((j->h - TITLE_AT) * k);
    uint32_t *px = calloc(above + below, 4), *photo = enlarge_photo(j->px, j->w, TITLE_AT, k);
    if (px && photo) memcpy(px, photo, above * 4);
    free(photo);
    uint32_t *title = px && j->kind == JOB_DRAWING ? enlarge(j->px + TITLE_AT * j->w, j->w, j->h - TITLE_AT, k) : NULL;
    if (title) memcpy(px + above, title, below * 4);
    free(title);
    return px;
}

/* Whether a recipe's first part is all of the picture. */
static int all_new(const art_job *j) {
    float x0, y0, x1, y1;
    return j->kind == JOB_DRAWING && sscanf(j->recipe, "%*s %*s %f %f %f %f", &x0, &y0, &x1, &y1) == 4 && x0 <= 0 && y0 <= 0 && x1 >= (float)j->w && y1 >= (float)j->h;
}

uint32_t *art_make(art_job *j, int *w, int *h) {
    uint32_t *px = NULL;
    void *pool = pool_in();
    int k = atomic_load(&g_scale);
    while (k > 1 && j->w * k * j->h * k > MOST_PIXELS) k /= 2;
    *w = j->w * k;
    *h = j->h * k;
    if (j->kind == JOB_FILE) {
        px = art_file(j->file, w, h);
        if (!px) fprintf(stderr, "mods: cannot read %s\n", j->file);
    } else if (j->kind == JOB_TEXT) {
        px = calloc((size_t)*w * (size_t)*h, 4);
        CGContextRef c = px ? cg_canvas(px, j->w, j->h, k, 0) : NULL;
        if (c) {
            for (int i = 0; i < j->box->count; i++) draw_run(c, j->box, &j->box->run[i], j->colours[(j->box->run[i].colour << 4 | 15) & 255]);
            CGContextRelease(c);
            /* What the box shows behind its letters, where it is not clear. */
            const uint32_t under = j->colours[0];
            tidy(px, *w, *h);
            if (under >> 24 > 200) for (int i = 0; i < *w * *h; i++) {
                const uint32_t a = px[i] >> 24;
                uint32_t o = 0xFF000000;
                for (int s = 0; s < 24; s += 8) o |= ((px[i] >> s & 255) * a + (under >> s & 255) * (255 - a)) / 255 << s;
                px[i] = o;
            }
        }
    } else if (j->kind == JOB_LYRIC) {
        px = calloc((size_t)*w * (size_t)*h, 4);
        CGContextRef c = px ? cg_canvas(px, j->w, j->h, k, 0) : NULL;
        if (c) { draw_lyric(c, j); CGContextRelease(c); tidy(px, *w, *h); }
    } else if (j->px) {
        const int sheet = is_sheet(j), plain = j->kind == JOB_DRAWING && (!strcmp(j->recipe, "-") || !strcmp(j->recipe, "striped") || sheet);
        const int blank = (j->kind == JOB_LABEL && j->label->english[0] != '[') || all_new(j);
        px = blank ? calloc((size_t)*w * (size_t)*h, 4) : sheet ? enlarge_sheet(j, k) : (plain && *j->recipe == 's' ? enlarge_striped : enlarge)(j->px, j->w, j->h, k);
        if (px && !plain) {
            /* Canvases want colours times their alpha. */
            for (int i = 0; i < *w * *h; i++) {
                const uint32_t p = px[i], a = p >> 24;
                px[i] = a << 24 | ((p >> 16 & 255) * a / 255) << 16 | ((p >> 8 & 255) * a / 255) << 8 | (p & 255) * a / 255;
            }
            CGContextRef c = cg_canvas(px, j->w, j->h, k, 0);
            if (c) {
                if (j->kind == JOB_LABEL) draw_label(c, j); else draw_recipe(c, j);
                CGContextRelease(c);
            }
        }
        if (px && plain) fill_clear(px, *w, *h);
        else if (px) tidy(px, *w, *h);
        /* Pixels last, as they are: nothing of them is mixed. */
        int left_clear = 1;
        for (const char *part = px && j->kind == JOB_DRAWING ? j->recipe : NULL; part; part = strchr(part, '|') ? strchr(part, '|') + 1 : NULL) {
            int x0, y0, x1, y1;
            if (sscanf(part, "pixels - %d %d %d %d", &x0, &y0, &x1, &y1) != 4) continue;
            if (left_clear) {
                for (int i = 0; i < j->w * j->h; i++) if (!(j->px[i] >> 24)) j->px[i] = 0;
                fill_clear(j->px, j->w, j->h);
                left_clear = 0;
            }
            draw_pixels(px, j, k, x0, y0, x1, y1);
        }
    }
    pool_out(pool);
    free(j->px);
    free(j->box);
    free(j);
    return px;
}
