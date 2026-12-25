/* See cg.h: Core Graphics and Core Text, as far as this program goes, over plutovg and stb_truetype. */
#include "cg.h"
#include "port.h"

#include <plutovg.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif
#include <plutovg-stb-truetype.h>
#pragma GCC diagnostic pop

/* ---- paths ----------------------------------------------------------------------- */

typedef struct { CGPathElementType type; CGPoint p[3]; } element;
struct cg_path { element *e; int n, room; CGPoint at, began; };
static const int POINTS[5] = { 1, 1, 2, 3, 0 };

static CGPoint moved(const CGAffineTransform *t, CGFloat x, CGFloat y) {
    return t ? (CGPoint){ t->a * x + t->c * y + t->tx, t->b * x + t->d * y + t->ty } : (CGPoint){ x, y };
}

CGAffineTransform CGAffineTransformRotate(CGAffineTransform t, CGFloat angle) {
    const CGFloat s = sin(angle), c = cos(angle);
    return (CGAffineTransform){ c * t.a + s * t.c, c * t.b + s * t.d, c * t.c - s * t.a, c * t.d - s * t.b, t.tx, t.ty };
}

CGMutablePathRef CGPathCreateMutable(void) {
    cg_path *p = calloc(1, sizeof *p);
    if (!p) abort();
    return p;
}

void CGPathRelease(CGPathRef p) { if (p) { free(p->e); free((void *)p); } }

static void add(cg_path *p, CGPathElementType type, CGPoint a, CGPoint b, CGPoint c) {
    if (p->n == p->room && !(p->e = realloc(p->e, (size_t)(p->room = p->room * 2 + 16) * sizeof *p->e))) abort();
    p->e[p->n++] = (element){ type, { a, b, c } };
    if (type == kCGPathElementMoveToPoint) p->began = a;
    p->at = type == kCGPathElementCloseSubpath ? p->began : type == kCGPathElementAddCurveToPoint ? c : type == kCGPathElementAddQuadCurveToPoint ? b : a;
}
static const CGPoint NONE = { 0, 0 };

void CGPathMoveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y) { add(p, kCGPathElementMoveToPoint, moved(t, x, y), NONE, NONE); }
void CGPathAddLineToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y) { add(p, kCGPathElementAddLineToPoint, moved(t, x, y), NONE, NONE); }
void CGPathAddQuadCurveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat x, CGFloat y) {
    add(p, kCGPathElementAddQuadCurveToPoint, moved(t, ax, ay), moved(t, x, y), NONE);
}
void CGPathAddCurveToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat bx, CGFloat by, CGFloat x, CGFloat y) {
    add(p, kCGPathElementAddCurveToPoint, moved(t, ax, ay), moved(t, bx, by), moved(t, x, y));
}
void CGPathCloseSubpath(CGMutablePathRef p) { if (p->n) add(p, kCGPathElementCloseSubpath, NONE, NONE, NONE); }

void CGPathAddArc(CGMutablePathRef p, const CGAffineTransform *t, CGFloat x, CGFloat y, CGFloat r, CGFloat from, CGFloat to, bool clockwise) {
    CGFloat sweep = to - from;
    if (clockwise) { while (sweep > 0) sweep -= 2 * M_PI; } else while (sweep < 0) sweep += 2 * M_PI;
    if (fabs(sweep) > 2 * M_PI) sweep = sweep > 0 ? 2 * M_PI : -2 * M_PI;
    const int parts = (int)ceil(fabs(sweep) / M_PI_2 - 1e-9);
    const CGFloat step = parts ? sweep / parts : 0, k = 4.0 / 3 * tan(step / 4) * r;
    if (p->n && p->e[p->n - 1].type != kCGPathElementCloseSubpath) CGPathAddLineToPoint(p, t, x + r * cos(from), y + r * sin(from));
    else CGPathMoveToPoint(p, t, x + r * cos(from), y + r * sin(from));
    for (int i = 0; i < parts; i++) {
        const CGFloat a = from + i * step, b = a + step;
        CGPathAddCurveToPoint(p, t, x + r * cos(a) - k * sin(a), y + r * sin(a) + k * cos(a), x + r * cos(b) + k * sin(b), y + r * sin(b) - k * cos(b), x + r * cos(b), y + r * sin(b));
    }
}

/* Without a transform: nothing here has one. */
void CGPathAddArcToPoint(CGMutablePathRef p, const CGAffineTransform *t, CGFloat ax, CGFloat ay, CGFloat bx, CGFloat by, CGFloat r) {
    (void)t;
    const CGFloat ux = p->at.x - ax, uy = p->at.y - ay, vx = bx - ax, vy = by - ay, lu = hypot(ux, uy), lv = hypot(vx, vy);
    const CGFloat across = lu > 0 && lv > 0 ? (ux * vy - uy * vx) / (lu * lv) : 0;
    if (fabs(across) < 1e-9 || r <= 0) { CGPathAddLineToPoint(p, NULL, ax, ay); return; }
    const CGFloat along = (ux * vx + uy * vy) / (lu * lv), angle = acos(along < -1 ? -1 : along > 1 ? 1 : along), far = r / tan(angle / 2);
    const CGPoint s = { ax + ux / lu * far, ay + uy / lu * far }, e = { ax + vx / lv * far, ay + vy / lv * far };
    const CGFloat k = 4.0 / 3 * tan((M_PI - angle) / 4) * r;
    CGPathAddLineToPoint(p, NULL, s.x, s.y);
    CGPathAddCurveToPoint(p, NULL, s.x - ux / lu * k, s.y - uy / lu * k, e.x - vx / lv * k, e.y - vy / lv * k, e.x, e.y);
}

void CGPathAddPath(CGMutablePathRef p, const CGAffineTransform *t, CGPathRef more) {
    for (int i = 0; i < more->n; i++) {
        const element *e = &more->e[i];
        CGPoint v[3] = { NONE, NONE, NONE };
        for (int k = 0; k < POINTS[e->type]; k++) v[k] = moved(t, e->p[k].x, e->p[k].y);
        add(p, e->type, v[0], v[1], v[2]);
    }
}

void CGPathAddRect(CGMutablePathRef p, const CGAffineTransform *m, CGRect r) {
    CGPathMoveToPoint(p, m, r.origin.x, r.origin.y);
    CGPathAddLineToPoint(p, m, r.origin.x + r.size.width, r.origin.y);
    CGPathAddLineToPoint(p, m, r.origin.x + r.size.width, r.origin.y + r.size.height);
    CGPathAddLineToPoint(p, m, r.origin.x, r.origin.y + r.size.height);
    CGPathCloseSubpath(p);
}
void CGPathAddEllipseInRect(CGMutablePathRef p, const CGAffineTransform *t, CGRect r) {
    static const CGFloat K = 0.5522847498307936;
    const CGFloat a = r.size.width / 2, b = r.size.height / 2, x = r.origin.x + a, y = r.origin.y + b;
    CGPathMoveToPoint(p, t, x + a, y);
    CGPathAddCurveToPoint(p, t, x + a, y + K * b, x + K * a, y + b, x, y + b);
    CGPathAddCurveToPoint(p, t, x - K * a, y + b, x - a, y + K * b, x - a, y);
    CGPathAddCurveToPoint(p, t, x - a, y - K * b, x - K * a, y - b, x, y - b);
    CGPathAddCurveToPoint(p, t, x + K * a, y - b, x + a, y - K * b, x + a, y);
    CGPathCloseSubpath(p);
}

static void add_rect(cg_path *p, const CGAffineTransform *t, CGRect r) {
    CGPathMoveToPoint(p, t, r.origin.x, r.origin.y);
    CGPathAddLineToPoint(p, t, CGRectGetMaxX(r), r.origin.y);
    CGPathAddLineToPoint(p, t, CGRectGetMaxX(r), CGRectGetMaxY(r));
    CGPathAddLineToPoint(p, t, r.origin.x, CGRectGetMaxY(r));
    CGPathCloseSubpath(p);
}

CGPathRef CGPathCreateWithRect(CGRect r, const CGAffineTransform *t) { cg_path *p = CGPathCreateMutable(); add_rect(p, t, r); return p; }
CGPathRef CGPathCreateWithEllipseInRect(CGRect r, const CGAffineTransform *t) { cg_path *p = CGPathCreateMutable(); CGPathAddEllipseInRect(p, t, r); return p; }

CGPathRef CGPathCreateWithRoundedRect(CGRect r, CGFloat rx, CGFloat ry, const CGAffineTransform *t) {
    if (rx <= 0 || ry <= 0) return CGPathCreateWithRect(r, t);
    static const CGFloat K = 1 - 0.5522847498307936;
    const CGFloat x0 = r.origin.x, y0 = r.origin.y, x1 = CGRectGetMaxX(r), y1 = CGRectGetMaxY(r), kx = rx * K, ky = ry * K;
    cg_path *p = CGPathCreateMutable();
    CGPathMoveToPoint(p, t, x0 + rx, y0);
    CGPathAddLineToPoint(p, t, x1 - rx, y0);
    CGPathAddCurveToPoint(p, t, x1 - kx, y0, x1, y0 + ky, x1, y0 + ry);
    CGPathAddLineToPoint(p, t, x1, y1 - ry);
    CGPathAddCurveToPoint(p, t, x1, y1 - ky, x1 - kx, y1, x1 - rx, y1);
    CGPathAddLineToPoint(p, t, x0 + rx, y1);
    CGPathAddCurveToPoint(p, t, x0 + kx, y1, x0, y1 - ky, x0, y1 - ry);
    CGPathAddLineToPoint(p, t, x0, y0 + ry);
    CGPathAddCurveToPoint(p, t, x0, y0 + ky, x0 + kx, y0, x0 + rx, y0);
    CGPathCloseSubpath(p);
    return p;
}

CGPathRef CGPathCreateCopyByTransformingPath(CGPathRef p, const CGAffineTransform *t) { cg_path *q = CGPathCreateMutable(); CGPathAddPath(q, t, p); return q; }

static CGFloat on_curve(CGFloat a, CGFloat b, CGFloat c, CGFloat d, CGFloat t) {
    const CGFloat u = 1 - t;
    return u * u * u * a + 3 * u * u * t * b + 3 * u * t * t * c + t * t * t * d;
}
static void reach(CGFloat *low, CGFloat *high, CGFloat a, CGFloat b, CGFloat c, CGFloat d) {
    *low = fmin(*low, fmin(a, d));
    *high = fmax(*high, fmax(a, d));
    /* Where the slope is nothing. */
    const CGFloat A = -a + 3 * b - 3 * c + d, B = 2 * (a - 2 * b + c), C = b - a;
    CGFloat t[2] = { -1, -1 };
    if (fabs(A) < 1e-12) { if (fabs(B) > 1e-12) t[0] = -C / B; }
    else { const CGFloat D = B * B - 4 * A * C; if (D >= 0) { t[0] = (-B + sqrt(D)) / (2 * A); t[1] = (-B - sqrt(D)) / (2 * A); } }
    for (int i = 0; i < 2; i++) if (t[i] > 0 && t[i] < 1) { const CGFloat v = on_curve(a, b, c, d, t[i]); *low = fmin(*low, v); *high = fmax(*high, v); }
}

CGRect CGPathGetPathBoundingBox(CGPathRef p) {
    CGFloat x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    CGPoint at = NONE, began = NONE;
    for (int i = 0; i < p->n; i++) {
        const element *e = &p->e[i];
        CGPoint b = at, c = at, d = at;
        switch (e->type) {
        case kCGPathElementMoveToPoint: at = began = e->p[0]; continue;
        case kCGPathElementAddLineToPoint: b = at; c = d = e->p[0]; break;
        case kCGPathElementAddQuadCurveToPoint:
            d = e->p[1];
            b = (CGPoint){ at.x + 2.0 / 3 * (e->p[0].x - at.x), at.y + 2.0 / 3 * (e->p[0].y - at.y) };
            c = (CGPoint){ d.x + 2.0 / 3 * (e->p[0].x - d.x), d.y + 2.0 / 3 * (e->p[0].y - d.y) };
            break;
        case kCGPathElementAddCurveToPoint: b = e->p[0]; c = e->p[1]; d = e->p[2]; break;
        case kCGPathElementCloseSubpath: at = began; continue;
        }
        reach(&x0, &x1, at.x, b.x, c.x, d.x);
        reach(&y0, &y1, at.y, b.y, c.y, d.y);
        at = d;
    }
    return x0 > x1 ? CGRectMake(INFINITY, INFINITY, 0, 0) : CGRectMake(x0, y0, x1 - x0, y1 - y0);
}

void CGPathApply(CGPathRef p, void *info, void (*each)(void *, const CGPathElement *)) {
    for (int i = 0; i < p->n; i++) { const CGPathElement e = { p->e[i].type, p->e[i].p }; each(info, &e); }
}

/* ---- canvases ---------------------------------------------------------------------- */

typedef struct { uint32_t fill, stroke, shadow; CGFloat sx, sy, blur; } ink;
struct cg_context {
    plutovg_surface_t *surface;
    plutovg_canvas_t *c;
    cg_path *path;
    int w, h, bgra, depth;
    ink now, kept[32];
};

CGContextRef cg_canvas(uint32_t *px, int w, int h, double k, int bgra) {
    CGContextRef c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->w = (int)(w * k);
    c->h = (int)(h * k);
    c->bgra = bgra;
    c->surface = plutovg_surface_create_for_data((unsigned char *)px, c->w, c->h, c->w * 4);
    c->c = plutovg_canvas_create(c->surface);
    c->path = CGPathCreateMutable();
    c->now.fill = c->now.stroke = 0xFF000000;
    plutovg_canvas_scale(c->c, (float)k, (float)k);
    CGContextSetLineJoin(c, kCGLineJoinRound);
    CGContextSetLineCap(c, kCGLineCapRound);
    return c;
}

void CGContextRelease(CGContextRef c) {
    if (!c) return;
    plutovg_canvas_destroy(c->c);
    plutovg_surface_destroy(c->surface);
    CGPathRelease(c->path);
    free(c);
}

void CGContextSaveGState(CGContextRef c) { if (c->depth < 32) c->kept[c->depth] = c->now; c->depth++; plutovg_canvas_save(c->c); }
void CGContextRestoreGState(CGContextRef c) { if (!c->depth) return; if (--c->depth < 32) c->now = c->kept[c->depth]; plutovg_canvas_restore(c->c); }
void CGContextTranslateCTM(CGContextRef c, CGFloat x, CGFloat y) { plutovg_canvas_translate(c->c, (float)x, (float)y); }
void CGContextScaleCTM(CGContextRef c, CGFloat x, CGFloat y) { plutovg_canvas_scale(c->c, (float)x, (float)y); }
void CGContextRotateCTM(CGContextRef c, CGFloat a) { plutovg_canvas_rotate(c->c, (float)a); }
/* As if y went up, as it does on a Mac: only `a` is looked at. */
CGAffineTransform CGContextGetUserSpaceToDeviceSpaceTransform(CGContextRef c) {
    plutovg_matrix_t m;
    plutovg_canvas_get_matrix(c->c, &m);
    return (CGAffineTransform){ m.a, m.b, m.c, m.d, m.e, m.f };
}
void CGContextSetLineWidth(CGContextRef c, CGFloat w) { plutovg_canvas_set_line_width(c->c, (float)w); }
void CGContextSetLineCap(CGContextRef c, CGLineCap cap) { plutovg_canvas_set_line_cap(c->c, cap == kCGLineCapRound ? PLUTOVG_LINE_CAP_ROUND : PLUTOVG_LINE_CAP_BUTT); }
void CGContextSetLineJoin(CGContextRef c, CGLineJoin join) { plutovg_canvas_set_line_join(c->c, join == kCGLineJoinRound ? PLUTOVG_LINE_JOIN_ROUND : PLUTOVG_LINE_JOIN_MITER); }
void CGContextSetBlendMode(CGContextRef c, CGBlendMode m) { plutovg_canvas_set_operator(c->c, m == kCGBlendModeSourceAtop ? PLUTOVG_OPERATOR_SRC_ATOP : m == kCGBlendModeCopy ? PLUTOVG_OPERATOR_SRC : PLUTOVG_OPERATOR_SRC_OVER); }
void cg_fill_colour(CGContextRef c, uint32_t v) { c->now.fill = v; }
void cg_stroke_colour(CGContextRef c, uint32_t v) { c->now.stroke = v; }
void cg_shadow(CGContextRef c, CGFloat x, CGFloat y, CGFloat blur, uint32_t v) { c->now.shadow = v; c->now.sx = x; c->now.sy = -y; c->now.blur = blur; }

void CGContextMoveToPoint(CGContextRef c, CGFloat x, CGFloat y) { CGPathMoveToPoint(c->path, NULL, x, y); }
void CGContextAddLineToPoint(CGContextRef c, CGFloat x, CGFloat y) { CGPathAddLineToPoint(c->path, NULL, x, y); }
void CGContextAddArc(CGContextRef c, CGFloat x, CGFloat y, CGFloat r, CGFloat a, CGFloat b, int clockwise) { CGPathAddArc(c->path, NULL, x, y, r, a, b, clockwise); }
void CGContextClosePath(CGContextRef c) { CGPathCloseSubpath(c->path); }
void CGContextAddPath(CGContextRef c, CGPathRef p) { CGPathAddPath(c->path, NULL, p); }

static plutovg_color_t colour_of(const struct cg_context *c, uint32_t v) {
    const float r = (float)(v & 255) / 255, b = (float)(v >> 16 & 255) / 255;
    return (plutovg_color_t){ c->bgra ? r : b, (float)(v >> 8 & 255) / 255, c->bgra ? b : r, (float)(v >> 24) / 255 };
}

static void lay_path(plutovg_canvas_t *to, const cg_path *p) {
    plutovg_canvas_new_path(to);
    for (int i = 0; i < p->n; i++) {
        const CGPoint *v = p->e[i].p;
        switch (p->e[i].type) {
        case kCGPathElementMoveToPoint: plutovg_canvas_move_to(to, (float)v[0].x, (float)v[0].y); break;
        case kCGPathElementAddLineToPoint: plutovg_canvas_line_to(to, (float)v[0].x, (float)v[0].y); break;
        case kCGPathElementAddQuadCurveToPoint: plutovg_canvas_quad_to(to, (float)v[0].x, (float)v[0].y, (float)v[1].x, (float)v[1].y); break;
        case kCGPathElementAddCurveToPoint: plutovg_canvas_cubic_to(to, (float)v[0].x, (float)v[0].y, (float)v[1].x, (float)v[1].y, (float)v[2].x, (float)v[2].y); break;
        case kCGPathElementCloseSubpath: plutovg_canvas_close_path(to); break;
        }
    }
}

/* Three boxes after each other are as good as a bell. */
static void blur_rows(uint8_t *a, uint8_t *b, int w, int h, int r) {
    if (r < 1) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) b[x * h + y] = a[y * w + x]; return; }
    const int all = 2 * r + 1;
    uint8_t *row = malloc((size_t)w);
    if (!row) abort();
    for (int y = 0; y < h; y++) {
        uint8_t *p = a + (size_t)y * (size_t)w;
        for (int pass = 0; pass < 3; pass++) {
            int sum = 0;
            for (int x = 0; x < r && x < w; x++) sum += p[x];
            for (int x = 0; x < w; x++) {
                if (x + r < w) sum += p[x + r];
                row[x] = (uint8_t)((sum + all / 2) / all);
                if (x - r >= 0) sum -= p[x - r];
            }
            memcpy(p, row, (size_t)w);
        }
        for (int x = 0; x < w; x++) b[x * h + y] = p[x];
    }
    free(row);
}

static void shadow_of(CGContextRef c, int how) {
    const int w = c->w, h = c->h;
    plutovg_surface_t *s = plutovg_surface_create(w, h);
    uint8_t *a = malloc((size_t)w * (size_t)h), *b = malloc((size_t)w * (size_t)h);
    if (!s || !a || !b) abort();
    plutovg_canvas_t *on = plutovg_canvas_create(s);
    plutovg_matrix_t m;
    plutovg_canvas_get_matrix(c->c, &m);
    plutovg_canvas_set_matrix(on, &m);
    plutovg_canvas_set_line_width(on, plutovg_canvas_get_line_width(c->c));
    plutovg_canvas_set_line_cap(on, plutovg_canvas_get_line_cap(c->c));
    plutovg_canvas_set_line_join(on, plutovg_canvas_get_line_join(c->c));
    plutovg_canvas_set_rgba(on, 1, 1, 1, 1);
    lay_path(on, c->path);
    if (how & 1) plutovg_canvas_fill_preserve(on);
    if (how & 2) plutovg_canvas_stroke(on);
    plutovg_canvas_destroy(on);
    uint32_t *px = (uint32_t *)(void *)plutovg_surface_get_data(s);
    const int stride = plutovg_surface_get_stride(s) / 4, r = (int)lround(c->now.blur / 2 * 0.94);     /* boxes this wide spread as a bell of half the blur does */
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) a[y * w + x] = (uint8_t)(px[y * stride + x] >> 24);
    blur_rows(a, b, w, h, r);
    blur_rows(b, a, h, w, r);
    const plutovg_color_t v = colour_of(c, c->now.shadow);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const float k = (float)a[y * w + x] * v.a;
        px[y * stride + x] = (uint32_t)(k + 0.5f) << 24 | (uint32_t)(v.r * k + 0.5f) << 16 | (uint32_t)(v.g * k + 0.5f) << 8 | (uint32_t)(v.b * k + 0.5f);
    }
    plutovg_canvas_save(c->c);
    plutovg_canvas_reset_matrix(c->c);
    plutovg_matrix_t to;
    plutovg_matrix_init_translate(&to, (float)c->now.sx, (float)c->now.sy);
    plutovg_canvas_set_texture(c->c, s, PLUTOVG_TEXTURE_TYPE_PLAIN, 1, &to);
    plutovg_canvas_paint(c->c);
    plutovg_canvas_restore(c->c);
    plutovg_surface_destroy(s);
    free(a);
    free(b);
}

static void draw(CGContextRef c, int how) {     /* 1 fill, 2 stroke */
    if (c->path->n) {
        if (c->now.shadow >> 24) shadow_of(c, how);
        lay_path(c->c, c->path);
        if (how & 1) { const plutovg_color_t v = colour_of(c, c->now.fill); plutovg_canvas_set_color(c->c, &v); plutovg_canvas_fill_preserve(c->c); }
        if (how & 2) { const plutovg_color_t v = colour_of(c, c->now.stroke); plutovg_canvas_set_color(c->c, &v); plutovg_canvas_stroke_preserve(c->c); }
        plutovg_canvas_new_path(c->c);
    }
    c->path->n = 0;
}
void CGContextFillPath(CGContextRef c) { draw(c, 1); }
void CGContextStrokePath(CGContextRef c) { draw(c, 2); }
void CGContextDrawPath(CGContextRef c, CGPathDrawingMode m) { draw(c, m == kCGPathFill ? 1 : m == kCGPathStroke ? 2 : 3); }
void CGContextFillRect(CGContextRef c, CGRect r) { c->path->n = 0; add_rect(c->path, NULL, r); draw(c, 1); }
void CGContextStrokeRect(CGContextRef c, CGRect r) { c->path->n = 0; add_rect(c->path, NULL, r); draw(c, 2); }
void CGContextFillEllipseInRect(CGContextRef c, CGRect r) { c->path->n = 0; CGPathAddEllipseInRect(c->path, NULL, r); draw(c, 1); }
void CGContextStrokeEllipseInRect(CGContextRef c, CGRect r) { c->path->n = 0; CGPathAddEllipseInRect(c->path, NULL, r); draw(c, 2); }
void CGContextClip(CGContextRef c) { lay_path(c->c, c->path); plutovg_canvas_clip(c->c); c->path->n = 0; }
void CGContextClipToRect(CGContextRef c, CGRect r) { plutovg_canvas_clip_rect(c->c, (float)r.origin.x, (float)r.origin.y, (float)r.size.width, (float)r.size.height); }
void CGContextClearRect(CGContextRef c, CGRect r) {
    plutovg_canvas_save(c->c);
    plutovg_canvas_set_operator(c->c, PLUTOVG_OPERATOR_CLEAR);
    plutovg_canvas_set_rgba(c->c, 0, 0, 0, 1);
    plutovg_canvas_fill_rect(c->c, (float)r.origin.x, (float)r.origin.y, (float)r.size.width, (float)r.size.height);
    plutovg_canvas_restore(c->c);
}

static int stops_of(const struct cg_context *c, plutovg_gradient_stop_t to[16], const uint32_t *colours, const CGFloat *at, int n) {
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) to[i] = (plutovg_gradient_stop_t){ at ? (float)at[i] : n > 1 ? (float)i / (float)(n - 1) : 0, colour_of(c, colours[i]) };
    return n;
}
void cg_line_gradient(CGContextRef c, const uint32_t *colours, int n, CGPoint a, CGPoint b) {
    plutovg_gradient_stop_t s[16];
    n = stops_of(c, s, colours, NULL, n);
    plutovg_canvas_set_linear_gradient(c->c, (float)a.x, (float)a.y, (float)b.x, (float)b.y, PLUTOVG_SPREAD_METHOD_PAD, s, n, NULL);
    plutovg_canvas_paint(c->c);
}
void cg_round_gradient(CGContextRef c, const uint32_t *colours, const CGFloat *at, int n, CGPoint m, CGFloat r) {
    plutovg_gradient_stop_t s[16];
    n = stops_of(c, s, colours, at, n);
    plutovg_canvas_set_radial_gradient(c->c, (float)m.x, (float)m.y, (float)r, (float)m.x, (float)m.y, 0, PLUTOVG_SPREAD_METHOD_PAD, s, n, NULL);
    plutovg_canvas_paint(c->c);
}

void cg_picture(CGContextRef c, const uint32_t *px, int w, int h, CGRect r) {
    uint32_t *p = malloc((size_t)w * (size_t)h * 4);
    if (!p) return;
    for (int i = 0; i < w * h; i++) {
        const uint32_t v = px[i], a = v >> 24, x = (v & 255) * a / 255, g = (v >> 8 & 255) * a / 255, z = (v >> 16 & 255) * a / 255;
        p[i] = a << 24 | (c->bgra ? x : z) << 16 | g << 8 | (c->bgra ? z : x);
    }
    /* By halves as long as it is much larger than it will be: the filter looks at four pixels. */
    const double k = CGContextGetUserSpaceToDeviceSpaceTransform(c).a;
    while (w >= 2 && h >= 2 && w >= 2 * r.size.width * k && h >= 2 * r.size.height * k) {
        for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) {
            const uint32_t *q = p + (size_t)(2 * y) * (size_t)w + 2 * x;
            uint32_t o = 0;
            for (int s = 0; s < 32; s += 8) o |= (((q[0] >> s & 255) + (q[1] >> s & 255) + (q[w] >> s & 255) + (q[w + 1] >> s & 255) + 2) / 4) << s;
            p[y * (w / 2) + x] = o;
        }
        w /= 2;
        h /= 2;
    }
    plutovg_surface_t *s = plutovg_surface_create_for_data((unsigned char *)p, w, h, w * 4);
    plutovg_matrix_t m;
    plutovg_matrix_init(&m, (float)(r.size.width / w), 0, 0, (float)(r.size.height / h), (float)r.origin.x, (float)r.origin.y);
    plutovg_canvas_set_texture(c->c, s, PLUTOVG_TEXTURE_TYPE_PLAIN, 1, &m);
    plutovg_canvas_fill_rect(c->c, (float)r.origin.x, (float)r.origin.y, (float)r.size.width, (float)r.size.height);
    plutovg_canvas_set_rgba(c->c, 0, 0, 0, 1);
    plutovg_surface_destroy(s);
    free(p);
}

/* ---- letters ------------------------------------------------------------------------ */

struct cg_face { stbtt_fontinfo info; char *data; double em, cap; };
struct cg_font { cg_face *face; double size; };

static int be16(const uint8_t *p) { return (int16_t)(p[0] << 8 | p[1]); }

cg_face *cg_face_open(const char *path) {
    cg_face *f = calloc(1, sizeof *f);
    size_t n;
    if (!f || !(f->data = read_file(path, &n)) || !stbtt_InitFont(&f->info, (const unsigned char *)f->data, 0)) { if (f) free(f->data); free(f); return NULL; }
    const uint8_t *d = (const uint8_t *)f->data;
    f->em = stbtt_ScaleForMappingEmToPixels(&f->info, 1);
    f->cap = 0.73;
    const uint32_t os2 = stbtt__find_table((unsigned char *)f->data, 0, "OS/2");
    if (os2 && be16(d + os2) >= 2 && be16(d + os2 + 88) > 0) f->cap = be16(d + os2 + 88) * f->em;
    return f;
}

CTFontRef cg_font(cg_face *f, CGFloat size) {
    struct cg_font *o = malloc(sizeof *o);
    if (!o) abort();
    *o = (struct cg_font){ f, size };
    return o;
}
void cg_font_release(CTFontRef f) { free(f); }
CGFloat CTFontGetCapHeight(CTFontRef f) { return f->face ? f->face->cap * f->size : f->size * 0.73; }

CGPathRef cg_outline(const char *s, CTFontRef font, CGFloat *width) {
    cg_path *all = CGPathCreateMutable();
    *width = 0;
    if (!font->face) return all;
    const stbtt_fontinfo *f = &font->face->info;
    const double k = font->face->em * font->size;
    double x = 0;
    int before = 0;
    for (uint32_t c; (c = str_letter(&s)); ) {
        const int g = stbtt_FindGlyphIndex(f, (int)c);
        int advance = 0, side = 0;
        if (before) x += stbtt_GetGlyphKernAdvance(f, before, g) * k;
        stbtt_GetGlyphHMetrics(f, g, &advance, &side);
        stbtt_vertex *v = NULL;
        const int n = g ? stbtt_GetGlyphShape(f, g, &v) : 0;
        const CGAffineTransform t = { k, 0, 0, -k, x, 0 };
        for (int i = 0; i < n; i++) {
            if (v[i].type == STBTT_vmove) { if (i) CGPathCloseSubpath(all); CGPathMoveToPoint(all, &t, v[i].x, v[i].y); }
            else if (v[i].type == STBTT_vline) CGPathAddLineToPoint(all, &t, v[i].x, v[i].y);
            else if (v[i].type == STBTT_vcurve) CGPathAddQuadCurveToPoint(all, &t, v[i].cx, v[i].cy, v[i].x, v[i].y);
            else CGPathAddCurveToPoint(all, &t, v[i].cx, v[i].cy, v[i].cx1, v[i].cy1, v[i].x, v[i].y);
        }
        if (n) CGPathCloseSubpath(all);
        stbtt_FreeShape(f, v);
        x += advance * k;
        before = g;
    }
    *width = x;
    return all;
}

/* ---- picture files --------------------------------------------------------------------- */

uint32_t *cg_read_picture(const char *path, int *w, int *h) {
    size_t n;
    char *d = read_file(path, &n);
    plutovg_surface_t *s = d ? plutovg_surface_load_from_image_data(d, (int)n) : NULL;
    free(d);
    if (!s) return NULL;
    *w = plutovg_surface_get_width(s);
    *h = plutovg_surface_get_height(s);
    const uint32_t *from = (const uint32_t *)(const void *)plutovg_surface_get_data(s);
    const int stride = plutovg_surface_get_stride(s) / 4;
    uint32_t *px = *w > 0 && *h > 0 && *w <= 8192 && *h <= 8192 ? malloc((size_t)*w * (size_t)*h * 4) : NULL;
    for (int y = 0; px && y < *h; y++) for (int x = 0; x < *w; x++) {
        const uint32_t v = from[y * stride + x];
        px[y * *w + x] = (v & 0xFF00FF00) | (v >> 16 & 255) | (v & 255) << 16;
    }
    plutovg_surface_destroy(s);
    return px;
}

int cg_write_png(const char *path, const uint32_t *px, int w, int h) {
    plutovg_surface_t *s = plutovg_surface_create(w, h);
    if (!s) return -1;
    uint32_t *to = (uint32_t *)(void *)plutovg_surface_get_data(s);
    const int stride = plutovg_surface_get_stride(s) / 4;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint32_t v = px[y * w + x], a = v >> 24;
        to[y * stride + x] = a << 24 | ((v & 255) * a + 127) / 255 << 16 | ((v >> 8 & 255) * a + 127) / 255 << 8 | ((v >> 16 & 255) * a + 127) / 255;
    }
    const int ok = plutovg_surface_write_to_png(s, path);
    plutovg_surface_destroy(s);
    return ok ? 0 : -1;
}
