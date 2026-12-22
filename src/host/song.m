#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include "song.h"
#include "art.h"
#include "art_draw.h"
#include "audio_file.h"
#include "text.h"

#define PER_BEAT 480                /* the ticks of the game's charts */
#define TAP      240                /* a note of this length is a press; longer ones are held */
#define DRAWN    8                  /* pictures are drawn this much larger, and kept that way too */
#define NAMED(s) ([(s) UTF8String] ?: "")

enum { EASY, NORMAL, CHALLENGE, EXPERT, LEVELS };      /* the order of a chart's tracks */
static const char *const LEVEL[LEVELS] = { "easy", "normal", "challenge", "expert" };

typedef struct { double beat, length; int pitch; } note;
typedef struct { note *p; int n, room; } notes;
typedef struct { double beat, bpm; } tempo;
typedef struct { double beat; char text[256]; } lyric;
typedef struct {
    notes level[LEVELS];
    tempo tempos[512];
    int tempo_count;
    lyric lyrics[512];
    int lyric_count;
} chart;

/* The pitches the game knows, and the buttons they are. A difficulty has as many lanes as its place in
 * LEVEL, with an arrow and a button in each: easy has right and circle, expert all of them. */
static const struct { const char *name; int pitch; } PITCH[LEVELS * 2] = {
    { "right", 73 }, { "circle", 77 }, { "up", 84 }, { "triangle", 88 }, { "left", 63 }, { "square", 67 }, { "down", 50 }, { "cross", 54 },
};
/* The pitch itself, or that of the last lane a difficulty has. */
static int in_lane(int pitch, int level) {
    for (int i = 0; i < LEVELS * 2; i++) if (PITCH[i].pitch == pitch) return PITCH[i / 2 > level ? level * 2 + i % 2 : i].pitch;
    return pitch;
}

static int complain(const char *folder, NSString *what) { fprintf(stderr, "mods: %s: %s\n", folder, NAMED(what)); return 0; }

static int pitch_of(int p) {
    for (size_t i = 0; i < sizeof PITCH / sizeof *PITCH; i++) if (PITCH[i].pitch == p) return p;
    return 0;
}

static void add_note(notes *l, double beat, double length, int pitch) {
    if (l->n == l->room) {
        note *more = realloc(l->p, (size_t)(l->room = l->room ? l->room * 2 : 256) * sizeof *more);
        if (!more) abort();
        l->p = more;
    }
    l->p[l->n++] = (note){ beat, length, pitch };
}
static int by_beat(const void *a, const void *b) {
    const note *x = a, *y = b;
    return x->beat != y->beat ? (x->beat < y->beat ? -1 : 1) : x->pitch - y->pitch;
}

/* ---- charts as MIDI files ------------------------------------------------------ */

typedef struct { const uint8_t *p, *end; } bytes;
static int next(bytes *b) { return b->p < b->end ? *b->p++ : 0; }
static uint32_t next_n(bytes *b, int n) { uint32_t v = 0; while (n--) v = v << 8 | (uint32_t)next(b); return v; }
static uint32_t next_length(bytes *b) { uint32_t v = 0; int c, n = 0; do { c = next(b); v = v << 7 | (uint32_t)(c & 127); } while (c & 128 && ++n < 4); return v; }

static NSString *read_midi(NSData *d, chart *c) {
    bytes b = { d.bytes, (const uint8_t *)d.bytes + d.length };
    if (d.length < 14 || memcmp(b.p, "MThd", 4)) return @"the chart is no MIDI file";
    b.p += 4;
    const uint32_t head = next_n(&b, 4);
    next_n(&b, 2);
    const int tracks = (int)next_n(&b, 2), division = (int)next_n(&b, 2);
    if (division & 0x8000 || !division) return @"the MIDI file counts in frames, not in beats";
    if (head < 6 || head > d.length - 8) return @"the MIDI file is damaged";
    b.p = (const uint8_t *)d.bytes + 8 + head;
    int strange = 0;
    for (int t = 0; t < tracks && b.end - b.p >= 8; t++) {
        const int known = !memcmp(b.p, "MTrk", 4);
        b.p += 4;
        const uint32_t size = next_n(&b, 4);
        if (size > (uint32_t)(b.end - b.p)) return @"the MIDI file is cut short";
        bytes k = { b.p, b.p + size };
        b.p += size;
        if (!known) continue;
        int level = -1, running = 0;
        double at = 0, began[128];
        for (int i = 0; i < 128; i++) began[i] = -1;
        while (k.p < k.end) {
            at += (double)next_length(&k) / division;
            int s = *k.p & 128 ? next(&k) : running;
            if (s < 0xF0) running = s;
            if (s == 0xFF) {
                const int kind = next(&k);
                const uint32_t n = next_length(&k);
                if (n > (uint32_t)(k.end - k.p)) break;
                char text[256];
                snprintf(text, sizeof text, "%.*s", (int)n, (const char *)k.p);
                if (kind == 3) for (int l = 0; l < LEVELS; l++) if (strcasestr(text, LEVEL[l])) level = l;
                if (kind == 5 && c->lyric_count < 512) { lyric *y = &c->lyrics[c->lyric_count++]; y->beat = at; snprintf(y->text, sizeof y->text, "%s", text); }
                if (kind == 0x51 && n == 3 && c->tempo_count < 512) {
                    const uint32_t us = (uint32_t)k.p[0] << 16 | (uint32_t)k.p[1] << 8 | k.p[2];
                    if (us) c->tempos[c->tempo_count++] = (tempo){ at, 60e6 / us };
                }
                k.p += n;
            } else if (s == 0xF0 || s == 0xF7) {
                const uint32_t n = next_length(&k);
                if (n > (uint32_t)(k.end - k.p)) break;
                k.p += n;
            } else if (s >= 0x80 && s < 0xF0) {
                const int a = next(&k) & 127, v = (s & 0xF0) == 0xC0 || (s & 0xF0) == 0xD0 ? 0 : next(&k), on = (s & 0xF0) == 0x90 && v;
                if (!on && (s & 0xF0) != 0x80 && (s & 0xF0) != 0x90) continue;
                if (began[a] >= 0) {
                    if (level >= 0 && pitch_of(a)) add_note(&c->level[level], began[a], at - began[a], a); else strange += level >= 0;
                    began[a] = -1;
                }
                if (on) began[a] = at;
            } else break;
        }
    }
    if (strange) fprintf(stderr, "mods: %d notes of the MIDI file are of no button and left out\n", strange);
    return nil;
}

/* ---- charts as text ------------------------------------------------------------- */

/* "[easy]", then lines like "12.5 circle", "14 circle+right" or "16-18 cross" for one that is held: in
 * seconds, or in beats after a line "beats". */
static NSString *read_text(NSString *all, double bpm, chart *c) {
    int level = -1, beats = 0, number = 0;
    for (NSString *raw in [all componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        number++;
        NSString *line = [[raw componentsSeparatedByString:@"#"][0] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].lowercaseString;
        if (!line.length) continue;
        if ([line isEqualToString:@"beats"]) { beats = 1; continue; }
        if ([line hasPrefix:@"["]) {
            level = -1;
            for (int l = 0; l < LEVELS; l++) if ([line isEqualToString:[NSString stringWithFormat:@"[%s]", LEVEL[l]]]) level = l;
            if (level < 0) return [NSString stringWithFormat:@"line %d of the chart: no difficulty %@", number, line];
            continue;
        }
        const char *s = line.UTF8String;
        char *end;
        const double from = strtod(s, &end), per = beats ? 1 : bpm / 60;
        if (end == s || level < 0) return [NSString stringWithFormat:@"line %d of the chart is no note", number];
        double to = from;
        if (*end == '-') to = strtod(end + 1, &end);
        while (*end == ' ' || *end == '\t' || *end == '+') {
            end += strspn(end, " \t+");
            const size_t n = strcspn(end, " \t+");
            int pitch = 0;
            for (size_t i = 0; i < sizeof PITCH / sizeof *PITCH; i++) if (strlen(PITCH[i].name) == n && !strncmp(PITCH[i].name, end, n)) pitch = PITCH[i].pitch;
            if (n && !pitch) return [NSString stringWithFormat:@"line %d of the chart: no button \"%.*s\"", number, (int)n, end];
            if (n) add_note(&c->level[level], from * per, (to - from) * per, pitch);
            end += n;
        }
    }
    return nil;
}

/* "12.5 The words", in seconds; a line without words takes the last ones away. */
static void read_lyrics(NSString *all, double bpm, chart *c) {
    c->lyric_count = 0;
    for (NSString *line in [all componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        const char *s = line.UTF8String;
        char *end;
        const double at = strtod(s, &end);
        if (end == s || c->lyric_count == 512) continue;
        lyric *y = &c->lyrics[c->lyric_count++];
        y->beat = at * bpm / 60;
        snprintf(y->text, sizeof y->text, "%s", end + strspn(end, " \t"));
    }
}

static bimv *event(const char *kind, int tick, int track) {
    bimv *e = bimv_new(BIMV_DICT);
    bimv_set(e, "event", bimv_string(kind));
    bimv_set(e, "tick", bimv_int(tick));
    if (track >= 0) bimv_set(e, "track", bimv_int(track));
    return e;
}
static bimv *event_text(const char *kind, const char *text, int track) { bimv *e = event(kind, 0, track); bimv_set(e, "text", bimv_string(text)); return e; }
static bimv *event_pair(const char *kind, int tick, int track, bimv *a, bimv *b) {
    bimv *e = event(kind, tick, track);
    bimv_set(e, "data0", a);
    if (b) bimv_set(e, "data1", b);
    return e;
}
static int tick_of(double beat) { return beat > 0 ? (int)lround(beat * PER_BEAT) : 0; }

/* ---- pictures --------------------------------------------------------------------- */

/* Colours for a picture of at most 256: boxes of them, the one with the widest spread halved each time. */
typedef struct { int from, n, side, spread; } bin;
static int g_side;
static int by_side(const void *a, const void *b) { return (int)(*(const uint32_t *)a >> g_side & 255) - (int)(*(const uint32_t *)b >> g_side & 255); }
static void measure(const uint32_t *px, bin *b) {
    b->spread = -1;
    for (int s = 0; s < 32; s += 8) {
        int low = 255, high = 0;
        for (int i = b->from; i < b->from + b->n; i++) { const int v = px[i] >> s & 255; if (v < low) low = v; if (v > high) high = v; }
        if (high - low > b->spread) { b->spread = high - low; b->side = s; }
    }
    if (b->n < 2) b->spread = 0;
}
static void to_palette(const uint32_t *px, int n, uint8_t *index, uint32_t colours[256]) {
    uint32_t *sorted = malloc((size_t)n * 4);
    bin all[256] = { { 0, n, 0, 0 } };
    int bins = 1;
    if (!sorted) abort();
    memcpy(sorted, px, (size_t)n * 4);
    measure(sorted, &all[0]);
    while (bins < 256) {
        int best = 0;
        for (int i = 1; i < bins; i++) if (all[i].spread > all[best].spread) best = i;
        if (all[best].spread <= 0) break;
        bin *b = &all[best];
        g_side = b->side;
        qsort(sorted + b->from, (size_t)b->n, 4, by_side);
        /* In the middle, but between two values that differ. */
        int cut = b->from + b->n / 2;
        const uint32_t v = sorted[cut] >> g_side & 255;
        while (cut > b->from && (sorted[cut - 1] >> g_side & 255) == v) cut--;
        if (cut == b->from) while ((sorted[cut] >> g_side & 255) == v) cut++;
        all[bins] = (bin){ cut, b->from + b->n - cut, 0, 0 };
        b->n = cut - b->from;
        measure(sorted, b);
        measure(sorted, &all[bins++]);
    }
    memset(colours, 0, 256 * 4);
    for (int i = 0; i < bins; i++) {
        uint64_t sum[4] = { 0 };
        for (int k = all[i].from; k < all[i].from + all[i].n; k++) for (int s = 0; s < 4; s++) sum[s] += sorted[k] >> s * 8 & 255;
        for (int s = 0; s < 4; s++) colours[i] |= (uint32_t)(sum[s] / (uint64_t)all[i].n) << s * 8;
    }
    free(sorted);
    for (int i = 0; i < n; i++) {
        int near = 0, nearest = 1 << 30;
        if (i && px[i] == px[i - 1]) { index[i] = index[i - 1]; continue; }
        for (int k = 0; k < bins && nearest; k++) {
            int far = 0;
            for (int s = 0; s < 32; s += 8) { const int d = (int)(px[i] >> s & 255) - (int)(colours[k] >> s & 255); far += d * d; }
            if (far < nearest) { nearest = far; near = k; }
        }
        index[i] = (uint8_t)near;
    }
}

static void le(uint8_t *p, uint32_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> i * 8); }
static void gim_block(uint8_t *p, int kind, uint32_t size, uint32_t next_at) { le(p, (uint32_t)kind, 4); le(p + 4, size, 4); le(p + 8, next_at, 4); le(p + 12, 16, 4); }
static void gim_part(uint8_t *p, int format, int w, int h, int bits, uint32_t bytes_, int planes) {
    const uint16_t v[] = { 0x30, 0, (uint16_t)format, 0, (uint16_t)w, (uint16_t)h, (uint16_t)bits, 16, 1, 2, 0, 0, 0x30, 0, 0x40, 0 };
    for (int i = 0; i < 16; i++) le(p + i * 2, v[i], 2);
    le(p + 0x20, 0x40 + bytes_, 4);
    le(p + 0x28, (uint32_t)planes, 2); le(p + 0x2A, 1, 2); le(p + 0x2C, 3, 2); le(p + 0x2E, 1, 2);
    le(p + 0x30, 0x40, 4);
}

/* A canvas drawn at DRAWN times w by h, as the game's own kind of picture. */
static void put_picture(archive *data, NSString *path, const uint32_t *large, int w, int h, const char *pictures) {
    const int n = w * h;
    uint32_t *small = malloc((size_t)n * 4);
    const size_t size = 0x30 + 0x50 + (size_t)n + 0x50 + 1024;
    uint8_t *gim = calloc(1, size);
    if (!small || !gim) abort();
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t sum[4] = { 0 };
        for (int j = 0; j < DRAWN; j++) for (int i = 0; i < DRAWN; i++) {
            const uint32_t p = large[(y * DRAWN + j) * w * DRAWN + x * DRAWN + i];
            for (int s = 0; s < 4; s++) sum[s] += p >> s * 8 & 255;
        }
        const uint32_t a = sum[3];
        uint32_t o = (a / (DRAWN * DRAWN)) << 24;
        for (int s = 0; s < 3; s++) o |= (a ? (sum[s] * 255u / a > 255 ? 255 : sum[s] * 255u / a) : 0) << s * 8;
        small[y * w + x] = o;
    }
    memcpy(gim, "MIG.00.1PSP", 11);
    gim_block(gim + 0x10, 2, (uint32_t)size - 0x10, 16);
    gim_block(gim + 0x20, 3, (uint32_t)size - 0x20, 16);
    gim_block(gim + 0x30, 4, 0x50 + (uint32_t)n, 0x50 + (uint32_t)n);
    gim_part(gim + 0x40, 5, w, h, 8, (uint32_t)n, 1);
    uint8_t *colours = gim + 0x80 + n;
    gim_block(colours, 5, 0x50 + 1024, 0x50 + 1024);
    gim_part(colours + 0x10, 3, 256, 1, 32, 1024, 2);
    uint32_t palette[256];
    to_palette(small, n, gim + 0x80, palette);
    memcpy(colours + 0x50, palette, 1024);
    archive_put(data, path.UTF8String, gim, size);

    char png[1200];
    snprintf(png, sizeof png, "%s/%016llx_%d.png", pictures, (unsigned long long)text_hash(gim + 0x80, (uint32_t)n), n);
    art_save(png, large, w * DRAWN, h * DRAWN);
    free(small);
    free(gim);
}

/* A line of text about `x`, no wider than `most`, with a rim and a shadow. */
static void draw_text(CGContextRef c, NSString *s, CGFloat x, CGFloat base, CGFloat size, CGFloat most, int centred, uint32_t fill, uint32_t rim, CGFloat wide, uint32_t shadow) {
    CGFloat w;
    CTFontRef font = art_font(ART_BOLD, size);
    CGPathRef p = art_outline((__bridge CFStringRef)s, font, &w);
    CFRelease(font);
    const CGFloat k = w > most ? most / w : 1;
    const CGAffineTransform t = { k, 0, 0, 1, centred ? x - w * k / 2 : x, base };
    CGPathRef q = CGPathCreateCopyByTransformingPath(p, &t);
    for (int pass = shadow ? 0 : 1; rim && pass < 2; pass++) {
        CGContextSaveGState(c);
        if (!pass) CGContextTranslateCTM(c, 0.8, 1.6);
        CGPathRef outline = CGPathCreateCopyByStrokingPath(q, NULL, wide * 2, kCGLineCapRound, kCGLineJoinRound, 4);
        art_fill(c, outline, pass ? rim : shadow);
        CGPathRelease(outline);
        CGContextRestoreGState(c);
    }
    art_fill(c, q, fill);
    CGPathRelease(q);
    CGPathRelease(p);
}

static uint32_t *new_canvas(int w, int h, CGContextRef *c) {
    uint32_t *px = calloc((size_t)(w * DRAWN) * (size_t)(h * DRAWN), 4);
    if (!px || !(*c = art_canvas(px, w, h, DRAWN, 0))) abort();
    return px;
}

#define RGB(r, g, b) (0xFF000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))

static void draw_pictures(archive *data, NSString *folder, NSString *banner, int number, NSString *title, NSString *artist, const char *pictures) {
    CGContextRef c;
    /* The song's name in the list. */
    uint32_t *px = new_canvas(256, 64, &c);
    draw_text(c, title, 101, 18, 14, 196, 1, RGB(205, 90, 155), 0, 0, 0);
    draw_text(c, artist, 101, 31, 9.5, 190, 1, RGB(205, 90, 155), 0, 0, 0);
    CGContextRelease(c);
    put_picture(data, [NSString stringWithFormat:@"UI/PSP/BANNER%03d.GIM", number], px, 256, 64, pictures);
    free(px);

    /* The card shown before it starts: a photo of 192 by 108, and the name below for the game to lay over it. */
    px = new_canvas(256, 256, &c);
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    NSURL *url = [NSURL fileURLWithPath:[folder stringByAppendingPathComponent:banner]];
    CGImageSourceRef s = banner.length ? CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL) : NULL;
    CGImageRef photo = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL;
    if (s) CFRelease(s);
    if (banner.length && !photo) complain(folder.UTF8String, [@"cannot read the picture " stringByAppendingString:banner]);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(0, 0, 192, 108));
    if (photo) {
        const CGFloat iw = CGImageGetWidth(photo), ih = CGImageGetHeight(photo), k = fmax(192 / iw, 108 / ih);
        CGContextTranslateCTM(c, 96, 54);
        CGContextScaleCTM(c, k, -k);
        CGContextDrawImage(c, CGRectMake(-iw / 2, -ih / 2, iw, ih), photo);
        CGImageRelease(photo);
    } else {
        CGPathRef all = CGPathCreateWithRect(CGRectMake(0, 0, 192, 108), NULL);
        art_fill(c, all, RGB(120, 196, 70));
        CGPathRelease(all);
        for (int i = 0; i < 6; i++) {
            CGPathRef ring = CGPathCreateWithEllipseInRect(CGRectMake(150 - i * 22, 90 - i * 22, i * 44, i * 44), NULL);
            CGContextAddPath(c, ring);
            CGContextSetLineWidth(c, 5);
            CGContextSetRGBStrokeColor(c, 1, 1, 1, 0.35);
            CGContextStrokePath(c);
            CGPathRelease(ring);
        }
    }
    CGContextRestoreGState(c);
    draw_text(c, title, 96, 226, 15, 184, 1, RGB(255, 255, 255), RGB(0, 160, 80), 2.2, RGB(240, 230, 40));
    draw_text(c, artist, 96, 248.5, 13.5, 184, 1, RGB(255, 255, 255), RGB(0, 160, 80), 2.2, RGB(240, 230, 40));
    CGContextRelease(c);
    put_picture(data, [NSString stringWithFormat:@"UI/PSP/BANNER_S%03d.GIM", number], px, 256, 256, pictures);
    free(px);

    /* The title over the song itself. */
    px = new_canvas(256, 32, &c);
    draw_text(c, title, 128, 20, 14.5, 244, 1, RGB(255, 255, 255), RGB(125, 40, 90), 1.4, 0);
    CGContextRelease(c);
    put_picture(data, [NSString stringWithFormat:@"SCENEDATA/S%03d/PSP/TITLETEXT.GIM", number], px, 256, 32, pictures);
    free(px);
}

/* ---- the song ----------------------------------------------------------------------- */

static NSDictionary<NSString *, NSString *> *read_ini(NSString *path) {
    NSString *all = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL];
    if (!all) return nil;
    NSMutableDictionary *d = [NSMutableDictionary new];
    for (NSString *line in [all componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        const NSRange eq = [line rangeOfString:@"="];
        if (eq.location == NSNotFound || [line hasPrefix:@"#"] || [line hasPrefix:@";"]) continue;
        NSCharacterSet *space = NSCharacterSet.whitespaceCharacterSet;
        d[[[line substringToIndex:eq.location] stringByTrimmingCharactersInSet:space].lowercaseString] = [[line substringFromIndex:eq.location + 1] stringByTrimmingCharactersInSet:space];
    }
    return d;
}

/* As the game has its strings: Shift-JIS. */
static bimv *sjis(NSString *s) {
    NSData *d = [s dataUsingEncoding:CFStringConvertEncodingToNSStringEncoding(kCFStringEncodingDOSJapanese) allowLossyConversion:YES];
    return bimv_bytes(d.bytes ?: "", (int)d.length);
}
static NSString *from_sjis(const char *s) {
    return CFBridgingRelease(CFStringCreateWithCString(NULL, s, kCFStringEncodingDOSJapanese)) ?: @"";
}

static bimv *read_tree(archive *a, NSString *path) {
    size_t n;
    uint8_t *d = archive_get(a, path.UTF8String, &n);
    bimv *b = d ? bimv_read(d, n) : NULL;
    free(d);
    return b;
}
static void put_tree(archive *a, NSString *path, bimv *b) {
    size_t n;
    uint8_t *d = bimv_write(b, &n);
    archive_put(a, path.UTF8String, d, n);
    free(d);
    bimv_free(b);
}

/* An AT3 file whose sound is in another file. The game reads it as it would any: its size and times are
 * true, its frames are empty. */
static void put_sound(archive *a, NSString *path, NSString *file, double start, double seconds) {
    enum { FRAME = 744, SAMPLES = 2048, DELAY = 2572 };
    static const uint8_t GUID[] = { 0x22, 0, 0, 8, 3, 0, 0, 0, 0xBF, 0xAA, 0x23, 0xE9, 0x58, 0xCB, 0x71, 0x44, 0xA1, 0x19, 0xFF, 0xFA, 1, 0xE4, 0xCE, 0x62, 1, 0, 0x28, 0x5C, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint32_t total = (uint32_t)(seconds * 44100), frames = (total + DELAY + 2 * SAMPLES) / SAMPLES, bytes_ = frames * FRAME;
    const uint32_t head = 12 + 8 + 52 + 8 + 12 + 8 + sizeof(song_sound) + 8;
    uint8_t *d = calloc(1, head + bytes_), *p = d;
    if (!d) abort();
    memcpy(p, "RIFF", 4); le(p + 4, head + bytes_ - 8, 4); memcpy(p + 8, "WAVE", 4); p += 12;
    memcpy(p, "fmt ", 4); le(p + 4, 52, 4); le(p + 8, 0xFFFE, 2); le(p + 10, 2, 2); le(p + 12, 44100, 4); le(p + 16, 44100 * FRAME / SAMPLES, 4); le(p + 20, FRAME, 2);
    memcpy(p + 24, GUID, sizeof GUID); p += 60;
    memcpy(p, "fact", 4); le(p + 4, 12, 4); le(p + 8, total, 4); le(p + 12, DELAY, 4); le(p + 16, DELAY + 184, 4); p += 20;
    song_sound w = { start, seconds, "" };
    snprintf(w.path, sizeof w.path, "%s", file.fileSystemRepresentation);
    memcpy(p, SONG_SOUND, 4); le(p + 4, sizeof w, 4); memcpy(p + 8, &w, sizeof w); p += 8 + sizeof w;
    memcpy(p, "data", 4); le(p + 4, bytes_, 4);
    archive_put(a, path.UTF8String, d, head + bytes_);
    free(d);
}

static int build(NSString *folder, archive *data, archive *sound, bimv *list, const char *pictures, chart *c) {
    const char *where = folder.lastPathComponent.UTF8String;
    NSDictionary<NSString *, NSString *> *ini = read_ini([folder stringByAppendingPathComponent:@"song.ini"]);
    if (!ini) return complain(where, @"cannot read song.ini");
    NSString *title = ini[@"title"], *artist = ini[@"artist"] ?: @"";
    if (!title.length) return complain(where, @"song.ini has no title");
    NSString *audio = [[folder stringByAppendingPathComponent:ini[@"audio"] ?: @"song.mp3"] stringByStandardizingPath];
    const double whole = audio_file_length(audio.fileSystemRepresentation);
    if (whole <= 0) return complain(where, [@"cannot read the sound file " stringByAppendingString:audio.lastPathComponent]);
    const double begin = fmax(0, ini[@"start"].doubleValue);
    double length = ini[@"length"].doubleValue;
    if (length <= 0 || begin + length > whole) length = whole - begin;
    if (length < 5) return complain(where, @"the song is shorter than 5 seconds");

    /* The song whose dance, stage and lights it borrows. */
    const int base = ini[@"dance"] ? [[ini[@"dance"] stringByTrimmingCharactersInSet:NSCharacterSet.letterCharacterSet] intValue] : 4;
    NSString *from = [NSString stringWithFormat:@"S%03d", base];
    const bimv *model = NULL;
    for (int i = 0; i < list->count; i++) if (!strcmp(bimv_text(list->item[i], "musicId_"), from.UTF8String)) model = list->item[i];
    if (!model || base > 30) return complain(where, [@"no song of the game to take the dance from: " stringByAppendingString:from]);

    /* Its number, which saved games know it by: from the folder's name unless it is given. */
    int number = ini[@"number"].intValue;
    if (number < SONG_FIRST_NEW || number > 999) number = SONG_FIRST_NEW + (int)(bimv_hash(where, strlen(where)) % (1000 - SONG_FIRST_NEW));
    for (int tries = 0, taken = 1; taken && tries < 1000; tries++) {
        taken = 0;
        for (int i = 0; i < list->count; i++) taken |= atoi(bimv_text(list->item[i], "id_")) == number;
        if (taken && ++number > 999) number = SONG_FIRST_NEW;
    }
    NSString *name = [NSString stringWithFormat:@"S%03d", number];

    const double bpm = ini[@"tempo"].doubleValue > 0 ? ini[@"tempo"].doubleValue : 120;
    NSString *file = ini[@"chart"] ?: @"chart.mid", *full = [folder stringByAppendingPathComponent:file], *problem;
    if ([file.pathExtension.lowercaseString isEqualToString:@"txt"]) {
        NSString *all = [NSString stringWithContentsOfFile:full encoding:NSUTF8StringEncoding error:NULL];
        problem = all ? read_text(all, bpm, c) : [@"cannot read " stringByAppendingString:file];
    } else {
        NSData *d = [NSData dataWithContentsOfFile:full];
        problem = d ? read_midi(d, c) : [@"cannot read " stringByAppendingString:file];
    }
    if (problem) return complain(where, problem);
    if (!c->tempo_count || c->tempos[0].beat > 0) {
        memmove(c->tempos + 1, c->tempos, (size_t)(c->tempo_count < 511 ? c->tempo_count : 511) * sizeof *c->tempos);
        c->tempos[0] = (tempo){ 0, bpm };
        if (c->tempo_count < 512) c->tempo_count++;
    }
    NSString *words = [NSString stringWithContentsOfFile:[folder stringByAppendingPathComponent:ini[@"lyrics"] ?: @"lyrics.txt"] encoding:NSUTF8StringEncoding error:NULL];
    if (words) read_lyrics(words, c->tempos[0].bpm, c);

    int most = 0;
    for (int l = 0; l < LEVELS; l++) { qsort(c->level[l].p, (size_t)c->level[l].n, sizeof(note), by_beat); if (c->level[l].n) most = 1; }
    if (!most) return complain(where, @"the chart has no notes: its tracks are named easy, normal, challenge and expert");
    const double late = ini[@"offset"].doubleValue / 1000 * c->tempos[0].bpm / 60;    /* the notes, not the sound */

    /* The chart: the tempo and the words, then a track for each difficulty, and two that are not played. */
    bimv *all = bimv_new(BIMV_LIST), *track = bimv_new(BIMV_LIST), *lines = bimv_new(BIMV_LIST);
    bimv_add(track, event_text("trackName", name.UTF8String, 0));
    for (int i = 0; i < c->tempo_count; i++) bimv_add(track, event_pair("setTempo", tick_of(c->tempos[i].beat), 0, bimv_float((float)c->tempos[i].bpm), NULL));
    bimv_add(track, event_pair("timeSignature", 0, 0, bimv_int(4), bimv_int(4)));
    bimv_add(track, event_pair("end", 0, 0, bimv_int(0), bimv_int(0)));
    for (int i = 0; i < c->lyric_count; i++) {
        const lyric *y = &c->lyrics[i];
        const int tick = tick_of(y->beat);
        const uint32_t key = *y->text ? bimv_hash(y->text, strlen(y->text)) : 0;
        NSString *line = @(y->text) ?: @"";
        bimv *row = bimv_new(BIMV_LIST);
        bimv_add(row, bimv_int(tick * 2));          /* this table counts 960 to a beat */
        bimv_add(row, bimv_string([NSString stringWithFormat:@"0x%x", key].UTF8String));
        bimv_add(row, bimv_int(track->count));
        bimv_add(row, bimv_int(key ? 0 : 3));
        bimv_add(row, bimv_string("1"));
        bimv_add(row, sjis(line));
        bimv_add(lines, row);
        bimv *e = event("lyrics", tick, -1);
        bimv_set(e, "crc", bimv_int((int32_t)key));
        bimv_set(e, "text", bimv_string(y->text));
        bimv_add(track, e);
        if (!key) continue;
        CGContextRef g;
        uint32_t *px = new_canvas(256, 16, &g);
        draw_text(g, line, 2, 12.2, 11.5, 250, 0, RGB(255, 255, 255), RGB(40, 44, 48), 1.1, 0);
        CGContextRelease(g);
        put_picture(data, [NSString stringWithFormat:@"SCENEDATA/%@/PSP/0X%X.GIM", name, key], px, 256, 16, pictures);
        free(px);
    }
    bimv_add(all, track);
    int fewest = 0, moved = 0;
    for (int l = 0; l < LEVELS + 2; l++) {
        /* A difficulty that was not written is the nearest one that was. */
        const notes *n = &c->level[l < LEVELS ? l : 0];
        for (int d = 1; d < LEVELS && !n->n; d++) {
            if (l - d >= 0 && l - d < LEVELS && c->level[l - d].n) n = &c->level[l - d];
            else if (l + d < LEVELS && c->level[l + d].n) n = &c->level[l + d];
        }
        track = bimv_new(BIMV_LIST);
        bimv_add(track, event_text("trackName", l < LEVELS ? LEVEL[l] : "none", l + 1));
        bimv_add(track, event_text("instName", "Buttons", l + 1));
        int last = 0;
        for (int i = 0; i < n->n && l < LEVELS; i++) {
            const int tick = tick_of(n->p[i].beat + late), pitch = in_lane(n->p[i].pitch, l);
            int again = 0;
            for (int k = i; k-- && n->p[k].beat == n->p[i].beat; ) again |= in_lane(n->p[k].pitch, l) == pitch;
            if (again) continue;
            moved += n == &c->level[l] && pitch != n->p[i].pitch;
            const int held = n->p[i].length * PER_BEAT > TAP * 1.25 ? tick_of(n->p[i].length) : TAP;
            bimv *e = event_pair("note", tick, l + 1, bimv_int(pitch), bimv_int(100));
            bimv_set(e, "duration", bimv_int(held));
            bimv_add(track, e);
            if (tick + held > last) last = tick + held;
        }
        if (!fewest) fewest = last;
        bimv_add(track, event_pair("end", last ? last : fewest, l + 1, bimv_int(0), bimv_int(0)));
        bimv_add(all, track);
    }
    if (moved) fprintf(stderr, "mods: %s: %d notes are on buttons their difficulty does not have, and were moved to ones it has\n", where, moved);
    put_tree(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@.MBITS", name, name], all);
    put_tree(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@_LYRICS.MBITS", name, name], lines);

    bimv *table = read_tree(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@_TABLE.MBITS", from, from]);
    if (!table || table->type != BIMV_LIST || table->count < 3) { bimv_free(table); return complain(where, @"the game's own song cannot be read"); }
    bimv_free(table->item[0]);
    table->item[0] = bimv_string(name.UTF8String);
    bimv_free(table->item[2]);
    table->item[2] = sjis(title);
    put_tree(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@_TABLE.MBITS", name, name], table);

    /* The scene names its sound; what else it names stays the other song's. */
    size_t n;
    uint8_t *scene = archive_get(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@.BSX", from, from].UTF8String, &n);
    if (!scene) return complain(where, @"the game's own song has no scene");
    const char *wav = [from stringByAppendingString:@".wav"].UTF8String;
    for (size_t i = 0; i + 8 <= n; i++) if (!memcmp(scene + i, wav, 8)) memcpy(scene + i, name.UTF8String, 4);
    if (n > 0x15C) {
        /* How long it all lasts, in frames; how long the sound does, in seconds and frames; and the first actor. */
        const float seconds = (float)length;
        const uint32_t frames = (uint32_t)(length * 60);
        le(scene + 0x44, frames, 4);
        memcpy(scene + 0x140, &seconds, 4);
        le(scene + 0x144, frames, 4);
        le(scene + 0x158, frames, 4);
    }
    archive_put(data, [NSString stringWithFormat:@"SCENEDATA/%@/%@.BSX", name, name].UTF8String, scene, n);
    free(scene);
    archive_link(data, [NSString stringWithFormat:@"SCENEDATA/%@/PSP/0X0.GIM", name].UTF8String, [NSString stringWithFormat:@"SCENEDATA/%@/PSP/0X0.GIM", from].UTF8String);
    for (NSString *part in @[ @"", @"_P1", @"_P2", @"_P3" ])
        archive_link(data, [NSString stringWithFormat:@"MOTIONS/%@%@.BMM", name, part].UTF8String, [NSString stringWithFormat:@"MOTIONS/%@%@.BMM", from, part].UTF8String);

    const double preview = ini[@"preview"] ? ini[@"preview"].doubleValue : begin + length / 3;
    put_sound(sound, [NSString stringWithFormat:@"SOUND/STREAM/PSP/%@.AT3", name], audio, begin, length);
    put_sound(sound, [NSString stringWithFormat:@"SOUND/STREAM/PSP/%@_SHORT.AT3", name], audio, preview, fmin(20, fmax(5, whole - preview)));
    draw_pictures(data, folder, ini[@"picture"] ?: @"", number, title, artist, pictures);

    bimv *entry = bimv_copy(model);
    const struct { const char *key; NSString *value; } SET[] = {
        { "id_", [NSString stringWithFormat:@"%d", number] }, { "musicId_", name }, { "listIcon_", [NSString stringWithFormat:@"banner%03d", number] },
        { "name_", title }, { "pname_", artist }, { "lyricist_", ini[@"lyricist"] ?: artist }, { "composer_", ini[@"composer"] ?: artist },
        { "arranger_", ini[@"arranger"] ?: ini[@"composer"] ?: artist }, { "scoreName_", [NSString stringWithFormat:@"music_sequence/%@.mbits", name] },
        { "tempo_", [NSString stringWithFormat:@"%.0f", c->tempos[0].bpm] }, { "length_", [NSString stringWithFormat:@"%.0f", length] },
        { "openId_", @"1" }, { "downloadFlg_", @"0" },
    };
    for (size_t i = 0; i < sizeof SET / sizeof *SET; i++) bimv_set(entry, SET[i].key, sjis(SET[i].value));
    if (ini[@"dancer"]) bimv_set(entry, "choreographer_", sjis(ini[@"dancer"]));
    for (int l = 0; l < LEVELS; l++) {
        const int stars = ini[@(LEVEL[l])].intValue;
        if (stars > 0) bimv_set(entry, [NSString stringWithFormat:@"%sLevel_", LEVEL[l]].UTF8String, sjis([NSString stringWithFormat:@"%d", stars > 10 ? 10 : stars]));
    }
    bimv_add(list, entry);
    fprintf(stderr, "mods: song %d: %s\n", number, title.UTF8String);
    return number;
}

int song_build(const char *folder, archive *data, archive *sound, bimv *list, const char *pictures) {
    chart *c = calloc(1, sizeof *c);
    if (!c) return 0;
    int number;
    @autoreleasepool { number = build(@(folder), data, sound, list, pictures, c); }
    for (int l = 0; l < LEVELS; l++) free(c->level[l].p);
    free(c);
    return number;
}

/* ---- titles ---------------------------------------------------------------------------- */

static struct { int number; char title[192], artist[192]; } g_song[512];
static int g_songs;

void song_titles(archive *data) {
    bimv *list = read_tree(data, @SONG_LIST);
    @autoreleasepool {
        for (int i = 0; list && i < list->count && g_songs < 512; i++) {
            g_song[g_songs].number = atoi(bimv_text(list->item[i], "id_"));
            snprintf(g_song[g_songs].title, sizeof g_song->title, "%s", NAMED(from_sjis(bimv_text(list->item[i], "name_"))));
            snprintf(g_song[g_songs++].artist, sizeof g_song->artist, "%s", NAMED(from_sjis(bimv_text(list->item[i], "pname_"))));
        }
    }
    bimv_free(list);
}

int song_number(int i) { return i < g_songs ? g_song[i].number : 0; }

int song_title(int number, char *title, char *artist, int size) {
    for (int i = 0; i < g_songs; i++) {
        if (g_song[i].number != number) continue;
        snprintf(title, (size_t)size, "%s", g_song[i].title);
        snprintf(artist, (size_t)size, "%s", g_song[i].artist);
        return 1;
    }
    return 0;
}
