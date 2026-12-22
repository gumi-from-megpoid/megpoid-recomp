/* See render.h. A frame is kept as a list of draws and their vertices until the display wants it.
 *
 * - It is drawn at the size it is shown, so nothing is scaled afterwards.
 * - Where the display is faster than the game, each draw is matched with its like in the frame
 *   before, and the GPU moves the vertices between the two.
 * - The targets with several samples a pixel live in the GPU's tile memory alone.
 *
 * Nothing drawn goes back to the PSP's memory: the game never reads it nor draws with it as a
 * texture. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "render.h"
#include "art.h"
#include "settings.h"
#include "tex_row.h"

#include <psprecomp/mem.h>
#include <psprecomp/mem_fast.h>
#include <psprecomp/render.h>

#include <pthread.h>
#include <stdatomic.h>

#define W 480
#define H 272
#define GAME_HZ (60.0 / 1.001)
#define TARGETS 8
#define TEX_SLOTS 4096
#define TEX_LIVE 2048
#define TEX_SIDE 1024
#define MOST_DRAWS 20000     /* of a picture the game keeps drawing on without clearing it */
#define QUEUE 4              /* frames waiting for their time */
#define ART_WAIT_NS 12000000ll

static NSString *const SHADER = @""
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct vertex_in { packed_float4 pos; packed_float4 piece; packed_float2 uv; packed_uchar4 colour; };\n"
"struct moved { float t; int pos, uv; };\n"
"struct state { packed_float3 env; int func; packed_float3 sfix; int talpha; float2 uvscale; int twice, afunc, aref, amask; float edge; int pad; };\n"
"struct varying { float4 pos [[position]]; float4 colour; float2 uv; float4 piece [[flat]]; };\n"
"constant bool TEXTURED [[function_constant(0)]];\n"
"constant bool SMOOTH [[function_constant(1)]];\n"
"constant bool PIECE [[function_constant(2)]];\n"
"vertex varying game_vertex(uint i [[vertex_id]], constant vertex_in *now [[buffer(0)]], constant vertex_in *was [[buffer(1)]], constant moved &m [[buffer(2)]]) {\n"
"    vertex_in v = now[i];\n"
"    float4 p = v.pos; float2 uv = v.uv;\n"
"    if (m.pos) p = mix(float4(was[i].pos), p, m.t);\n"
"    if (m.uv) uv = mix(float2(was[i].uv), uv, m.t);\n"
"    varying o;\n"
/*   Pixels (times w) to clip space; depth 0..65535 to 0..1. */
"    o.pos = float4(p.x / 240.0 - p.w, p.w - p.y / 136.0, p.z / 65535.0, p.w);\n"
"    o.colour = float4(uchar4(v.colour)) / 255.0;\n"
"    o.uv = uv;\n"
"    o.piece = v.piece;\n"
"    return o;\n"
"}\n"
/* The game draws its flat pictures with a pixel to a pixel, unfiltered. Drawn larger that way they
 * are blocks, and filtered they are a blur, so `smooth_piece` enlarges those that art.h has nothing
 * better for along their edges, in the manner of AMD's FSR 1: the twelve texels around a point are
 * weighed by a kernel turned to the direction of the edge there and stretched along it, and the
 * result is kept between the nearest four, so nothing rings. It takes no texel from outside the
 * piece of the sheet that is drawn, as the next piece starts right beside it. */
"static float4 texel(texture2d<float> t, float4 piece, float2 at) {\n"
"    float4 c = t.read(uint2(clamp(at, piece.xy, piece.zw)));\n"
"    return float4(c.rgb * c.a, c.a);\n"
"}\n"
"static float light(float4 c) { return dot(c, float4(0.5, 1.0, 0.25, 1.0)); }\n"
"static void feel(thread float2 &dir, thread float &len, float w, float up, float left, float mid, float right, float down) {\n"
"    float2 d = float2(right - left, down - up);\n"
"    float2 most = max(abs(float2(right, down) - mid), abs(mid - float2(left, up)));\n"
"    float2 f = clamp(abs(d) / max(most, 1e-5), 0.0, 1.0);\n"
"    dir += d * w;\n"
"    len += dot(f * f, float2(w));\n"
"}\n"
"static void weigh(thread float4 &sum, thread float &all, float2 off, float2 dir, float2 len, float lob, float clip, float4 c) {\n"
"    float2 v = float2(dot(off, dir), dot(off, float2(-dir.y, dir.x))) * len;\n"
"    float d2 = min(dot(v, v), clip);\n"
"    float a = 0.4 * d2 - 1.0, b = lob * d2 - 1.0;\n"
"    float w = (1.5625 * a * a - 0.5625) * b * b;\n"
"    sum += c * w;\n"
"    all += w;\n"
"}\n"
"static float4 smooth_piece(texture2d<float> t, float4 q, float2 uv) {\n"
"    float2 at = floor(uv - 0.5) + 0.5, p = uv - at;\n"
"    float4 b = texel(t, q, at + float2(0, -1)), c = texel(t, q, at + float2(1, -1));\n"
"    float4 e = texel(t, q, at + float2(-1, 0)), f = texel(t, q, at), g = texel(t, q, at + float2(1, 0)), h = texel(t, q, at + float2(2, 0));\n"
"    float4 i = texel(t, q, at + float2(-1, 1)), j = texel(t, q, at + float2(0, 1)), k = texel(t, q, at + float2(1, 1)), l = texel(t, q, at + float2(2, 1));\n"
"    float4 n = texel(t, q, at + float2(0, 2)), o = texel(t, q, at + float2(1, 2));\n"
"    float B = light(b), C = light(c), E = light(e), F = light(f), G = light(g), H = light(h);\n"
"    float I = light(i), J = light(j), K = light(k), L = light(l), N = light(n), O = light(o);\n"
"    float2 dir = 0.0;\n"
"    float len = 0.0;\n"
"    feel(dir, len, (1.0 - p.x) * (1.0 - p.y), B, E, F, G, J);\n"
"    feel(dir, len, p.x * (1.0 - p.y), C, F, G, H, K);\n"
"    feel(dir, len, (1.0 - p.x) * p.y, F, I, J, K, N);\n"
"    feel(dir, len, p.x * p.y, G, J, K, L, O);\n"
"    float size = dot(dir, dir);\n"
"    dir = size < 1.0 / 32768.0 ? float2(1.0, 0.0) : dir / sqrt(size);\n"
"    len = len * 0.5;\n"
"    len *= len;\n"
"    float stretch = 1.0 / max(abs(dir.x), abs(dir.y));\n"
"    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
"    float lob = 0.5 - 0.29 * len, clip = 1.0 / lob;\n"
"    float4 sum = 0.0;\n"
"    float all = 0.0;\n"
"    weigh(sum, all, float2(0, -1) - p, dir, len2, lob, clip, b);\n"
"    weigh(sum, all, float2(1, -1) - p, dir, len2, lob, clip, c);\n"
"    weigh(sum, all, float2(-1, 0) - p, dir, len2, lob, clip, e);\n"
"    weigh(sum, all, -p, dir, len2, lob, clip, f);\n"
"    weigh(sum, all, float2(1, 0) - p, dir, len2, lob, clip, g);\n"
"    weigh(sum, all, float2(2, 0) - p, dir, len2, lob, clip, h);\n"
"    weigh(sum, all, float2(-1, 1) - p, dir, len2, lob, clip, i);\n"
"    weigh(sum, all, float2(0, 1) - p, dir, len2, lob, clip, j);\n"
"    weigh(sum, all, float2(1, 1) - p, dir, len2, lob, clip, k);\n"
"    weigh(sum, all, float2(2, 1) - p, dir, len2, lob, clip, l);\n"
"    weigh(sum, all, float2(0, 2) - p, dir, len2, lob, clip, n);\n"
"    weigh(sum, all, float2(1, 2) - p, dir, len2, lob, clip, o);\n"
"    float4 r = clamp(sum / all, min(min(f, g), min(j, k)), max(max(f, g), max(j, k)));\n"
"    return float4(r.a > 0.0 ? r.rgb / r.a : float3(0.0), r.a);\n"
"}\n"
/* The texture functions and alpha test are those of tex_combine and alpha_pass in psprecomp's render.c. */
"fragment float4 game_fragment(varying v [[stage_in]], constant state &s [[buffer(0)]], texture2d<float> tex [[texture(0), function_constant(TEXTURED)]], sampler smp [[sampler(0), function_constant(TEXTURED)]]) {\n"
"    float4 c = v.colour;\n"
"    if (TEXTURED) {\n"
"        float2 uv = v.uv;\n"
"        float4 t;\n"
"        if (PIECE) {\n"
/*           A larger picture is kept to the piece as well: its own filter must not reach the next. */
"            float2 dx = dfdx(uv) * s.uvscale, dy = dfdy(uv) * s.uvscale;\n"
"            uv = clamp(uv, v.piece.xy - 0.5 + s.edge, v.piece.zw + 0.5 - s.edge);\n"
"            t = tex.sample(smp, uv * s.uvscale, gradient2d(dx, dy));\n"
"        } else t = tex.sample(smp, uv * s.uvscale);\n"
"        if (SMOOTH) {\n"
"            float2 step = fwidth(v.uv);\n"
"            if (max(step.x, step.y) < 0.9) t = smooth_piece(tex, v.piece, v.uv);\n"
"        }\n"
"        float a = s.talpha ? t.a * c.a : c.a;\n"
"        float3 rgb;\n"
"        if (s.func == 0) rgb = t.rgb * c.rgb;\n"
"        else if (s.func == 1) rgb = s.talpha ? mix(c.rgb, t.rgb, t.a) : t.rgb;\n"
"        else if (s.func == 2) rgb = mix(c.rgb, float3(s.env), t.rgb);\n"
"        else if (s.func == 3) rgb = t.rgb;\n"
"        else rgb = t.rgb + c.rgb;\n"
"        if (s.func == 1) a = c.a;\n"
"        else if (s.func == 3) a = s.talpha ? t.a : c.a;\n"
"        if (s.twice) rgb *= 2.0;\n"
"        c = float4(clamp(rgb, 0.0, 1.0), a);\n"
"    }\n"
"    if (s.afunc >= 0) {\n"
"        int a = int(c.a * 255.0 + 0.5) & s.amask, r = s.aref & s.amask;\n"
"        bool ok = s.afunc == 1;\n"
"        if (s.afunc == 2) ok = a == r;\n"
"        else if (s.afunc == 3) ok = a != r;\n"
"        else if (s.afunc == 4) ok = a < r;\n"
"        else if (s.afunc == 5) ok = a <= r;\n"
"        else if (s.afunc == 6) ok = a > r;\n"
"        else if (s.afunc == 7) ok = a >= r;\n"
"        if (!ok) discard_fragment();\n"
"    }\n"
"    return float4(c.rgb * float3(s.sfix), c.a);\n"
"}\n"
/* A picture on the window: rect is its left, top, right and bottom in clip space. */
"struct flat { float4 pos [[position]]; float2 uv; };\n"
"vertex flat flat_vertex(uint i [[vertex_id]], constant float4 &rect [[buffer(0)]]) {\n"
"    float2 c = float2(i & 1, i >> 1);\n"
"    return { float4(mix(rect.x, rect.z, c.x), mix(rect.y, rect.w, c.y), 0, 1), c };\n"
"}\n"
"fragment float4 flat_fragment(flat v [[stage_in]], texture2d<float> t [[texture(0)]]) {\n"
"    constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"    return t.sample(s, v.uv);\n"
"}\n"
"fragment float4 solid_fragment(flat v [[stage_in]], texture2d<float> t [[texture(0)]]) {\n"
"    constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"    return float4(t.sample(s, v.uv).rgb, 1);\n"
"}\n";

typedef struct { float pos[4], piece[4], uv[2]; uint32_t rgba; } vertex;
typedef struct { float t; int pos, uv; } moved;
typedef struct { float env[3]; int func; float sfix[3]; int talpha; float uvscale[2]; int twice, afunc, aref, amask; float edge; int pad; } state;

/* A texture as the game knows it: what is drawn with can be exchanged for something better at any
 * time, also in frames recorded already. */
@interface Artwork : NSObject
@property (atomic) id<MTLTexture> texture;
@property (atomic) int larger;       /* drawn for us: how many times the game's size, or 0 */
@property (atomic) unsigned version;
@end
@implementation Artwork
@end

typedef struct {
    CFTypeRef picture;           /* Artwork, or NULL */
    uint64_t key;                /* what it is, to find it in the frame before */
    uint32_t blend, blend_colour;/* packed: see blend_key */
    int first, count;            /* vertices */
    int was;                     /* first of the same draw's in the frame before, or -1 */
    state s;
    int16_t scissor[4];
    uint8_t cull, depth, through, piece, smooth, nearest_min, nearest_mag, clamp_u, clamp_v, was_uv;
} draw;

typedef struct frame {
    atomic_int refs;
    draw *draws;
    int count, room;
    vertex *v;
    int vertices, vertex_room;
    CFTypeRef buffer;            /* MTLBuffer that `v` is in */
    struct frame *from;          /* the frame `was` is about */
    double start, length;        /* when it is shown, and how long the way to it takes */
} frame;

typedef struct { int used, shown; uint32_t addr; frame *f; uint64_t last_used; } target;

typedef struct {
    int used;
    uint32_t addr;
    int w, h, fmt, bw, swizzle, mips;
    uint64_t clut_hash, data_hash, checked_frame;
    unsigned art;
    CFTypeRef picture;
} texture;

static id<MTLDevice> g_device;
static id<MTLCommandQueue> g_queue;
static id<MTLLibrary> g_library;
static CAMetalLayer *g_layer;
static char g_device_name[128];

static uint32_t g_target_addr;
static target g_targets[TARGETS];
static texture g_textures[TEX_SLOTS];
static int g_live;
static uint64_t g_frame = 1, g_tick;
static uint32_t g_decode[TEX_SIDE * TEX_SIDE];
static dispatch_queue_t g_art_queue;
static dispatch_group_t g_art_urgent;

/* g_lock covers the queue of frames, the overlays and the size. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static frame *g_next[QUEUE];
static int g_waiting;
static double g_last_start, g_last_publish;
static id<MTLTexture> g_overlay[OVERLAYS];
static int g_overlay_at[OVERLAYS][4];
static int g_w, g_h, g_hidden;
static atomic_uint g_drawn, g_made;
static float g_drawn_rate, g_made_rate;

const char *render_device(void) { return g_device_name; }

/* ---- frames --------------------------------------------------------------- */

static void frame_keep(frame *f) { if (f) atomic_fetch_add(&f->refs, 1); }

static void frame_drop(frame *f) {
    while (f && atomic_fetch_sub(&f->refs, 1) == 1) {
        frame *from = f->from;
        for (int i = 0; i < f->count; i++) if (f->draws[i].picture) CFRelease(f->draws[i].picture);
        if (f->buffer) CFRelease(f->buffer);
        free(f->draws);
        free(f);
        f = from;
    }
}

static frame *frame_new(void) {
    frame *f = calloc(1, sizeof *f);
    if (!f) abort();
    atomic_store(&f->refs, 1);
    return f;
}

static vertex *add_vertices(frame *f, int n) {
    if (f->vertices + n > f->vertex_room) {
        const int room = (f->vertices + n) * 2 > 32768 ? (f->vertices + n) * 2 : 32768;
        id<MTLBuffer> b = [g_device newBufferWithLength:(NSUInteger)room * sizeof(vertex) options:MTLResourceStorageModeShared];
        if (!b) return NULL;
        if (f->vertices) memcpy(b.contents, f->v, (size_t)f->vertices * sizeof(vertex));
        if (f->buffer) CFRelease(f->buffer);
        f->v = b.contents;
        f->buffer = CFBridgingRetain(b);
        f->vertex_room = room;
    }
    vertex *v = f->v + f->vertices;
    f->vertices += n;
    return v;
}

static draw *add_draw(frame *f) {
    if (f->count == f->room) {
        const int room = f->room ? f->room * 2 : 1024;
        draw *more = realloc(f->draws, (size_t)room * sizeof *more);
        if (!more) return NULL;
        f->draws = more;
        f->room = room;
    }
    return &f->draws[f->count++];
}

/* A frame that has been shown stays as it is: more drawing on it goes on a copy. */
static frame *frame_copy(const frame *f) {
    frame *n = frame_new();
    vertex *v = add_vertices(n, f->vertices);
    if (!v) return n;
    memcpy(v, f->v, (size_t)f->vertices * sizeof *v);
    n->draws = malloc((size_t)(f->count + 256) * sizeof *n->draws);
    if (!n->draws) abort();
    n->room = f->count + 256;
    n->count = f->count;
    memcpy(n->draws, f->draws, (size_t)f->count * sizeof *n->draws);
    for (int i = 0; i < n->count; i++) if (n->draws[i].picture) CFRetain(n->draws[i].picture);
    return n;
}

static uint32_t vram_offset(uint32_t addr) { return addr & (PSP_VRAM_SIZE - 1); }

static target *find_target(uint32_t addr) {
    for (int i = 0; i < TARGETS; i++)
        if (g_targets[i].used && g_targets[i].addr == vram_offset(addr)) return &g_targets[i];
    return NULL;
}

static target *get_target(uint32_t addr) {
    target *t = find_target(addr);
    if (!t) {
        t = &g_targets[0];
        for (int i = 0; i < TARGETS; i++) {
            if (!g_targets[i].used) { t = &g_targets[i]; break; }
            if (g_targets[i].last_used < t->last_used) t = &g_targets[i];
        }
        frame_drop(t->f);
        *t = (target){ .used = 1, .addr = vram_offset(addr), .f = frame_new() };
    }
    t->last_used = ++g_tick;
    return t;
}

/* ---- textures ------------------------------------------------------------- */

static uint64_t hash_bytes(const uint8_t *p, size_t n) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    for (; n >= 8; p += 8, n -= 8) {
        uint64_t w;
        memcpy(&w, p, 8);
        h = (h ^ w) * 0xD6E8FEB86659FD93ull;
        h ^= h >> 32;
    }
    for (; n; p++, n--) h = (h ^ *p) * 0x100000001B3ull;
    return h;
}

static int is_indexed(int fmt) { return fmt >= PSP_TPSM_T4 && fmt <= PSP_TPSM_T32; }

static uint32_t texture_bytes(const psp_draw_state *st) {
    static const int BITS[11] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };
    const int fmt = st->tex_fmt >= 0 && st->tex_fmt <= 10 ? st->tex_fmt : 3;
    const int width = fmt >= PSP_TPSM_DXT1 || st->tex_bw < st->tex_w ? st->tex_w : st->tex_bw;
    return (uint32_t)((size_t)width * (size_t)st->tex_h * (size_t)BITS[fmt] / 8u);
}

static id<MTLTexture> new_texture(const uint32_t *px, int w, int h, int mips) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                 width:(NSUInteger)w height:(NSUInteger)h mipmapped:mips != 0];
    d.usage = MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [g_device newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)w * 4];
    if (t.mipmapLevelCount > 1) {
        id<MTLCommandBuffer> c = [g_queue commandBuffer];
        id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
        [b generateMipmapsForTexture:t];
        [b endEncoding];
        [c commit];
    }
    return t;
}

/* The colours that are transparent have none of their own, and would show at a smoothed edge. */
static void spread_colour(uint32_t *px, int w, int h) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (px[y * w + x] >> 24) continue;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int j = y - 1; j <= y + 1; j++)
                for (int i = x - 1; i <= x + 1; i++) {
                    if (i < 0 || j < 0 || i >= w || j >= h) continue;
                    const uint32_t p = px[j * w + i];
                    if (p >> 24) { r += p & 255; g += p >> 8 & 255; b += p >> 16 & 255; n++; }
                }
            if (n) px[y * w + x] = r / n | g / n << 8 | b / n << 16;
        }
}

static void decode(texture *e, const psp_draw_state *st) {
    const int w = st->tex_w, h = st->tex_h;
    if (w > TEX_SIDE || h > TEX_SIDE) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g_decode[y * w + x] = psp_tex_fetch(st, x, y);

    uint32_t colours[256];
    const int indexed = st->clut && (st->tex_fmt == PSP_TPSM_T4 || st->tex_fmt == PSP_TPSM_T8);
    if (indexed) {
        for (int i = 0; i < 256; i++) {
            const uint32_t at = ((uint32_t)i >> st->clut_shift & (uint32_t)st->clut_mask) | (uint32_t)st->clut_start << 4;
            uint32_t c = 0;
            if (st->clut_fmt == 3) memcpy(&c, st->clut + (at & 255) * 4, 4);
            else memcpy(&c, st->clut + (at & 511) * 2, 2);
            colours[i] = psp_color_expand(c, st->clut_fmt);
        }
    }
    const art_source source = { st->tex_addr, texture_bytes(st), g_decode, w, h, indexed ? colours : NULL };
    art_job *job = art_find(&source);

    /* The old picture may be part of a frame that is being drawn, so it is left alone. */
    Artwork *p = [Artwork new];
    if (!st->through) spread_colour(g_decode, w, h);
    p.texture = new_texture(g_decode, w, h, e->mips);
    if (e->picture) CFRelease(e->picture);
    e->picture = CFBridgingRetain(p);
    if (!job) return;
    void (^make)(void) = ^{
        int bw = 0, bh = 0;
        uint32_t *px = art_make(job, &bw, &bh);
        if (!px) return;
        id<MTLTexture> better = new_texture(px, bw, bh, 1);
        free(px);
        p.larger = bw / w > 0 ? bw / w : 1;
        p.texture = better;
    };
    if (art_urgent(job)) dispatch_group_async(g_art_urgent, g_art_queue, make);
    else dispatch_async(g_art_queue, make);
}

static void forget_textures(void) {
    for (int i = 0; i < TEX_SLOTS; i++) if (g_textures[i].used && g_textures[i].picture) CFRelease(g_textures[i].picture);
    memset(g_textures, 0, sizeof g_textures);
    g_live = 0;
}

static texture *get_texture(const psp_draw_state *st) {
    /* What the colours are read through is part of what the texture is. */
    uint64_t clut = 0;
    if (is_indexed(st->tex_fmt) && st->clut) {
        const int modes[4] = { st->clut_fmt, st->clut_shift, st->clut_mask, st->clut_start };
        clut = hash_bytes(st->clut, 1024) ^ hash_bytes((const uint8_t *)modes, sizeof modes);
    }
    const int mips = !st->through;
    if (g_live >= TEX_LIVE) forget_textures();
    const uint32_t slot = (st->tex_addr * 2654435761u) ^ (uint32_t)clut ^ ((uint32_t)st->tex_w << 3) ^
                          ((uint32_t)st->tex_h << 13) ^ ((uint32_t)st->tex_fmt << 23) ^ (uint32_t)mips;
    texture *e = NULL;
    for (uint32_t probe = 0; probe < TEX_SLOTS; probe++) {
        texture *c = &g_textures[(slot + probe) % TEX_SLOTS];
        if (!c->used || (c->addr == st->tex_addr && c->w == st->tex_w && c->h == st->tex_h && c->fmt == st->tex_fmt &&
                         c->bw == st->tex_bw && c->swizzle == st->tex_swizzle && c->clut_hash == clut && c->mips == mips)) { e = c; break; }
    }
    if (!e) return NULL;
    if (!e->used) {
        *e = (texture){ .used = 1, .addr = st->tex_addr, .w = st->tex_w, .h = st->tex_h, .fmt = st->tex_fmt, .bw = st->tex_bw,
                        .swizzle = st->tex_swizzle, .mips = mips, .clut_hash = clut };
        g_live++;
    }
    /* Its bytes are looked at once a frame: the game changes textures between frames, not in them. */
    if (e->checked_frame != g_frame) {
        const uint32_t bytes = texture_bytes(st);
        const uint8_t *p = psp_mem_ptr(st->tex_addr, bytes);
        const uint64_t h = p ? hash_bytes(p, bytes) : 0;
        const unsigned art = art_generation();
        if (!e->checked_frame || h != e->data_hash || art != e->art) {
            e->data_hash = h;
            e->art = art;
            decode(e, st);
        }
        e->checked_frame = g_frame;
    }
    return e->picture ? e : NULL;
}

/* ---- recording: on the GE's thread --------------------------------------- */

static void rgb_of(uint32_t c, float out[3]) { for (int i = 0; i < 3; i++) out[i] = (float)(c >> (8 * i) & 255) / 255.0f; }

/* The first and last texel, by their middles, of what `n` corners of one flat piece show. */
static void set_piece(vertex *q, int n) {
    float lo_u = q[0].uv[0], hi_u = lo_u, lo_v = q[0].uv[1], hi_v = lo_v;
    for (int i = 1; i < n; i++) {
        lo_u = fminf(lo_u, q[i].uv[0]);
        hi_u = fmaxf(hi_u, q[i].uv[0]);
        lo_v = fminf(lo_v, q[i].uv[1]);
        hi_v = fmaxf(hi_v, q[i].uv[1]);
    }
    const float left = floorf(lo_u + 0.01f) + 0.5f, top = floorf(lo_v + 0.01f) + 0.5f;
    const float right = fmaxf(left, ceilf(hi_u - 0.01f) - 0.5f), bottom = fmaxf(top, ceilf(hi_v - 0.01f) - 0.5f);
    for (int i = 0; i < n; i++) {
        q[i].piece[0] = left;
        q[i].piece[1] = top;
        q[i].piece[2] = right;
        q[i].piece[3] = bottom;
    }
}

static vertex to_vertex(const psp_vertex *v) {
    return (vertex){ .pos = { v->px, v->py, v->pz, v->pw }, .uv = { v->u, v->v }, .rgba = v->rgba };
}

/* A line of the PSP's is a pixel thick, whatever size it is drawn at. */
static void thick_line(vertex *q, const psp_vertex *a, const psp_vertex *b) {
    const float aw = a->pw > 0 ? a->pw : 1, bw = b->pw > 0 ? b->pw : 1;
    const float ax = a->px / aw, ay = a->py / aw, bx = b->px / bw, by = b->py / bw;
    const float dx = bx - ax, dy = by - ay, len = sqrtf(dx * dx + dy * dy);
    const float nx = len > 0 ? -dy / len / 2 : 0.5f, ny = len > 0 ? dx / len / 2 : 0;
    const vertex va = to_vertex(a), vb = to_vertex(b);
    vertex c[4] = { va, va, vb, vb };
    const float x[4] = { ax + nx, ax - nx, bx + nx, bx - nx }, y[4] = { ay + ny, ay - ny, by + ny, by - ny };
    for (int i = 0; i < 4; i++) {
        const float w = i < 2 ? aw : bw;
        c[i].pos[0] = (x[i] + 0.5f) * w;
        c[i].pos[1] = (y[i] + 0.5f) * w;
        c[i].pos[3] = w;
    }
    q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
    q[3] = c[2]; q[4] = c[1]; q[5] = c[3];
}

/* Whether a clear leaves nothing of the picture: the SDK does it in strips. */
static int clears_all(int prim, const psp_vertex *v, int count, const psp_draw_state *st) {
    if (!st->clear || !st->clear_color || prim != PSP_PRIM_SPRITES) return 0;
    if (st->sc_x0 > 0 || st->sc_y0 > 0 || st->sc_x1 < W - 1 || st->sc_y1 < H - 1) return 0;
    float area = 0;
    for (int i = 0; i + 1 < count; i += 2) {
        const float x0 = fmaxf(0, fminf(v[i].px, v[i + 1].px)), x1 = fminf(W, fmaxf(v[i].px, v[i + 1].px));
        const float y0 = fmaxf(0, fminf(v[i].py, v[i + 1].py)), y1 = fminf(H, fmaxf(v[i].py, v[i + 1].py));
        if (x1 > x0 && y1 > y0) area += (x1 - x0) * (y1 - y0);
    }
    return area >= (float)(W * H) - 1;
}

/* Blending, colour mask and nothing else, as the key of a pipeline: 0 is no blending at all. */
static uint32_t blend_key(const psp_draw_state *st, float fix[3], uint32_t *constant) {
    fix[0] = fix[1] = fix[2] = 1;
    *constant = 0xFFFFFF;
    const uint32_t mask = !st->clear ? 3u : (st->clear_color ? 1u : 0u) | (st->clear_alpha ? 2u : 0u);
    if (!st->blend || st->clear) return mask;
    uint32_t src = (uint32_t)(st->blend_src < 10 ? st->blend_src : 10), dst = (uint32_t)(st->blend_dst < 10 ? st->blend_dst : 10);
    int fixed = 0;   /* the shader's output is multiplied by a fixed factor */
    if (src == 10) { rgb_of(st->blend_sfix, fix); fixed = (st->blend_sfix & 0xFFFFFF) != 0xFFFFFF; }
    if (dst == 10) *constant = st->blend_dfix & 0xFFFFFF;
    /* A destination factor made of the source's colour must see that colour before the factor. */
    if (fixed && dst < 2) {
        *constant = st->blend_sfix & 0xFFFFFF;
        src = 11;
        fix[0] = fix[1] = fix[2] = 1;
    }
    return mask | 4u | src << 4 | dst << 8 | (uint32_t)(st->blend_op < 6 ? st->blend_op : 0) << 12;
}

static void metal_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *given) {
    if (count <= 0 || prim < 0 || prim > 6 || given->sc_x1 < given->sc_x0 || given->sc_y1 < given->sc_y0) return;
    @autoreleasepool {
        const psp_draw_state fixed = tex_row_fixed(given), *st = &fixed;
        target *t = get_target(g_target_addr);
        if (clears_all(prim, v, count, st) || t->f->count > MOST_DRAWS) {
            frame_drop(t->f);
            t->f = frame_new();
            t->shown = 0;
        } else if (t->shown) {
            frame *copy = frame_copy(t->f);
            frame_drop(t->f);
            t->f = copy;
            t->shown = 0;
        }
        frame *f = t->f;

        texture *tex = st->tex_enable && !st->clear && st->tex_w > 0 && st->tex_h > 0 ? get_texture(st) : NULL;
        /* The last corner gives a flat triangle its colour. */
        const int first = f->vertices, flat = !st->gouraud;
        int n = 0;
        vertex *q = NULL;
        switch (prim) {
        case PSP_PRIM_POINTS:
            if (!(q = add_vertices(f, count * 6))) return;
            for (int i = 0; i < count; i++, n += 6) {
                psp_vertex a = v[i], b = v[i];
                a.px -= 0.5f * a.pw;
                b.px += 0.5f * b.pw;
                thick_line(q + n, &a, &b);
            }
            break;
        case PSP_PRIM_LINES:
        case PSP_PRIM_LINE_STRIP: {
            const int step = prim == PSP_PRIM_LINES ? 2 : 1;
            if (count < 2 || !(q = add_vertices(f, count * 6))) return;
            for (int i = 0; i + 1 < count; i += step, n += 6) thick_line(q + n, &v[i], &v[i + 1]);
            break;
        }
        case PSP_PRIM_SPRITES:
            /* Two corners become a quad, all of it the second corner's colour and depth. */
            if (!(q = add_vertices(f, count * 3))) return;
            for (int i = 0; i + 1 < count; i += 2, n += 6) {
                const vertex a = to_vertex(&v[i]), b = to_vertex(&v[i + 1]);
                vertex tl = b, tr = b, bl = b;
                tl.pos[0] = a.pos[0]; tl.pos[1] = a.pos[1]; tl.uv[0] = a.uv[0]; tl.uv[1] = a.uv[1];
                tr.pos[1] = a.pos[1]; tr.uv[1] = a.uv[1];
                bl.pos[0] = a.pos[0]; bl.uv[0] = a.uv[0];
                q[n] = tl; q[n + 1] = tr; q[n + 2] = bl;
                q[n + 3] = tr; q[n + 4] = b; q[n + 5] = bl;
                set_piece(q + n, 6);
            }
            break;
        default:
            if (count < 3 || !(q = add_vertices(f, count * 3))) return;
            for (int i = 0; i + 2 < count; i += prim == PSP_PRIM_TRIANGLES ? 3 : 1, n += 3) {
                const int odd = prim == PSP_PRIM_TRIANGLE_STRIP && (i & 1), fan = prim == PSP_PRIM_TRIANGLE_FAN;
                const int a = fan ? 0 : i + odd, b = fan ? i + 1 : i + 1 - odd;
                q[n] = to_vertex(&v[a]);
                q[n + 1] = to_vertex(&v[b]);
                q[n + 2] = to_vertex(&v[i + 2]);
                if (flat) q[n].rgba = q[n + 1].rgba = q[n + 2].rgba;
            }
        }
        f->vertices = first + n;
        if (!n) return;

        /* A fan of four is a flat piece too: all the menus are made of them. One that repeats its
         * texture has no edges to keep to, and is drawn as the game asks. */
        const int fan = prim == PSP_PRIM_TRIANGLE_FAN && count == 4;
        if (fan) set_piece(q, n);
        int piece = tex && (fan || prim == PSP_PRIM_SPRITES);
        for (int i = 0; piece && i < n; i++)
            piece = q[i].piece[0] >= 0 && q[i].piece[1] >= 0 && q[i].piece[2] <= (float)st->tex_w && q[i].piece[3] <= (float)st->tex_h;

        draw *d = add_draw(f);
        if (!d) return;
        *d = (draw){ .first = first, .count = n, .was = -1, .cull = prim < 3 || prim == PSP_PRIM_SPRITES ? PSP_CULL_NONE : (uint8_t)st->cull,
                     .through = (uint8_t)(st->through || st->clear), .piece = (uint8_t)piece,
                     .smooth = (uint8_t)(piece && !st->tex_mag_linear),
                     .scissor = { (int16_t)st->sc_x0, (int16_t)st->sc_y0, (int16_t)(st->sc_x1 + 1), (int16_t)(st->sc_y1 + 1) } };
        d->blend = blend_key(st, d->s.sfix, &d->blend_colour);
        /* Bits 0 to 2 the comparison, bit 3 whether depth is written. */
        d->depth = st->clear ? (uint8_t)(1 | (st->clear_depth ? 8 : 0)) : st->ztest ? (uint8_t)((st->zfunc & 7) | (st->zwrite ? 8 : 0)) : 1;
        if (tex) {
            d->picture = CFRetain(tex->picture);
            rgb_of(st->tex_env, d->s.env);
            d->s.func = st->tex_func;
            d->s.talpha = st->tex_alpha;
            d->s.twice = st->tex_double;
            d->s.uvscale[0] = 1.0f / (float)st->tex_w;
            d->s.uvscale[1] = 1.0f / (float)st->tex_h;
            d->nearest_min = !st->tex_min_linear;
            d->nearest_mag = !st->tex_mag_linear;
            d->clamp_u = st->tex_clamp_u != 0;
            d->clamp_v = st->tex_clamp_v != 0;
        }
        const int test = st->atest && !st->clear;
        d->s.afunc = test ? st->atest_func : -1;
        d->s.aref = st->atest_ref;
        d->s.amask = st->atest_mask;
        const uint32_t what[6] = { (uint32_t)prim | (uint32_t)count << 8, tex ? st->tex_addr : 0, (uint32_t)st->tex_w << 16 | (uint32_t)st->tex_h,
                                   d->blend, d->through, (uint32_t)d->depth };
        d->key = hash_bytes((const uint8_t *)what, sizeof what);
    }
}

/* ---- matching two frames -------------------------------------------------- */

#define FAR_FLAT 60.0f       /* pixels of the PSP's that something moves in a frame at most */
#define FAR_DEEP 90.0f
#define FAR_UV   24.0f

static void screen_of(const vertex *v, float *x, float *y) {
    const float w = v->pos[3] > 0.001f ? v->pos[3] : 0.001f;
    *x = v->pos[0] / w;
    *y = v->pos[1] / w;
}

static float distance(const frame *a, const draw *da, const frame *b, const draw *db, float *uv) {
    float most = 0;
    *uv = 0;
    const int at[3] = { 0, da->count / 2, da->count - 1 };
    for (int i = 0; i < 3; i++) {
        const vertex *p = &a->v[da->first + at[i]], *q = &b->v[db->first + at[i]];
        float px, py, qx, qy;
        if (p->pos[3] <= 0 != q->pos[3] <= 0) return 1e9f;
        screen_of(p, &px, &py);
        screen_of(q, &qx, &qy);
        most = fmaxf(most, fmaxf(fabsf(px - qx), fabsf(py - qy)));
        *uv = fmaxf(*uv, fmaxf(fabsf(p->uv[0] - q->uv[0]), fabsf(p->uv[1] - q->uv[1])));
    }
    return most;
}

static void match(frame *from, frame *to) {
    enum { BUCKETS = 4096 };
    static int head[BUCKETS], *next, *used, room;
    if (from->count > room) {
        room = from->count + 1024;
        next = realloc(next, (size_t)room * sizeof *next);
        used = realloc(used, (size_t)room * sizeof *used);
        if (!next || !used) abort();
    }
    memset(head, 0xFF, sizeof head);
    memset(used, 0, (size_t)from->count * sizeof *used);
    for (int i = from->count; i--; ) {
        const int b = (int)(from->draws[i].key % BUCKETS);
        next[i] = head[b];
        head[b] = i;
    }
    int deep = 0, far = 0;
    for (int j = 0; j < to->count; j++) {
        draw *d = &to->draws[j];
        d->was = -1;
        const float limit = d->through ? FAR_FLAT : FAR_DEEP;
        /* Of the like ones, the nearest: in order for a model's parts, which come in the same order. */
        float best = 1e9f, best_uv = 0, uv;
        int which = -1, looked = 0;
        for (int i = head[d->key % BUCKETS]; i >= 0 && looked < 48; i = next[i]) {
            const draw *a = &from->draws[i];
            if (used[i] || a->key != d->key || a->count != d->count) continue;
            looked++;
            const float gone = distance(from, a, to, d, &uv);
            if (gone + uv < best + best_uv) { best = gone; best_uv = uv; which = i; }
            if (!d->through) break;
        }
        if (which < 0) continue;
        used[which] = 1;
        if (!d->through) { deep++; if (best > limit) far++; }
        if (best > limit || (best_uv > FAR_UV && best > 1 && d->through)) continue;
        d->was = from->draws[which].first;
        d->was_uv = best_uv <= FAR_UV;
    }
    /* Another camera, not a movement. */
    if (far * 3 > deep) for (int j = 0; j < to->count; j++) if (!to->draws[j].through) to->draws[j].was = -1;
}

/* ---- handing a frame over ------------------------------------------------- */

static void publish(frame *f) {
    static frame *last;
    if (last && last != f) match(last, f);
    const double now = CACurrentMediaTime();
    pthread_mutex_lock(&g_lock);
    if (last && last != f) { frame_keep(last); frame_drop(f->from); f->from = last; }
    /* When it is due, as the game counts: in refreshes, not in when the drawing happened to end. */
    double refreshes = round((now - g_last_publish) * GAME_HZ);
    refreshes = refreshes < 1 ? 1 : refreshes > 4 ? 4 : refreshes;
    const double due = g_last_start + refreshes / GAME_HZ, off = now - due;
    f->start = fabs(off) < 1.5 / GAME_HZ ? due + off * 0.1 : now;
    f->length = refreshes / GAME_HZ;
    g_last_start = f->start;
    g_last_publish = now;
    if (g_waiting == QUEUE) {
        frame_drop(g_next[0]);
        memmove(g_next, g_next + 1, (QUEUE - 1) * sizeof *g_next);
        g_waiting--;
    }
    frame_keep(f);
    g_next[g_waiting++] = f;
    /* What the frame before was matched with is needed no more once nobody draws it: see take. */
    pthread_mutex_unlock(&g_lock);
    frame_keep(f);
    frame_drop(last);
    last = f;
    atomic_fetch_add(&g_made, 1);
}

/* A buffer the game filled itself, not by drawing: it is in the PSP's memory. */
static frame *from_memory(uint32_t addr, uint32_t stride, int fmt) {
    const uint32_t bytes = fmt == 3 ? 4u : 2u;
    uint32_t *px = malloc(W * H * 4);
    frame *f = frame_new();
    vertex *q = px ? add_vertices(f, 6) : NULL;
    draw *d = q ? add_draw(f) : NULL;
    if (!d) { free(px); return f; }
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            const uint32_t at = addr + (y * stride + x) * bytes;
            px[y * W + x] = psp_color_expand(bytes == 4 ? psp_fast_read32(at) : psp_fast_read16(at), fmt);
        }
    Artwork *p = [Artwork new];
    p.texture = new_texture(px, W, H, 0);
    free(px);
    static const float AT[6][2] = { { 0, 0 }, { W, 0 }, { 0, H }, { W, 0 }, { W, H }, { 0, H } };
    for (int i = 0; i < 6; i++) q[i] = (vertex){ .pos = { AT[i][0], AT[i][1], 0, 1 }, .uv = { AT[i][0], AT[i][1] }, .rgba = 0xFFFFFFFF };
    *d = (draw){ .picture = CFBridgingRetain(p), .count = 6, .was = -1, .blend = 3, .depth = 1, .through = 1, .scissor = { 0, 0, W, H },
                 .s = { .func = 3, .sfix = { 1, 1, 1 }, .uvscale = { 1.0f / W, 1.0f / H }, .afunc = -1 } };
    return f;
}

static void metal_flip(uint32_t addr, uint32_t stride, int fmt) {
    @autoreleasepool {
        dispatch_group_wait(g_art_urgent, dispatch_time(DISPATCH_TIME_NOW, ART_WAIT_NS));
        target *t = find_target(addr);
        if (t && t->shown) { g_frame++; return; }    /* nothing new */
        if (t) {
            t->shown = 1;
            publish(t->f);
        } else {
            frame *f = from_memory(addr, stride, fmt);
            publish(f);
            frame_drop(f);
        }
        g_frame++;
    }
}

/* ---- drawing: on the renderer's thread ------------------------------------ */

static id<MTLRenderPipelineState> game_pipeline(const draw *d, int smooth, int samples) {
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *made;
    if (!made) made = [NSMutableDictionary new];
    const uint64_t key = d->blend | (uint64_t)(d->picture != NULL) << 32 | (uint64_t)smooth << 33 | (uint64_t)d->piece << 34 | (uint64_t)samples << 40;
    id<MTLRenderPipelineState> p = made[@(key)];
    if (p) return p;
    MTLFunctionConstantValues *c = [MTLFunctionConstantValues new];
    const bool on[3] = { d->picture != NULL, smooth, d->piece };
    [c setConstantValues:on type:MTLDataTypeBool withRange:NSMakeRange(0, 3)];
    NSError *error = nil;
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_library newFunctionWithName:@"game_vertex"];
    r.fragmentFunction = [g_library newFunctionWithName:@"game_fragment" constantValues:c error:&error];
    r.rasterSampleCount = (NSUInteger)samples;
    r.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    MTLRenderPipelineColorAttachmentDescriptor *a = r.colorAttachments[0];
    a.pixelFormat = MTLPixelFormatBGRA8Unorm;
    a.writeMask = (d->blend & 1 ? MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue : 0) | (d->blend & 2 ? MTLColorWriteMaskAlpha : 0);
    if (d->blend & 4) {
        /* Codes 6 to 9 are of twice the alpha, which there is no factor for. The game uses none. */
        static const MTLBlendFactor SRC[12] = {
            MTLBlendFactorDestinationColor, MTLBlendFactorOneMinusDestinationColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
            MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
            MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorOne, MTLBlendFactorBlendColor };
        static const MTLBlendFactor DST[11] = {
            MTLBlendFactorSourceColor, MTLBlendFactorOneMinusSourceColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
            MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
            MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha, MTLBlendFactorBlendColor };
        static const MTLBlendOperation OP[6] = { MTLBlendOperationAdd, MTLBlendOperationSubtract, MTLBlendOperationReverseSubtract,
                                                 MTLBlendOperationMin, MTLBlendOperationMax, MTLBlendOperationAdd };
        a.blendingEnabled = YES;
        a.sourceRGBBlendFactor = SRC[d->blend >> 4 & 15];
        a.destinationRGBBlendFactor = DST[d->blend >> 8 & 15];
        a.rgbBlendOperation = OP[d->blend >> 12 & 15];
        a.sourceAlphaBlendFactor = MTLBlendFactorOne;
        a.destinationAlphaBlendFactor = MTLBlendFactorZero;
    }
    p = r.fragmentFunction ? [g_device newRenderPipelineStateWithDescriptor:r error:&error] : nil;
    if (!p) { fprintf(stderr, "metal: no pipeline: %s\n", error.localizedDescription.UTF8String); return nil; }
    made[@(key)] = p;
    return p;
}

static id<MTLRenderPipelineState> flat_pipeline(int solid, int samples) {
    static id<MTLRenderPipelineState> made[2][9];
    if (made[solid][samples]) return made[solid][samples];
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_library newFunctionWithName:@"flat_vertex"];
    r.fragmentFunction = [g_library newFunctionWithName:solid ? @"solid_fragment" : @"flat_fragment"];
    r.rasterSampleCount = (NSUInteger)samples;
    r.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    if (!solid) {
        r.colorAttachments[0].blendingEnabled = YES;
        r.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        r.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError *error = nil;
    made[solid][samples] = [g_device newRenderPipelineStateWithDescriptor:r error:&error];
    if (!made[solid][samples]) fprintf(stderr, "metal: %s\n", error.localizedDescription.UTF8String);
    return made[solid][samples];
}

static id<MTLDepthStencilState> depth_state(int which) {
    static id<MTLDepthStencilState> made[16];
    if (made[which]) return made[which];
    static const MTLCompareFunction FUNC[8] = { MTLCompareFunctionNever, MTLCompareFunctionAlways, MTLCompareFunctionEqual, MTLCompareFunctionNotEqual,
                                                MTLCompareFunctionLess, MTLCompareFunctionLessEqual, MTLCompareFunctionGreater, MTLCompareFunctionGreaterEqual };
    MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
    d.depthCompareFunction = FUNC[which & 7];
    d.depthWriteEnabled = which >> 3;
    return made[which] = [g_device newDepthStencilStateWithDescriptor:d];
}

static id<MTLSamplerState> sampler(const draw *d, int larger, int filter) {
    static id<MTLSamplerState> made[128];
    const int deep = !d->through && filter > 0, linear = larger || deep, sharp = !larger && deep && filter > 1;
    const int key = d->clamp_u | d->clamp_v << 1 | (linear || !d->nearest_min) << 2 | (linear || !d->nearest_mag) << 3 | linear << 4 | sharp << 5;
    if (made[key]) return made[key];
    MTLSamplerDescriptor *s = [MTLSamplerDescriptor new];
    s.sAddressMode = d->clamp_u ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    s.tAddressMode = d->clamp_v ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    s.minFilter = key & 4 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    s.magFilter = key & 8 ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    s.mipFilter = linear ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNotMipmapped;
    s.maxAnisotropy = sharp ? 16 : 1;
    return made[key] = [g_device newSamplerStateWithDescriptor:s];
}

static id<MTLTexture> target_texture(MTLPixelFormat format, int w, int h, int samples, int kept) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | (kept ? MTLTextureUsageShaderRead : 0);
    d.storageMode = kept ? MTLStorageModePrivate : MTLStorageModeMemoryless;
    d.sampleCount = (NSUInteger)samples;
    if (samples > 1) d.textureType = MTLTextureType2DMultisample;
    return [g_device newTextureWithDescriptor:d];
}

/* The part of w by h that the game's picture takes, and its size. */
static void fit(int w, int h, double out[4]) {
    double fw = w, fh = h;
    if (!settings_get(SET_ASPECT)) {
        fw = fmin(w, (double)h * W / H);
        fh = fmin(h, (double)w * H / W);
    }
    out[0] = floor((w - fw) / 2);
    out[1] = floor((h - fh) / 2);
    out[2] = fw;
    out[3] = fh;
}

static void encode_frame(id<MTLRenderCommandEncoder> e, const frame *f, float t, const double at[4], int tw, int th, int samples) {
    [e setViewport:(MTLViewport){ at[0], at[1], at[2], at[3], 0, 1 }];
    [e setDepthClipMode:MTLDepthClipModeClamp];     /* the GE keeps what is out of its range */
    [e setCullMode:MTLCullModeNone];
    if (!f->buffer) return;
    const frame *from = f->from;
    const int filter = settings_get(SET_FILTER);
    id<MTLBuffer> vertices = (__bridge id<MTLBuffer>)f->buffer, before = from && from->buffer ? (__bridge id<MTLBuffer>)from->buffer : vertices;
    [e setVertexBuffer:vertices offset:0 atIndex:0];
    [e setVertexBuffer:before offset:0 atIndex:1];
    id<MTLRenderPipelineState> pipeline = nil;
    CFTypeRef bound = NULL;
    id<MTLSamplerState> sampled = nil;
    int depth = -1, cull = -1;
    int64_t colour = -1;
    MTLScissorRect cut = { 0 };
    const double sx = at[2] / W, sy = at[3] / H;
    for (int i = 0; i < f->count; i++) {
        const draw *d = &f->draws[i];
        const int x0 = (int)fmax(0, floor(at[0] + d->scissor[0] * sx + 0.5)), x1 = (int)fmin(tw, floor(at[0] + fmin(W, d->scissor[2]) * sx + 0.5));
        const int y0 = (int)fmax(0, floor(at[1] + d->scissor[1] * sy + 0.5)), y1 = (int)fmin(th, floor(at[1] + fmin(H, d->scissor[3]) * sy + 0.5));
        if (x1 <= x0 || y1 <= y0) continue;
        Artwork *p = (__bridge Artwork *)d->picture;
        const int larger = p.larger;
        id<MTLTexture> tex = p.texture;
        if (d->picture && !tex) continue;
        id<MTLRenderPipelineState> want = game_pipeline(d, d->smooth && !larger && at[3] > H, samples);
        if (!want) continue;
        if (want != pipeline) [e setRenderPipelineState:pipeline = want];
        if (d->depth != depth) [e setDepthStencilState:depth_state(depth = d->depth)];
        if (d->cull != cull) {
            cull = d->cull;
            [e setCullMode:cull == PSP_CULL_NONE ? MTLCullModeNone : MTLCullModeBack];
            [e setFrontFacingWinding:cull == PSP_CULL_CW ? MTLWindingCounterClockwise : MTLWindingClockwise];
        }
        if (d->blend & 4 && d->blend_colour != colour) {
            float c[3];
            rgb_of(d->blend_colour, c);
            [e setBlendColorRed:c[0] green:c[1] blue:c[2] alpha:1];
            colour = d->blend_colour;
        }
        if (tex) {
            if (d->picture != bound) { [e setFragmentTexture:tex atIndex:0]; bound = d->picture; }
            id<MTLSamplerState> s = sampler(d, larger, filter);
            if (s != sampled) [e setFragmentSamplerState:sampled = s atIndex:0];
        }
        const MTLScissorRect r = { (NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0) };
        if (memcmp(&r, &cut, sizeof r)) { [e setScissorRect:r]; cut = r; }
        state s = d->s;
        s.edge = larger ? 0.5f / (float)larger : 0.5f;
        [e setFragmentBytes:&s length:sizeof s atIndex:0];
        const int moves = t < 1 && d->was >= 0 && from;
        const moved m = { t, moves, moves && d->was_uv };
        [e setVertexBytes:&m length:sizeof m atIndex:2];
        [e setVertexBufferOffset:(NSUInteger)d->first * sizeof(vertex) atIndex:0];
        if (moves) [e setVertexBufferOffset:(NSUInteger)d->was * sizeof(vertex) atIndex:1];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)d->count];
    }
}

/* One picture of the window's: the frame `f`, `t` of the way to it, and what lies over it. */
static void draw_window(id<MTLCommandBuffer> c, id<MTLTexture> out, const frame *f, float t) {
    static id<MTLTexture> many, depth, middle;
    const int w = (int)out.width, h = (int)out.height;
    double at[4], inner[4];
    fit(w, h, at);
    int samples = 1 << settings_get(SET_MSAA);
    while (samples > 1 && ![g_device supportsTextureSampleCount:(NSUInteger)samples]) samples /= 2;

    /* A size of its own needs a picture in between; as sharp as the window does not. */
    const int fixed = settings_get(SET_RESOLUTION), twice = settings_get(SET_SUPERSAMPLE);
    const int between = fixed || twice;
    double iw = fixed ? W * fixed : at[2], ih = fixed ? H * fixed : at[3];
    if (twice) { iw *= 2; ih *= 2; }
    const double large = fmax(iw, ih);
    if (large > 16384) { iw *= 16384 / large; ih *= 16384 / large; }
    const int tw = between ? (int)lround(iw) : w, th = between ? (int)lround(ih) : h;
    inner[0] = inner[1] = 0; inner[2] = tw; inner[3] = th;

    if (between && ((int)middle.width != tw || (int)middle.height != th)) middle = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, 1, 1);
    if (!between) middle = nil;
    id<MTLTexture> to = between ? middle : out;
    if (samples == 1) many = nil;
    else if ((int)many.width != tw || (int)many.height != th || (int)many.sampleCount != samples) many = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, samples, 0);
    if ((int)depth.width != tw || (int)depth.height != th || (int)depth.sampleCount != samples) depth = target_texture(MTLPixelFormatDepth32Float, tw, th, samples, 0);

    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = samples > 1 ? many : to;
    p.colorAttachments[0].resolveTexture = samples > 1 ? to : nil;
    p.colorAttachments[0].loadAction = MTLLoadActionClear;
    p.colorAttachments[0].storeAction = samples > 1 ? MTLStoreActionMultisampleResolve : MTLStoreActionStore;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.depthAttachment.texture = depth;
    p.depthAttachment.loadAction = MTLLoadActionClear;
    p.depthAttachment.storeAction = MTLStoreActionDontCare;
    p.depthAttachment.clearDepth = 0;
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:p];
    if (f) encode_frame(e, f, t, between ? inner : at, tw, th, samples);
    [e endEncoding];

    id<MTLTexture> over[OVERLAYS];
    int place[OVERLAYS][4], any = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < OVERLAYS; i++) {
        any |= (over[i] = g_overlay[i]) != nil;
        memcpy(place[i], g_overlay_at[i], sizeof place[i]);
    }
    pthread_mutex_unlock(&g_lock);
    if (!between && !any) return;
    p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = out;
    p.colorAttachments[0].loadAction = between ? MTLLoadActionClear : MTLLoadActionLoad;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    e = [c renderCommandEncoderWithDescriptor:p];
    if (between) {
        const float r[4] = { (float)(at[0] / w * 2 - 1), (float)(1 - at[1] / h * 2), (float)((at[0] + at[2]) / w * 2 - 1), (float)(1 - (at[1] + at[3]) / h * 2) };
        [e setRenderPipelineState:flat_pipeline(1, 1)];
        [e setVertexBytes:r length:sizeof r atIndex:0];
        [e setFragmentTexture:middle atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    if (any) [e setRenderPipelineState:flat_pipeline(0, 1)];
    for (int i = 0; i < OVERLAYS; i++) {
        if (!over[i]) continue;
        const float x = (float)place[i][0], y = (float)place[i][1];
        const float r[4] = { x / (float)w * 2 - 1, 1 - y / (float)h * 2, (x + (float)place[i][2]) / (float)w * 2 - 1, 1 - (y + (float)place[i][3]) / (float)h * 2 };
        [e setVertexBytes:r length:sizeof r atIndex:0];
        [e setFragmentTexture:over[i] atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    [e endEncoding];
}

/* The frame for this moment, kept for the caller. */
static frame *take(double when, float *t) {
    const int smooth = settings_get(SET_FPS) && settings_get(SET_SMOOTH);
    pthread_mutex_lock(&g_lock);
    int i = g_waiting - 1;
    if (smooth) while (i > 0 && g_next[i]->start > when) i--;
    frame *f = i >= 0 ? g_next[i] : NULL;
    /* Those before it have had their time. */
    for (int k = 0; k < i; k++) frame_drop(g_next[k]);
    if (i > 0) { g_waiting -= i; memmove(g_next, g_next + i, (size_t)g_waiting * sizeof *g_next); }
    if (f) {
        frame_keep(f);
        *t = smooth ? (float)fmin(1, fmax(0, (when - f->start) / f->length)) : 1;
        /* The chain of earlier frames ends at the one this is drawn from. */
        if (f->from && f->from->from) { frame *old = f->from->from; f->from->from = NULL; frame_drop(old); }
    }
    pthread_mutex_unlock(&g_lock);
    return f;
}

static pthread_mutex_t g_drawing = PTHREAD_MUTEX_INITIALIZER;   /* the pipelines and targets */

static void present(id<MTLTexture> out, id<CAMetalDrawable> drawable, double when) {
    float t = 1;
    frame *f = take(when, &t);
    id<MTLCommandBuffer> c = [g_queue commandBuffer];
    pthread_mutex_lock(&g_drawing);
    draw_window(c, out, f, t);
    pthread_mutex_unlock(&g_drawing);
    if (drawable) [c presentDrawable:drawable];
    [c addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.error) fprintf(stderr, "metal: %s\n", done.error.localizedDescription.UTF8String);
        frame_drop(f);
    }];
    [c commit];
    if (!drawable) [c waitUntilCompleted];

    static double since;
    static unsigned drawn, made;
    const double now = CACurrentMediaTime();
    atomic_fetch_add(&g_drawn, 1);
    if (now - since >= 1) {
        const unsigned d = atomic_load(&g_drawn), m = atomic_load(&g_made);
        pthread_mutex_lock(&g_lock);
        g_drawn_rate = (float)((d - drawn) / (now - since));
        g_made_rate = (float)((m - made) / (now - since));
        pthread_mutex_unlock(&g_lock);
        drawn = d;
        made = m;
        since = now;
    }
}

void render_rate(float *drawn, float *made) {
    pthread_mutex_lock(&g_lock);
    *drawn = g_drawn_rate;
    *made = g_made_rate;
    pthread_mutex_unlock(&g_lock);
}

@interface Pace : NSObject <CAMetalDisplayLinkDelegate>
@end
@implementation Pace
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    present(update.drawable.texture, update.drawable, update.targetPresentationTimestamp);
}
@end

static void *render_main(void *arg) {
    (void)arg;
    pthread_setname_np("render");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    id<MTLTexture> off = nil;
    Pace *pace = [Pace new];
    CAMetalDisplayLink *link = nil;
    int linked = -1;
    for (;;) @autoreleasepool {
        if (g_hidden) {                /* for tests: as fast as a display of 120 Hz */
            pthread_mutex_lock(&g_lock);
            const int w = g_w, h = g_h;
            pthread_mutex_unlock(&g_lock);
            if ((int)off.width != w || (int)off.height != h) off = target_texture(MTLPixelFormatBGRA8Unorm, w, h, 1, 1);
            const double from = CACurrentMediaTime();
            present(off, nil, from);
            const double left = (settings_get(SET_FPS) ? 1 / 120.0 : 1 / 60.0) - (CACurrentMediaTime() - from);
            if (left > 0) [NSThread sleepForTimeInterval:left];
            continue;
        }
        const int want = settings_get(SET_VSYNC) ? 1 + settings_get(SET_FPS) : 0;
        if (want != linked) {
            [link invalidate];
            link = nil;
            g_layer.displaySyncEnabled = want != 0;
            if (want) {
                link = [[CAMetalDisplayLink alloc] initWithMetalLayer:g_layer];
                link.delegate = pace;
                link.preferredFrameLatency = 1;
                link.preferredFrameRateRange = want == 1 ? CAFrameRateRangeMake(60, 60, 60) : CAFrameRateRangeMake(60, 1000, 1000);
                [link addToRunLoop:NSRunLoop.currentRunLoop forMode:NSDefaultRunLoopMode];
            }
            linked = want;
        }
        if (link) { [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.25]]; continue; }
        const double from = CACurrentMediaTime();
        id<CAMetalDrawable> d = [g_layer nextDrawable];
        if (d) present(d.texture, d, CACurrentMediaTime());
        const double left = settings_get(SET_FPS) ? 0.0005 : 1 / 60.0 - (CACurrentMediaTime() - from);
        if (left > 0) [NSThread sleepForTimeInterval:left];
    }
    return NULL;
}

/* ---- the interface -------------------------------------------------------- */

int render_open(void *layer, int hidden, int w, int h) {
    g_device = MTLCreateSystemDefaultDevice();
    if (!g_device) return -1;
    snprintf(g_device_name, sizeof g_device_name, "%s", g_device.name.UTF8String);
    NSError *error = nil;
    g_library = [g_device newLibraryWithSource:SHADER options:nil error:&error];
    if (!g_library) { fprintf(stderr, "metal: %s\n", error.localizedDescription.UTF8String); return -1; }
    g_queue = [g_device newCommandQueue];
    g_art_queue = dispatch_queue_create("art", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_CONCURRENT, QOS_CLASS_USER_INITIATED, 0));
    g_art_urgent = dispatch_group_create();
    g_hidden = hidden;
    g_w = w;
    g_h = h;
    g_layer = (__bridge CAMetalLayer *)layer;
    g_layer.device = g_device;
    g_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    g_layer.framebufferOnly = YES;
    fprintf(stderr, "metal: %s, %dx%d\n", g_device_name, w, h);
    pthread_t thread;
    return pthread_create(&thread, NULL, render_main, NULL) ? -1 : 0;
}

void render_resized(int w, int h) {
    pthread_mutex_lock(&g_lock);
    g_w = w > 0 ? w : 1;
    g_h = h > 0 ? h : 1;
    pthread_mutex_unlock(&g_lock);
}

void render_overlay(int slot, const uint32_t *px, int x, int y, int w, int h) {
    id<MTLTexture> t = nil;
    if (px && w > 0 && h > 0) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        d.storageMode = MTLStorageModeShared;
        t = [g_device newTextureWithDescriptor:d];
        [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)w * 4];
    }
    pthread_mutex_lock(&g_lock);
    g_overlay[slot] = t;
    const int at[4] = { x, y, w, h };
    memcpy(g_overlay_at[slot], at, sizeof at);
    pthread_mutex_unlock(&g_lock);
}

uint32_t *render_read(int *w, int *h) {
    @autoreleasepool {
        pthread_mutex_lock(&g_lock);
        frame *f = g_waiting ? g_next[g_waiting - 1] : NULL;
        frame_keep(f);
        *w = g_w;
        *h = g_h;
        pthread_mutex_unlock(&g_lock);
        if (!f) return NULL;
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)*w height:(NSUInteger)*h mipmapped:NO];
        d.storageMode = MTLStorageModeShared;
        d.usage = MTLTextureUsageRenderTarget;
        id<MTLTexture> out = [g_device newTextureWithDescriptor:d];
        id<MTLCommandBuffer> c = [g_queue commandBuffer];
        const char *way = getenv("MEGPOID_SHOT_AT");     /* for tests: how far between two frames */
        pthread_mutex_lock(&g_drawing);
        draw_window(c, out, f, way ? strtof(way, NULL) : 1);
        pthread_mutex_unlock(&g_drawing);
        [c commit];
        [c waitUntilCompleted];
        uint32_t *px = malloc((size_t)*w * (size_t)*h * 4);
        if (px) {
            [out getBytes:px bytesPerRow:(NSUInteger)*w * 4 fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)*w, (NSUInteger)*h) mipmapLevel:0];
            for (int i = 0; i < *w * *h; i++) px[i] = (px[i] & 0xFF00FF00) | (px[i] >> 16 & 255) | (px[i] & 255) << 16;
        }
        frame_drop(f);
        return px;
    }
}

static int  metal_init(int w, int h) { (void)w; (void)h; return 0; }
static int  metal_thread_init(void) { return 0; }
static void metal_noop(void) { }
static void metal_set_target(uint32_t addr, uint32_t stride, int fmt) { (void)stride; (void)fmt; g_target_addr = addr; }

/* psprecomp knows its hardware renderer by this name. */
const psp_render_backend psp_render_gl = {
    "gl", metal_init, metal_noop, metal_set_target, metal_draw, metal_noop, metal_noop, metal_thread_init, metal_flip, NULL
};
