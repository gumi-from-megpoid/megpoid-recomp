/* See cg.h: the parts that are ours, over Apple's. */
#include "cg.h"

#include <ImageIO/ImageIO.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static CGColorSpaceRef g_space;
static void make_space(void) { g_space = CGColorSpaceCreateDeviceRGB(); }
static CGColorSpaceRef space(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, make_space);
    return g_space;
}

static CGColorRef colour_of(uint32_t c) {
    const CGFloat v[4] = { (c & 255) / 255.0, (c >> 8 & 255) / 255.0, (c >> 16 & 255) / 255.0, (c >> 24) / 255.0 };
    return CGColorCreate(space(), v);
}

void cg_fill_colour(CGContextRef c, uint32_t v) { CGColorRef k = colour_of(v); CGContextSetFillColorWithColor(c, k); CGColorRelease(k); }
void cg_stroke_colour(CGContextRef c, uint32_t v) { CGColorRef k = colour_of(v); CGContextSetStrokeColorWithColor(c, k); CGColorRelease(k); }
void cg_shadow(CGContextRef c, CGFloat x, CGFloat y, CGFloat blur, uint32_t v) {
    CGColorRef k = colour_of(v);
    CGContextSetShadowWithColor(c, CGSizeMake(x, y), blur, k);
    CGColorRelease(k);
}

static CGGradientRef gradient(const uint32_t *colours, const CGFloat *at, int n) {
    CGFloat v[16][4];
    for (int i = 0; i < n && i < 16; i++) for (int s = 0; s < 4; s++) v[i][s] = (colours[i] >> s * 8 & 255) / 255.0;
    return CGGradientCreateWithColorComponents(space(), v[0], at, (size_t)n);
}
void cg_line_gradient(CGContextRef c, const uint32_t *colours, int n, CGPoint a, CGPoint b) {
    CGGradientRef g = gradient(colours, NULL, n);
    CGContextDrawLinearGradient(c, g, a, b, 0);
    CGGradientRelease(g);
}
void cg_round_gradient(CGContextRef c, const uint32_t *colours, const CGFloat *at, int n, CGPoint m, CGFloat r) {
    CGGradientRef g = gradient(colours, at, n);
    CGContextDrawRadialGradient(c, g, m, 0, m, r, kCGGradientDrawsAfterEndLocation);
    CGGradientRelease(g);
}

static CGImageRef image_of(const uint32_t *px, int w, int h, CGImageAlphaInfo alpha) {
    CGDataProviderRef d = CGDataProviderCreateWithData(NULL, px, (size_t)w * (size_t)h * 4, NULL);
    CGImageRef i = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4, space(), (CGBitmapInfo)alpha, d, NULL, false, kCGRenderingIntentDefault);
    CGDataProviderRelease(d);
    return i;
}

void cg_picture(CGContextRef c, const uint32_t *px, int w, int h, CGRect r) {
    CGImageRef i = image_of(px, w, h, kCGImageAlphaLast);
    if (!i) return;
    CGContextSaveGState(c);
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    CGContextTranslateCTM(c, 0, 2 * r.origin.y + r.size.height);
    CGContextScaleCTM(c, 1, -1);
    CGContextDrawImage(c, r, i);
    CGContextRestoreGState(c);
    CGImageRelease(i);
}

CGContextRef cg_canvas(uint32_t *px, int w, int h, double k, int bgra) {
    CGContextRef c = CGBitmapContextCreate(px, (size_t)(w * k), (size_t)(h * k), 8, (size_t)(w * k) * 4, space(),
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

struct cg_face { CGFontRef font; };
cg_face *cg_face_open(const char *path) {
    CGDataProviderRef d = CGDataProviderCreateWithFilename(path);
    CGFontRef font = d ? CGFontCreateWithDataProvider(d) : NULL;
    CGDataProviderRelease(d);
    cg_face *f = font ? malloc(sizeof *f) : NULL;
    if (f) f->font = font;
    return f;
}
CTFontRef cg_font(cg_face *f, CGFloat size) { return f ? CTFontCreateWithGraphicsFont(f->font, size, NULL, NULL) : CTFontCreateWithName(CFSTR("HiraMaruProN-W4"), size, NULL); }
void cg_font_release(CTFontRef f) { CFRelease(f); }

CGPathRef cg_outline(const char *utf8, CTFontRef font, CGFloat *width) {
    CGMutablePathRef all = CGPathCreateMutable();
    CFStringRef s = CFStringCreateWithCString(NULL, utf8, kCFStringEncodingUTF8);
    *width = 0;
    if (!s) return all;
    CFDictionaryRef with = CFDictionaryCreate(NULL, (const void *[]){ kCTFontAttributeName }, (const void *[]){ font }, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef a = CFAttributedStringCreate(NULL, s, with);
    CTLineRef line = CTLineCreateWithAttributedString(a);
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
    CFRelease(with);
    CFRelease(s);
    return all;
}

static CFURLRef url_of(const char *path) { return CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false); }

uint32_t *cg_read_picture(const char *path, int *w, int *h) {
    CFURLRef url = url_of(path);
    CGImageSourceRef s = url ? CGImageSourceCreateWithURL(url, NULL) : NULL;
    CGImageRef i = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL;
    if (s) CFRelease(s);
    if (url) CFRelease(url);
    if (!i) return NULL;
    const size_t iw = CGImageGetWidth(i), ih = CGImageGetHeight(i);
    uint32_t *px = iw && ih && iw <= 8192 && ih <= 8192 ? calloc(iw * ih, 4) : NULL;
    CGContextRef c = px ? CGBitmapContextCreate(px, iw, ih, 8, iw * 4, space(), (CGBitmapInfo)kCGImageAlphaPremultipliedLast) : NULL;
    if (c) {
        CGContextDrawImage(c, CGRectMake(0, 0, iw, ih), i);
        CGContextRelease(c);
        *w = (int)iw;
        *h = (int)ih;
    } else { free(px); px = NULL; }
    CGImageRelease(i);
    return px;
}

int cg_write_png(const char *path, const uint32_t *px, int w, int h) {
    int bad = 1;
    CFURLRef url = url_of(path);
    CGImageRef i = image_of(px, w, h, kCGImageAlphaLast);
    CGImageDestinationRef to = url ? CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL) : NULL;
    if (i && to) { CGImageDestinationAddImage(to, i, NULL); bad = !CGImageDestinationFinalize(to); }
    if (to) CFRelease(to);
    CGImageRelease(i);
    if (url) CFRelease(url);
    return bad ? -1 : 0;
}
