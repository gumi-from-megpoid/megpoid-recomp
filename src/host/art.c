/* See art.h. Text is set in M PLUS Rounded 1c, whose Latin and Japanese are of one hand with the game's
 * own font; what is drawn here is drawn at the size of the PSP's pixels times `k`. */
#import <Foundation/Foundation.h>
#import <CoreText/CoreText.h>
#import <ImageIO/ImageIO.h>

#include "art.h"
#include "art_draw.h"
#include "enlarge.h"
#include "input.h"
#include "mods.h"
#include "settings.h"
#include "text.h"

#include <psprecomp/mem.h>

#include <pthread.h>
#include <stdatomic.h>

/* src/art/art.tsv: how to draw a picture anew; and src/text/pictures.tsv: what it says in English. */
typedef struct { uint64_t key; uint32_t bytes; const char *recipe; } drawing;
typedef struct { uint64_t key; uint32_t bytes; int32_t fill, edge; const char *english; } label;
#include "art_table.h"

#define MOST_PIXELS (8 << 20)

struct art_job {
    enum { JOB_TEXT, JOB_LABEL, JOB_DRAWING, JOB_FILE } kind;
    uint32_t *px;
    int w, h;
    uint32_t colours[256];
    text_box *box;
    const label *label;
    const char *recipe;
    input_sign sign[IN_COUNT];
    input_kind_t device;
    char file[1024];
};

static atomic_int g_scale = 8;

void art_scale(float times) { atomic_store(&g_scale, times <= 2 ? 2 : times <= 4 ? 4 : 8); }

unsigned art_generation(void) {
    static atomic_uint generation;
    static _Atomic uint64_t was;
    const uint64_t now = (uint64_t)settings_get(SET_GRAPHICS) | (uint64_t)settings_get(SET_LANGUAGE) << 1 | (uint64_t)settings_get(SET_ICONS) << 2 |
                         (uint64_t)atomic_load(&g_scale) << 5 | (uint64_t)input_changes() << 12 | (uint64_t)mods_changes() << 40 | 1ull << 63;
    if (atomic_exchange(&was, now) != now) atomic_fetch_add(&generation, 1);
    return atomic_load(&generation);
}

/* ---- finding --------------------------------------------------------------- */

art_job *art_find(const art_source *s) {
    const int redrawn = settings_get(SET_GRAPHICS);
    art_job job = { .w = s->w, .h = s->h };
    int found = 0;
    mods_dump(s->data, s->bytes, s->px, s->w, s->h);
    char *file = mods_texture(s->data, s->bytes);
    if (file) {
        job.kind = JOB_FILE;
        snprintf(job.file, sizeof job.file, "%s", file);
        free(file);
        found = 1;
    }
    if (!found && s->colours && redrawn && (job.box = text_box_at(s->data))) { job.kind = JOB_TEXT; found = 1; }
    if (!found) {
        for (size_t i = 0; !found && i < sizeof LENGTHS / sizeof *LENGTHS; i++) {
            const uint32_t n = LENGTHS[i];
            if (n * 4 < s->bytes || n > s->bytes * 4) continue;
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
    if (job.kind != JOB_FILE) {
        const size_t size = (size_t)s->w * (size_t)s->h * 4;
        if ((job.px = malloc(size))) memcpy(job.px, s->px, size);
    }
    if (s->colours) memcpy(job.colours, s->colours, sizeof job.colours);
    job.device = input_kind();
    for (int b = 0; b < IN_COUNT; b++) job.sign[b] = input_sign_of((input_button)b);
    *j = job;
    return j;
}

int art_urgent(const art_job *job) { return job->kind != JOB_FILE; }

/* ---- drawing ---------------------------------------------------------------- */

CTFontRef art_font(art_weight how, CGFloat size) {
    static CGFontRef made[3];
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        static const char *const FILE_OF[3] = { "Medium", "Bold", "ExtraBold" };
        for (int i = 0; i < 3; i++) {
            NSString *path = [NSString stringWithFormat:@"%s/MPLUSRounded1c-%s.ttf", MEGPOID_FONTS, FILE_OF[i]];
            CGDataProviderRef d = CGDataProviderCreateWithFilename(path.fileSystemRepresentation);
            if (d) { made[i] = CGFontCreateWithDataProvider(d); CGDataProviderRelease(d); }
            if (!made[i]) fprintf(stderr, "art: no font %s\n", path.UTF8String);
        }
    });
    if (made[how]) return CTFontCreateWithGraphicsFont(made[how], size, NULL, NULL);
    return CTFontCreateWithName(CFSTR("HiraMaruProN-W4"), size, NULL);
}

static CGColorRef colour_of(uint32_t c) {
    static CGColorSpaceRef space;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ space = CGColorSpaceCreateDeviceRGB(); });
    const CGFloat v[4] = { (c & 255) / 255.0, (c >> 8 & 255) / 255.0, (c >> 16 & 255) / 255.0, (c >> 24) / 255.0 };
    return (CGColorRef)CFAutorelease(CGColorCreate(space, v));
}
#define RGB(r, g, b) (0xFF000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))

CGContextRef art_canvas(uint32_t *px, int w, int h, double k, int bgra) {
    static CGColorSpaceRef space;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ space = CGColorSpaceCreateDeviceRGB(); });
    CGContextRef c = CGBitmapContextCreate(px, (size_t)(w * k), (size_t)(h * k), 8, (size_t)(w * k) * 4, space,
                                           bgra ? kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaPremultipliedFirst : (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    if (!c) return NULL;
    CGContextTranslateCTM(c, 0, (size_t)(h * k));
    CGContextScaleCTM(c, k, -k);
    CGContextSetTextMatrix(c, CGAffineTransformMakeScale(1, -1));
    CGContextSetShouldSmoothFonts(c, false);
    CGContextSetLineJoin(c, kCGLineJoinRound);
    CGContextSetLineCap(c, kCGLineCapRound);
    return c;
}

/* From colours times their alpha to plain ones. What is clear takes the colour beside it, or a dark
 * rim would show when the picture is drawn smaller. */
static void tidy(uint32_t *px, int w, int h) {
    for (int i = 0; i < w * h; i++) {
        const uint32_t p = px[i], a = p >> 24;
        if (!a || a == 255) continue;
        uint32_t o = a << 24;
        for (int s = 0; s < 24; s += 8) { const uint32_t v = ((p >> s & 255) * 255 + a / 2) / a; o |= (v > 255 ? 255 : v) << s; }
        px[i] = o;
    }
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

static NSString *from_sjis(const char *s) {
    return [[NSString alloc] initWithBytes:s length:strlen(s) encoding:NSShiftJISStringEncoding]
        ?: [[NSString alloc] initWithBytes:s length:strlen(s) encoding:CFStringConvertEncodingToNSStringEncoding(kCFStringEncodingDOSJapanese)] ?: @"";
}

CGPathRef art_outline(CFStringRef s, CTFontRef font, CGFloat *width) {
    CFAttributedStringRef a = CFAttributedStringCreate(NULL, s, (CFDictionaryRef)@{ (id)kCTFontAttributeName: (__bridge id)font });
    CTLineRef line = CTLineCreateWithAttributedString(a);
    CGMutablePathRef all = CGPathCreateMutable();
    *width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFArrayRef runs = CTLineGetGlyphRuns(line);
    for (CFIndex i = 0; i < CFArrayGetCount(runs); i++) {
        CTRunRef run = CFArrayGetValueAtIndex(runs, i);
        CTFontRef used = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
        const CFIndex n = CTRunGetGlyphCount(run);
        for (CFIndex g = 0; g < n; g++) {
            CGGlyph glyph;
            CGPoint at;
            CTRunGetGlyphs(run, CFRangeMake(g, 1), &glyph);
            CTRunGetPositions(run, CFRangeMake(g, 1), &at);
            CGPathRef p = CTFontCreatePathForGlyph(used, glyph, NULL);
            if (!p) continue;
            const CGAffineTransform t = { 1, 0, 0, -1, at.x, -at.y };
            CGPathAddPath(all, &t, p);
            CGPathRelease(p);
        }
    }
    CFRelease(line);
    CFRelease(a);
    return all;
}

void art_fill(CGContextRef c, CGPathRef p, uint32_t colour) {
    CGContextAddPath(c, p);
    CGContextSetFillColorWithColor(c, colour_of(colour));
    CGContextFillPath(c);
}

/* ---- text boxes ------------------------------------------------------------- */

static void draw_run(CGContextRef c, const text_box *box, const text_run *r, uint32_t colour) {
    CTFontRef unit = art_font(ART_BOLD, 100);
    /* As tall as the game's: its capitals are the measure. */
    const CGFloat size = (box->baseline + 1 - box->cap_top) / (CTFontGetCapHeight(unit) / 100), base = r->y + box->baseline + 1;
    CFRelease(unit);
    CTFontRef font = art_font(ART_BOLD, size);
    NSString *s = from_sjis(r->text);
    CGFloat width;
    if (r->english) {
        CGPathRef p = art_outline((__bridge CFStringRef)(s), font, &width);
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
        __block int at = 0;
        [s enumerateSubstringsInRange:NSMakeRange(0, s.length) options:NSStringEnumerationByComposedCharacterSequences
                           usingBlock:^(NSString *letter, NSRange range, NSRange around, BOOL *stop) {
            (void)range; (void)around;
            if (at >= r->letters) { *stop = YES; return; }
            CGFloat w;
            CGPathRef p = art_outline((__bridge CFStringRef)(letter), font, &w);
            const CGFloat room = at ? r->pen[at] - r->pen[at - 1] : 2 * r->pen[0];
            const CGFloat squeeze = w > size * 0.9 && room < w * 0.8 ? room / w : 1;
            CGContextSaveGState(c);
            CGContextTranslateCTM(c, r->x + r->pen[at] - w * squeeze / 2, base);
            CGContextScaleCTM(c, squeeze, 1);
            art_fill(c, p, colour);
            CGContextRestoreGState(c);
            CGPathRelease(p);
            at++;
        }];
    }
    CFRelease(font);
}

/* ---- labels ------------------------------------------------------------------ */

/* Clears a part of the picture and writes there, about the middle of what was there. */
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
    NSArray<NSString *> *lines = [from_sjis(sjis) componentsSeparatedByString:@"\n"];
    const CGFloat middle = (left + right + 1) / 2.0, rim = j->label->edge >= 0 ? 1.4 : 0;
    CTFontRef unit = art_font(ART_BOLD, 100);
    const CGFloat cap = CTFontGetCapHeight(unit) / 100;
    CFRelease(unit);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(x0, y0, x1 - x0, y1 - y0));
    for (NSUInteger i = 0; i < lines.count; i++) {
        /* A second line is a song's artist, in small letters. */
        const int one = lines.count == 1, small = one && y1 - y0 <= 16;
        const CGFloat ky = i ? 0.66 : 1;
        CGFloat size = 13.6 * ky, w;
        CTFontRef font = art_font(j->label->edge >= 0 ? ART_HEAVY : ART_BOLD, size);
        CGPathRef p = art_outline((__bridge CFStringRef)(lines[i]), font, &w);
        CFRelease(font);
        CGFloat around = 2 * fmin(middle - x0, x1 - middle) - 2 - 2 * rim, all = x1 - x0 - 2 - 2 * rim;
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
            CGContextSetStrokeColorWithColor(c, colour_of((uint32_t)j->label->edge | 0xFF000000));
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
    CGContextSetStrokeColorWithColor(c, colour_of(colour));
    CGContextSetFillColorWithColor(c, colour_of(colour));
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
    CGPathRef p = art_outline((__bridge CFStringRef)(@(s)), font, &wide);
    const CGFloat cap = CTFontGetCapHeight(font);
    CFRelease(font);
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
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGGradientRef g = CGGradientCreateWithColors(space, (__bridge CFArrayRef)@[ (__bridge id)colour_of(top), (__bridge id)colour_of(bottom) ], NULL);
    CGContextDrawLinearGradient(c, g, CGPointMake(0, CGRectGetMinY(b)), CGPointMake(0, CGRectGetMaxY(b)), 0);
    CGGradientRelease(g);
    CGColorSpaceRelease(space);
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
        const CGFloat t[3][2] = { { 0, -size * 0.24 }, { size * 0.28, size * 0.17 }, { -size * 0.28, size * 0.17 } };
        line_path(c, t, 3, 1);
        CGContextSetFillColorWithColor(c, colour_of(PALE));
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
    { "new", RGB(255, 255, 255), RGB(255, 255, 255), RGB(228, 0, 120), 0, 0, 0, 0 },
};

static void draw_word(CGContextRef c, const char *name, const char *text, CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1, int arc) {
    const style *s = &STYLE[0];
    for (size_t i = 0; i < sizeof STYLE / sizeof *STYLE; i++) if (!strcmp(STYLE[i].name, name)) s = &STYLE[i];
    CGFloat wide;
    CTFontRef font = art_font(ART_HEAVY, 100);
    CGPathRef p = art_outline((__bridge CFStringRef)(@(text)), font, &wide);
    CFRelease(font);
    const CGRect b = CGPathGetPathBoundingBox(p);
    if (CGRectIsNull(b) || b.size.width <= 0) { CGPathRelease(p); return; }
    if (!strcmp(name, "new")) {
        CGPathRef plate = round_rect(x0, y0, x1 - x0, y1 - y0, 3);
        shade(c, plate, RGB(240, 30, 140), RGB(206, 0, 104));
        CGPathRelease(plate);
        x0 += 2; x1 -= 2; y0 += 2.6; y1 -= 2.6;
    }
    const CGFloat rim = s->rim, shadow = s->glow ? 1.2 : 0;
    const CGFloat w = x1 - x0 - 2 * rim - shadow, h = (y1 - y0) * (arc ? 0.72 : 1) - 2 * rim - shadow, lean = s->lean ? -0.12 : 0;
    const CGFloat kx = w / (b.size.width - lean * b.size.height), ky = h / b.size.height;
    const CGAffineTransform t = { kx, 0, lean * ky * kx / ky, ky, x0 + rim - CGRectGetMinX(b) * kx - lean * kx * CGRectGetMaxY(b), y1 - rim - shadow - CGRectGetMaxY(b) * ky };
    CGPathRef q = CGPathCreateCopyByTransformingPath(p, &t);
    CGPathRelease(p);
    if (arc) {
        /* Bent upwards in the middle, point by point. */
        CGMutablePathRef bent = CGPathCreateMutable();
        const CGFloat mid = (x0 + x1) / 2, half = (x1 - x0) / 2, rise = (y1 - y0) * 0.28;
        CGPathApplyWithBlock(q, ^(const CGPathElement *e) {
            static const int N[5] = { 1, 1, 2, 3, 0 };
            CGPoint v[3];
            for (int i = 0; i < N[e->type]; i++) {
                const CGFloat u = (e->points[i].x - mid) / half;
                v[i] = CGPointMake(e->points[i].x, e->points[i].y - rise * (1 - u * u));
            }
            switch (e->type) {
            case kCGPathElementMoveToPoint: CGPathMoveToPoint(bent, NULL, v[0].x, v[0].y); break;
            case kCGPathElementAddLineToPoint: CGPathAddLineToPoint(bent, NULL, v[0].x, v[0].y); break;
            case kCGPathElementAddQuadCurveToPoint: CGPathAddQuadCurveToPoint(bent, NULL, v[0].x, v[0].y, v[1].x, v[1].y); break;
            case kCGPathElementAddCurveToPoint: CGPathAddCurveToPoint(bent, NULL, v[0].x, v[0].y, v[1].x, v[1].y, v[2].x, v[2].y); break;
            case kCGPathElementCloseSubpath: CGPathCloseSubpath(bent); break;
            }
        });
        CGPathRelease(q);
        q = bent;
    }
    if (rim > 0) {
        CGContextSaveGState(c);
        if (s->glow) CGContextSetShadowWithColor(c, CGSizeMake(0, -4), 6, colour_of(s->glow));
        CGContextAddPath(c, q);
        CGContextSetStrokeColorWithColor(c, colour_of(s->edge));
        CGContextSetLineWidth(c, 2 * rim);
        CGContextStrokePath(c);
        CGContextRestoreGState(c);
    }
    if (s->rainbow) {
        static const uint32_t PASTEL[6] = { RGB(250, 130, 160), RGB(250, 170, 190), RGB(130, 224, 240), RGB(180, 240, 170), RGB(252, 240, 130), RGB(252, 160, 150) };
        static const uint32_t VIVID[6] = { RGB(140, 170, 60), RGB(226, 90, 50), RGB(226, 30, 90), RGB(70, 130, 200), RGB(100, 190, 150), RGB(250, 206, 30) };
        const uint32_t *set = s->rainbow == 1 ? PASTEL : VIVID;
        NSMutableArray *all = [NSMutableArray new];
        for (int i = 0; i < 6; i++) [all addObject:(__bridge id)colour_of(set[i])];
        CGContextSaveGState(c);
        CGContextAddPath(c, q);
        CGContextClip(c);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGGradientRef g = CGGradientCreateWithColors(space, (__bridge CFArrayRef)all, NULL);
        CGContextDrawLinearGradient(c, g, CGPointMake(x0, 0), CGPointMake(x1, 0), 0);
        CGGradientRelease(g);
        CGColorSpaceRelease(space);
        CGContextRestoreGState(c);
    } else shade(c, q, s->top, s->bottom);
    CGPathRelease(q);
}

/* A recipe is parts with '|' between: button, arrows, note, ring, word or arc, its name, where it goes
 * (left, top, right, bottom), and for the last two what it says. The rest of the picture is enlarged. */
static void draw_recipe(CGContextRef c, const art_job *j) {
    static const char *const BUTTON[] = { "up", "down", "left", "right", "circle", "cross", "square", "triangle", "l", "r", "start", "select" };
    for (const char *s = j->recipe; s && *s; ) {
        char kind[16], name[16], text[64] = "";
        float x0, y0, x1, y1;
        int used = 0;
        if (sscanf(s, "%15s %15s %f %f %f %f%n", kind, name, &x0, &y0, &x1, &y1, &used) < 6) return;
        const char *end = s + used, *stop = strchr(end, '|');
        if (*end == ' ') snprintf(text, sizeof text, "%.*s", (int)(stop ? stop - end - 1 : (long)strlen(end + 1)), end + 1);
        CGContextClearRect(c, CGRectMake(x0 - 1, y0 - 1, x1 - x0 + 2, y1 - y0 + 2));
        int which = -1;
        for (int i = 0; i < 12; i++) if (!strcmp(name, BUTTON[i])) which = i;
        if (!strcmp(kind, "word") || !strcmp(kind, "arc")) draw_word(c, name, text, x0, y0, x1, y1, kind[0] == 'a');
        else if (!strcmp(kind, "arrows")) draw_arrows(c, j, name, x0, y0, x1, y1);
        else if (which >= 0 && !strcmp(kind, "note")) draw_note(c, j, (input_button)which, x0, y0, x1, y1);
        else if (which >= 0) art_button(c, &j->sign[which], j->device, (input_button)which, x0, y0, x1, y1);
        s = stop ? stop + 1 : NULL;
    }
}

/* ---- making ---------------------------------------------------------------------- */

uint32_t *art_file(const char *path, int *w, int *h) {
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:@(path)];
        CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
        CGImageRef i = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL;
        if (s) CFRelease(s);
        if (!i) return NULL;
        const size_t iw = CGImageGetWidth(i), ih = CGImageGetHeight(i);
        uint32_t *px = iw && ih && iw <= 8192 && ih <= 8192 ? calloc(iw * ih, 4) : NULL;
        CGContextRef c = px ? art_canvas(px, (int)iw, (int)ih, 1, 0) : NULL;
        if (c) {
            CGContextTranslateCTM(c, 0, ih);
            CGContextScaleCTM(c, 1, -1);
            CGContextDrawImage(c, CGRectMake(0, 0, iw, ih), i);
            CGContextRelease(c);
            tidy(px, (int)iw, (int)ih);
            *w = (int)iw;
            *h = (int)ih;
        }
        CGImageRelease(i);
        return px;
    }
}

int art_save(const char *path, const uint32_t *px, int w, int h) {
    int bad = 1;
    @autoreleasepool {
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef d = CGDataProviderCreateWithData(NULL, px, (size_t)w * (size_t)h * 4, NULL);
        CGImageRef i = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4, space, (CGBitmapInfo)kCGImageAlphaLast, d, NULL, false, kCGRenderingIntentDefault);
        CGImageDestinationRef to = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path)], CFSTR("public.png"), 1, NULL);
        if (i && to) { CGImageDestinationAddImage(to, i, NULL); bad = !CGImageDestinationFinalize(to); }
        if (to) CFRelease(to);
        CGImageRelease(i);
        CGDataProviderRelease(d);
        CGColorSpaceRelease(space);
    }
    return bad ? -1 : 0;
}

uint32_t *art_make(art_job *j, int *w, int *h) {
    uint32_t *px = NULL;
    @autoreleasepool {
        int k = atomic_load(&g_scale);
        while (k > 1 && j->w * k * j->h * k > MOST_PIXELS) k /= 2;
        *w = j->w * k;
        *h = j->h * k;
        if (j->kind == JOB_FILE) {
            px = art_file(j->file, w, h);
            if (!px) fprintf(stderr, "mods: cannot read %s\n", j->file);
        } else if (j->kind == JOB_TEXT) {
            px = calloc((size_t)*w * (size_t)*h, 4);
            CGContextRef c = px ? art_canvas(px, j->w, j->h, k, 0) : NULL;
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
        } else if (j->px) {
            const int plain = j->kind == JOB_DRAWING && !strcmp(j->recipe, "-");
            const int blank = j->kind == JOB_LABEL && j->label->english[0] != '[';
            px = blank ? calloc((size_t)*w * (size_t)*h, 4) : enlarge(j->px, j->w, j->h, k);
            if (px && !plain) {
                /* Canvases want colours times their alpha. */
                for (int i = 0; i < *w * *h; i++) {
                    const uint32_t p = px[i], a = p >> 24;
                    px[i] = a << 24 | ((p >> 16 & 255) * a / 255) << 16 | ((p >> 8 & 255) * a / 255) << 8 | (p & 255) * a / 255;
                }
                CGContextRef c = art_canvas(px, j->w, j->h, k, 0);
                if (c) {
                    if (j->kind == JOB_LABEL) draw_label(c, j); else draw_recipe(c, j);
                    CGContextRelease(c);
                }
            }
            if (px) tidy(px, *w, *h);
        }
    }
    free(j->px);
    free(j->box);
    free(j);
    return px;
}
