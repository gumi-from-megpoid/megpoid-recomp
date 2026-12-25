/* The part of Apple's Core Graphics and Core Text that this program draws with. On a Mac it is that; anywhere
 * else src/port/cg.c does the same over plutovg. */
#ifndef MEGPOID_CG_H
#define MEGPOID_CG_H

#include <stdint.h>

#ifdef __APPLE__
#include <CoreText/CoreText.h>
#else
#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2 (M_PI / 2)
#define M_PI_4 (M_PI / 4)
#endif

typedef double CGFloat;
typedef struct { CGFloat x, y; } CGPoint;
typedef struct { CGFloat width, height; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;
typedef struct { CGFloat a, b, c, d, tx, ty; } CGAffineTransform;
typedef struct cg_path cg_path;
typedef cg_path *CGMutablePathRef;
typedef const cg_path *CGPathRef;
typedef struct cg_context *CGContextRef;
typedef struct cg_font *CTFontRef;

static inline CGPoint CGPointMake(CGFloat x, CGFloat y) { return (CGPoint){ x, y }; }
static inline CGRect CGRectMake(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { return (CGRect){ { x, y }, { w, h } }; }
static inline CGFloat CGRectGetMinX(CGRect r) { return r.origin.x; }
static inline CGFloat CGRectGetMinY(CGRect r) { return r.origin.y; }
static inline CGFloat CGRectGetMidX(CGRect r) { return r.origin.x + r.size.width / 2; }
static inline CGFloat CGRectGetMidY(CGRect r) { return r.origin.y + r.size.height / 2; }
static inline CGFloat CGRectGetMaxX(CGRect r) { return r.origin.x + r.size.width; }
static inline CGFloat CGRectGetMaxY(CGRect r) { return r.origin.y + r.size.height; }
static inline bool CGRectIsNull(CGRect r) { return isinf(r.origin.x); }
static inline CGRect CGRectInset(CGRect r, CGFloat x, CGFloat y) { return CGRectMake(r.origin.x + x, r.origin.y + y, r.size.width - 2 * x, r.size.height - 2 * y); }
static inline bool CGRectContainsPoint(CGRect r, CGPoint p) { return p.x >= r.origin.x && p.y >= r.origin.y && p.x < CGRectGetMaxX(r) && p.y < CGRectGetMaxY(r); }
static inline CGAffineTransform CGAffineTransformMakeTranslation(CGFloat x, CGFloat y) { return (CGAffineTransform){ 1, 0, 0, 1, x, y }; }
CGAffineTransform CGAffineTransformRotate(CGAffineTransform t, CGFloat angle);

typedef enum { kCGLineCapButt, kCGLineCapRound } CGLineCap;
typedef enum { kCGLineJoinMiter, kCGLineJoinRound } CGLineJoin;
typedef enum { kCGPathFill = 0, kCGPathStroke = 2, kCGPathFillStroke = 3 } CGPathDrawingMode;
typedef enum { kCGBlendModeNormal, kCGBlendModeSourceAtop, kCGBlendModeCopy } CGBlendMode;
typedef enum { kCGPathElementMoveToPoint, kCGPathElementAddLineToPoint, kCGPathElementAddQuadCurveToPoint, kCGPathElementAddCurveToPoint, kCGPathElementCloseSubpath } CGPathElementType;
typedef struct { CGPathElementType type; CGPoint *points; } CGPathElement;

CGMutablePathRef CGPathCreateMutable(void);
void CGPathRelease(CGPathRef p);
void CGPathMoveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y);
void CGPathAddLineToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y);
void CGPathAddQuadCurveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat x, CGFloat y);
void CGPathAddCurveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat bx, CGFloat by, CGFloat x, CGFloat y);
void CGPathAddArc(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y, CGFloat r, CGFloat from, CGFloat to, bool clockwise);
void CGPathAddArcToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat bx, CGFloat by, CGFloat r);
void CGPathCloseSubpath(CGMutablePathRef p);
void CGPathAddPath(CGMutablePathRef p, const CGAffineTransform *t, CGPathRef add);
void CGPathAddRect(CGMutablePathRef p, const CGAffineTransform *m, CGRect r);
void CGPathAddEllipseInRect(CGMutablePathRef p, const CGAffineTransform *t, CGRect r);
CGPathRef CGPathCreateWithRect(CGRect r, const CGAffineTransform *t);
CGPathRef CGPathCreateWithEllipseInRect(CGRect r, const CGAffineTransform *t);
CGPathRef CGPathCreateWithRoundedRect(CGRect r, CGFloat rx, CGFloat ry, const CGAffineTransform *t);
CGPathRef CGPathCreateCopyByTransformingPath(CGPathRef p, const CGAffineTransform *t);
CGRect CGPathGetPathBoundingBox(CGPathRef p);
void CGPathApply(CGPathRef p, void *info, void (*each)(void *info, const CGPathElement *e));

void CGContextRelease(CGContextRef c);
void CGContextSaveGState(CGContextRef c);
void CGContextRestoreGState(CGContextRef c);
void CGContextTranslateCTM(CGContextRef c, CGFloat x, CGFloat y);
void CGContextScaleCTM(CGContextRef c, CGFloat x, CGFloat y);
void CGContextRotateCTM(CGContextRef c, CGFloat angle);
CGAffineTransform CGContextGetUserSpaceToDeviceSpaceTransform(CGContextRef c);
void CGContextSetLineWidth(CGContextRef c, CGFloat w);
void CGContextSetLineCap(CGContextRef c, CGLineCap cap);
void CGContextSetLineJoin(CGContextRef c, CGLineJoin join);
void CGContextSetBlendMode(CGContextRef c, CGBlendMode mode);
void CGContextMoveToPoint(CGContextRef c, CGFloat x, CGFloat y);
void CGContextAddLineToPoint(CGContextRef c, CGFloat x, CGFloat y);
void CGContextAddArc(CGContextRef c, CGFloat x, CGFloat y, CGFloat r, CGFloat from, CGFloat to, int clockwise);
void CGContextClosePath(CGContextRef c);
void CGContextAddPath(CGContextRef c, CGPathRef p);
void CGContextFillPath(CGContextRef c);
void CGContextStrokePath(CGContextRef c);
void CGContextDrawPath(CGContextRef c, CGPathDrawingMode mode);
void CGContextClip(CGContextRef c);
void CGContextClipToRect(CGContextRef c, CGRect r);
void CGContextFillRect(CGContextRef c, CGRect r);
void CGContextStrokeRect(CGContextRef c, CGRect r);
void CGContextClearRect(CGContextRef c, CGRect r);
void CGContextFillEllipseInRect(CGContextRef c, CGRect r);
void CGContextStrokeEllipseInRect(CGContextRef c, CGRect r);

CGFloat CTFontGetCapHeight(CTFontRef f);
#endif

/* What takes a page of Apple's in each place it is used. Colours are 0xAABBGGRR. */
void cg_fill_colour(CGContextRef c, uint32_t colour);
void cg_stroke_colour(CGContextRef c, uint32_t colour);
/* In pixels of the canvas, y upwards. */
void cg_shadow(CGContextRef c, CGFloat x, CGFloat y, CGFloat blur, uint32_t colour);
/* Over all that is not clipped away; from a to b, or from the middle a to r around it. `at` may be NULL. */
void cg_line_gradient(CGContextRef c, const uint32_t *colours, int n, CGPoint a, CGPoint b);
void cg_round_gradient(CGContextRef c, const uint32_t *colours, const CGFloat *at, int n, CGPoint middle, CGFloat r);
/* A picture as art_file gives it, its top row at the top of r. */
void cg_picture(CGContextRef c, const uint32_t *px, int w, int h, CGRect r);
/* w by h units of `k` pixels, over `px`; y goes down. */
CGContextRef cg_canvas(uint32_t *px, int w, int h, double k, int bgra);
/* A font's file, and the font at a size; NULL if it cannot be read. */
typedef struct cg_face cg_face;
cg_face *cg_face_open(const char *path);
CTFontRef cg_font(cg_face *f, CGFloat size);
void cg_font_release(CTFontRef f);
CGPathRef cg_outline(const char *utf8, CTFontRef f, CGFloat *width);

/* Any common kind of file, 0xAABBGGRR with colours times their alpha. 0 if it worked. */
uint32_t *cg_read_picture(const char *path, int *w, int *h);
int cg_write_png(const char *path, const uint32_t *px, int w, int h);        /* plain colours */

#endif
