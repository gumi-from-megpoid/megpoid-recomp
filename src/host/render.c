/* See render.h. A frame is kept as a list of draws and their vertices until the display wants it.
 *
 * - It is drawn at the size it is shown, so nothing is scaled afterwards.
 * - Where the display is faster than the game, each draw is matched with its like in the frame
 *   before, and the GPU moves the vertices between the two.
 *
 * Nothing drawn goes back to the PSP's memory, as the game never reads it. Where it copies a picture
 * to draw with it, for the screens on some stages, that is drawn once more, into a texture: render_copy. */
#include "render.h"
#include "bars.h"
#include "ftshader.h"
#include "art.h"
#include "gpu.h"
#include "notes.h"
#include "pace.h"
#include "scroll.h"
#include "settings.h"
#include "stage.h"
#include "tex_row.h"
#include "window.h"
#include "../port/port.h"

#include <psprecomp/mem.h>
#include <psprecomp/mem_fast.h>
#include <psprecomp/render.h>

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 480
#define H 272
#define TARGETS 8
#define COPY 2               /* times the PSP's size, for a picture that is drawn with */
#define TEX_SLOTS 4096
#define TEX_LIVE 2048
#define TEX_SIDE 1024
#define MOST_DRAWS 20000     /* of a picture the game keeps drawing on without clearing it */
#define QUEUE 4              /* frames waiting for their time */
#define ART_WAIT 0.012    /* for pictures that are only sharper */
#define ART_MOVING 0.002  /* for both while the song list moves: the frame is worth more, and what is new is not in sight yet */
#define ART_MUST 0.25   /* for those that say something else than the game's: no frame shows the old ones */
#define ART_KEPT (384ull << 20)   /* bytes of pictures kept for when they are wanted again */

/* A texture as the game knows it: what is drawn with can be exchanged for something better at any
 * time, also in frames recorded already. */
_Static_assert(OVERLAYS <= GPU_OVERS, "more pictures over the game than gpu.h has room for");

typedef struct {
    atomic_int refs;
    gpu_texture *own;
    _Atomic(gpu_texture *) better;  /* drawn for us */
    int larger;                     /* how many times the game's size that is */
    float wide;                     /* how much wider than the game's it is to be shown */
    uint64_t bytes, used;           /* for keeping it */
} artwork;

typedef struct {
    artwork *picture;            /* or NULL */
    uint64_t shows;              /* its texture's content */
    uint64_t key;                /* what it is, to find it in the frame before */
    uint32_t blend, blend_colour;/* packed: see blend_key */
    int first, count;            /* vertices */
    int was;                     /* first of the same draw's in the frame before, or -1 */
    int apart;                   /* of an icon of the rhythm game: the same vertices, but one pixel to the left if the music moves them. Or -1 */
    float tick, per_tick;        /* and what for: notes.h */
    state s;
    int16_t scissor[4];
    uint8_t cull, depth, through, piece, smooth, nearest_min, nearest_mag, clamp_u, clamp_v, was_uv;
} draw;

typedef struct frame {
    atomic_int refs;
    draw *draws;
    int count, room;
    vertex *v;
    vertex *v43;                 /* Vert+ 4:3 (480x360) transformed copy, built on demand */
    int vertices, vertex_room;
    gpu_vertices *buffer;        /* `v` for the GPU, once it was wanted */
    gpu_vertices *buffer43;      /* `v43` for the GPU, once it was wanted */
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
    artwork *picture;
} texture;

static char g_device_name[128];

static uint32_t g_target_addr;
static target g_targets[TARGETS];
static texture g_textures[TEX_SLOTS];
static int g_live;
static uint64_t g_frame = 1, g_tick;
static uint32_t g_decode[TEX_SIDE * TEX_SIDE];
static crew *g_art_crew;
static tally *g_art_urgent, *g_art_must;
static struct { uint64_t key; artwork *p; } *g_art_kept;     /* by what was drawn from; the GE's thread only */
static int g_kept, g_kept_room;

/* g_lock covers the queue of frames, the overlays and the size. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static frame *g_next[QUEUE];
static int g_waiting;
static double g_last_start, g_last_publish;
static artwork *g_overlay[OVERLAYS];
static int g_overlay_at[OVERLAYS][4];
static int g_w, g_h, g_hidden;
static atomic_uint g_drawn, g_made;
static float g_drawn_rate, g_made_rate;

const char *render_device(void) { return g_device_name; }

/* ---- frames --------------------------------------------------------------- */

static artwork *art_new(gpu_texture *t) {
    artwork *p = calloc(1, sizeof *p);
    if (!p) abort();
    atomic_store(&p->refs, 1);
    p->own = t;
    p->wide = 1;
    return p;
}

static artwork *art_hold(artwork *p) { if (p) atomic_fetch_add(&p->refs, 1); return p; }

static void art_drop(artwork *p) {
    if (!p || atomic_fetch_sub(&p->refs, 1) != 1) return;
    gpu_texture *better = atomic_load(&p->better);
    if (p->own) gpu_texture_free(p->own);
    if (better) gpu_texture_free(better);
    free(p);
}

static void frame_keep(frame *f) { if (f) atomic_fetch_add(&f->refs, 1); }

static void frame_drop(frame *f) {
    while (f && atomic_fetch_sub(&f->refs, 1) == 1) {
        frame *from = f->from;
        for (int i = 0; i < f->count; i++) art_drop(f->draws[i].picture);
        if (f->buffer) gpu_vertices_free(f->buffer);
        if (f->buffer43) gpu_vertices_free(f->buffer43);
        free(f->draws);
        free(f->v);
        free(f->v43);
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
        vertex *more = realloc(f->v, (size_t)room * sizeof *more);
        if (!more) return NULL;
        f->v = more;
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
    for (int i = 0; i < n->count; i++) art_hold(n->draws[i].picture);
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

/* Lists move their pictures about in the PSP's memory: each is drawn once, and found by its content. */
static uint64_t art_key(const texture *e) {
    const uint64_t of[] = { e->data_hash, e->clut_hash, (uint64_t)e->w << 32 | (uint64_t)e->h, (uint64_t)e->fmt << 32 | (uint64_t)e->bw,
                            (uint64_t)e->swizzle << 1 | (uint64_t)e->mips };
    return hash_bytes((const uint8_t *)of, sizeof of);
}

static artwork *art_kept(uint64_t key) {
    for (int i = 0; i < g_kept; i++) if (g_art_kept[i].key == key) return g_art_kept[i].p;
    return NULL;
}

/* With no picture: only forgets those that were drawn for other settings. */
static void art_keep(uint64_t key, artwork *p) {
    static uint64_t uses;
    static unsigned art;
    static uint64_t bytes;
    if (art != art_generation()) {
        while (g_kept) art_drop(g_art_kept[--g_kept].p);
        art = art_generation();
        bytes = 0;
    }
    if (!p) return;
    p->used = ++uses;
    if (art_kept(key)) return;
    if (g_kept == g_kept_room) {
        g_kept_room = g_kept_room ? g_kept_room * 2 : 256;
        if (!(g_art_kept = realloc(g_art_kept, (size_t)g_kept_room * sizeof *g_art_kept))) abort();
    }
    g_art_kept[g_kept].key = key;
    g_art_kept[g_kept++].p = art_hold(p);
    bytes += p->bytes;
    while (bytes > ART_KEPT && g_kept > 1) {
        int oldest = 0;
        for (int i = 1; i < g_kept; i++) if (g_art_kept[i].p->used < g_art_kept[oldest].p->used) oldest = i;
        bytes -= g_art_kept[oldest].p->bytes;
        art_drop(g_art_kept[oldest].p);
        g_art_kept[oldest] = g_art_kept[--g_kept];
    }
}

typedef struct { art_job *job; artwork *p; int wide; } making;

static void make_art(void *arg) {
    making *m = arg;
    int bw = 0, bh = 0;
    uint32_t *px = art_make(m->job, &bw, &bh);
    if (px) {
        gpu_texture *better = gpu_texture_new(px, bw, bh, 1, 0);
        free(px);
        m->p->larger = bw / m->wide > 0 ? bw / m->wide : 1;
        atomic_store(&m->p->better, better);
    }
    art_drop(m->p);
    free(m);
}

static void decode(texture *e, const psp_draw_state *st) {
    const int w = st->tex_w, h = st->tex_h;
    if (w > TEX_SIDE || h > TEX_SIDE) return;
    const uint64_t key = art_key(e);
    art_keep(0, NULL);
    artwork *kept = art_kept(key);
    if (kept) {
        art_keep(key, kept);
        art_hold(kept);
        art_drop(e->picture);
        e->picture = kept;
        return;
    }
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
    if (!st->through) spread_colour(g_decode, w, h);
    artwork *p = art_new(gpu_texture_new(g_decode, w, h, e->mips, 0));
    art_drop(e->picture);
    e->picture = p;
    if (!job) return;
    const int scale = art_scaled(), wide = art_width(job);
    p->wide = (float)wide / (float)w;
    p->bytes = (uint64_t)wide * (uint64_t)h * 4 * (uint64_t)(scale * scale) * 4 / 3;
    art_keep(key, p);
    making *m = malloc(sizeof *m);
    if (!m) abort();
    *m = (making){ job, art_hold(p), wide };
    const int urgent = art_urgent(job);
    crew_do(g_art_crew, urgent > 1 ? g_art_must : urgent ? g_art_urgent : NULL, make_art, m);
}

/* A copy the game made of a picture it drew, for as long as nothing else is written to that place. */
static struct { uint32_t addr, stride, bytes; uint64_t under; uint64_t checked; texture as; } g_copy;

static uint64_t under_copy(void) {
    const uint8_t *p = psp_mem_ptr(g_copy.addr, g_copy.bytes);
    return p ? hash_bytes(p, g_copy.bytes) : 0;
}

static void forget_copy(void) {
    art_drop(g_copy.as.picture);
    memset(&g_copy, 0, sizeof g_copy);
}

static texture *copied(const psp_draw_state *st) {
    if (!g_copy.as.picture || vram_offset(st->tex_addr) != vram_offset(g_copy.addr) || (st->tex_addr & 0x0F000000) != 0x04000000 ||
        (uint32_t)st->tex_bw != g_copy.stride || st->tex_fmt != g_copy.as.fmt || st->tex_swizzle) return NULL;
    if (g_copy.checked != g_frame && under_copy() != g_copy.under) { forget_copy(); return NULL; }
    g_copy.checked = g_frame;
    return &g_copy.as;
}

static void forget_textures(void) {
    for (int i = 0; i < TEX_SLOTS; i++) if (g_textures[i].used) art_drop(g_textures[i].picture);
    memset(g_textures, 0, sizeof g_textures);
    g_live = 0;
}

/* For tests/list.sh, MEGPOID_FRAMES=<file>: when each frame of the game's was ready, and the ms spent on what is new in it:
 * waiting for the window, waiting for pictures, taking textures in, and how many of those. */
static FILE *g_frame_log;
static double g_taking;
static int g_taken;

/* Hash only the CLUT entries this texture format actually indexes, so leftover entries
 * from earlier 256-colour palettes do not thrash g_textures / art_kept on T4 (16-colour) textures. */
static uint64_t hash_clut(const psp_draw_state *st) {
    if (!is_indexed(st->tex_fmt) || !st->clut) return 0;
    const int n = st->tex_fmt == PSP_TPSM_T4 ? 16 : 256;
    uint32_t used[256];
    for (int i = 0; i < n; i++) {
        const uint32_t at = ((uint32_t)i >> st->clut_shift & (uint32_t)st->clut_mask) | (uint32_t)st->clut_start << 4;
        uint32_t c = 0;
        if (st->clut_fmt == 3) memcpy(&c, st->clut + (at & 255) * 4, 4);
        else memcpy(&c, st->clut + (at & 511) * 2, 2);
        used[i] = c;
    }
    const uint32_t meta[2] = { (uint32_t)st->clut_fmt, (uint32_t)n };
    return hash_bytes((const uint8_t *)used, (size_t)n * sizeof *used) ^ hash_bytes((const uint8_t *)meta, sizeof meta);
}

static texture *get_texture(const psp_draw_state *st) {
    texture *copy = copied(st);
    if (copy) return copy;
    /* What the colours are read through is part of what the texture is. */
    const uint64_t clut = hash_clut(st);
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
            const double from = g_frame_log ? now_seconds() : 0;
            decode(e, st);
            if (g_frame_log) { g_taking += now_seconds() - from; g_taken++; }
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

static FILE *g_icon_log;         /* for tests/notes.sh: MEGPOID_ICONS */

/* An icon of the rhythm game gets its vertices a second time: see `apart`. */
static void find_icon(frame *f, draw *d) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < d->count; i++) {
        const vertex *v = &f->v[d->first + i];
        const float w = v->pos[3], x = v->pos[0] / w - 0.5f, y = v->pos[1] / w - 0.5f;
        if (!(w > 0)) return;
        x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y);
    }
    notes_piece n;
    if (!notes_find(x0, y0, x1, y1, &n)) {
        if (g_icon_log && notes_is_icon(x1 - x0, y1 - y0) && notes_on()) fprintf(g_icon_log, "missed %.2f %.2f\n", x0, y0);
        return;
    }
    const int at = f->vertices;
    vertex *v = add_vertices(f, d->count);
    if (!v) return;
    memcpy(v, f->v + d->first, (size_t)d->count * sizeof *v);
    for (int i = 0; i < d->count; i++) if (v[i].pos[0] / v[i].pos[3] - 0.5f < (x0 + x1) / 2 ? n.left : n.right) v[i].pos[0] -= v[i].pos[3];
    d->apart = at;
    d->tick = n.tick;
    d->per_tick = n.per_tick;
}

static void ge_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *given) {
    if (count <= 0 || prim < 0 || prim > 6 || given->sc_x1 < given->sc_x0 || given->sc_y1 < given->sc_y0) return;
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

    const float wide = tex ? tex->picture->wide : 1;
    if (piece && wide > 1) {
        /* From its left end, which stays where it is. */
        float left = q[0].pos[0];
        for (int i = 1; i < n; i++) left = fminf(left, q[i].pos[0]);
        for (int i = 0; i < n; i++) q[i].pos[0] = left + (q[i].pos[0] - left) * wide;
    }

    draw *d = add_draw(f);
    if (!d) return;
    *d = (draw){ .first = first, .count = n, .was = -1, .apart = -1, .cull = prim < 3 || prim == PSP_PRIM_SPRITES ? PSP_CULL_NONE : (uint8_t)st->cull,
                 .through = (uint8_t)(st->through || st->clear), .piece = (uint8_t)piece,
                 .smooth = (uint8_t)(piece && !st->tex_mag_linear),
                 .scissor = { (int16_t)st->sc_x0, (int16_t)st->sc_y0, (int16_t)(st->sc_x1 + 1), (int16_t)(st->sc_y1 + 1) } };
    if (fan && !st->clear) find_icon(f, d);
    d->blend = blend_key(st, d->s.sfix, &d->blend_colour);
    /* Bits 0 to 2 the comparison, bit 3 whether depth is written. */
    d->depth = st->clear ? (uint8_t)(1 | (st->clear_depth ? 8 : 0)) : st->ztest ? (uint8_t)((st->zfunc & 7) | (st->zwrite ? 8 : 0)) : 1;
    if (tex) {
        d->picture = art_hold(tex->picture);
        rgb_of(st->tex_env, d->s.env);
        d->s.func = st->tex_func;
        d->s.talpha = st->tex_alpha;
        d->s.twice = st->tex_double;
        d->s.uvscale[0] = 1.0f / (float)(tex == &g_copy.as ? tex->w : st->tex_w);
        d->s.uvscale[1] = 1.0f / (float)(tex == &g_copy.as ? tex->h : st->tex_h);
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
    d->shows = tex ? tex->data_hash ^ tex->clut_hash : 0;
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

static int is_flat(const frame *f, const draw *d) {
    const float w = f->v[d->first].pos[3];
    for (int i = 1; i < d->count; i++) if (fabsf(f->v[d->first + i].pos[3] - w) > w * 1e-4f) return 0;
    return 1;
}

/* Whether the camera is another now, and has not only moved: the scene's parts are then nowhere near where they were,
 * or all of them went much further than in the frames before. A cut between two views that are much alike looks like a
 * movement of 20 to 80 pixels out of nothing, and half of the scene would glide there while the rest is there already. */
#define SWIFT 40.0f          /* pixels in a frame, on average: too fast to follow */
#define SUDDEN 16.0f
static int is_cut(int deep, int far, float moved, int parts) {
    static float before[4];
    const float mean = parts ? moved / (float)parts : 0;
    float most = 0;
    for (int i = 0; i < 4; i++) most = fmaxf(most, before[i]);
    const int cut = far * 3 > deep || mean > SWIFT || (mean > SUDDEN && mean > most * 3);
    memmove(before + 1, before, 3 * sizeof *before);
    before[0] = cut && mean > most * 3 ? 0 : mean;
    return cut;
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
    memset(used, 0, (size_t)from->count * sizeof *used);
    for (int j = 0; j < to->count; j++) to->draws[j].was = -1;
    int deep = 0, far = 0, parts = 0;
    float moved = 0;
    /* First by what they show: a list that moves on gives a row's place in memory to another. Then those that show
     * something else now. */
    for (int content = 1; content >= 0; content--) {
        memset(head, 0xFF, sizeof head);
        for (int i = from->count; i--; ) {
            const int b = (int)((content ? from->draws[i].shows : from->draws[i].key) % BUCKETS);
            next[i] = head[b];
            head[b] = i;
        }
        for (int j = 0; j < to->count; j++) {
            draw *d = &to->draws[j];
            /* The menus' are flat, whether they say so or not. */
            const int flat = d->through || is_flat(to, d);
            if (d->was >= 0 || (content && !(flat && d->shows))) continue;
            const float limit = d->through ? FAR_FLAT : FAR_DEEP;
            /* Of the like ones, the nearest: in order for a model's parts, which come in the same order. */
            float best = 1e9f, best_uv = 0, uv;
            int which = -1, looked = 0;
            for (int i = head[(content ? d->shows : d->key) % BUCKETS]; i >= 0 && looked < 48; i = next[i]) {
                const draw *a = &from->draws[i];
                if (used[i] || a->count != d->count || a->through != d->through || a->blend != d->blend) continue;
                if (content ? a->shows != d->shows : a->key != d->key) continue;
                looked++;
                const float gone = distance(from, a, to, d, &uv);
                if (gone + uv < best + best_uv) { best = gone; best_uv = uv; which = i; }
                if (!flat) break;
            }
            if (which < 0) continue;
            if (content && (best > limit || best_uv > FAR_UV)) continue;
            used[which] = 1;
            if (!d->through) { deep++; if (best > limit) far++; }
            if (best > limit || (best_uv > FAR_UV && best > 1 && d->through)) continue;
            d->was = from->draws[which].first;
            d->was_uv = best_uv <= FAR_UV;
            if (!flat) { moved += best; parts++; }
        }
    }
    if (is_cut(deep, far, moved, parts)) for (int j = 0; j < to->count; j++) if (!to->draws[j].through) to->draws[j].was = -1;
}

/* ---- handing a frame over ------------------------------------------------- */

/* For tests/list.sh, MEGPOID_ROWS=<file>: every textured piece of every frame, where it is and where it is said to have been. */
static FILE *g_row_log;
static void log_rows(const frame *last, const frame *f) {
    for (int i = 0; i < f->count; i++) {
        const draw *d = &f->draws[i];
        const vertex *a = &f->v[d->first], *b = &f->v[d->first + d->count - 1], *w = d->was >= 0 ? &last->v[d->was] : NULL;
        float x0, y0, x1, y1, wx = 0, wy = 0;
        if (!d->shows || d->through) continue;
        screen_of(a, &x0, &y0);
        screen_of(b, &x1, &y1);
        if (w) screen_of(w, &wx, &wy);
        fprintf(g_row_log, "%u %d %016llx %.2f %.2f %.2f %.2f %d %.2f\n", (unsigned)g_frame, i, (unsigned long long)d->shows, x0, y0, x1, y1, w != NULL, wy);
    }
}

static void publish(frame *f) {
    static frame *last;
    if (last && last != f) match(last, f);
    if (g_row_log) log_rows(last, f);
    const double now = now_seconds();
    pthread_mutex_lock(&g_lock);
    if (last && last != f) { frame_keep(last); frame_drop(f->from); f->from = last; }
    /* When it is due, as the game counts: in refreshes, not in when the drawing happened to end. */
    const double refresh = pace_refresh();
    double refreshes = round((now - g_last_publish) / refresh);
    refreshes = refreshes < 1 ? 1 : refreshes > 4 ? 4 : refreshes;
    const double due = g_last_start + refreshes * refresh, off = now - due;
    f->start = fabs(off) < 1.5 * refresh ? due + off * 0.1 : now;
    f->length = refreshes * refresh;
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
    artwork *p = art_new(gpu_texture_new(px, W, H, 0, 0));
    free(px);
    static const float AT[6][2] = { { 0, 0 }, { W, 0 }, { 0, H }, { W, 0 }, { W, H }, { 0, H } };
    for (int i = 0; i < 6; i++) q[i] = (vertex){ .pos = { AT[i][0], AT[i][1], 0, 1 }, .uv = { AT[i][0], AT[i][1] }, .rgba = 0xFFFFFFFF };
    *d = (draw){ .picture = p, .count = 6, .was = -1, .apart = -1, .blend = 3, .depth = 1, .through = 1, .scissor = { 0, 0, W, H },
                 .s = { .func = 3, .sfix = { 1, 1, 1 }, .uvscale = { 1.0f / W, 1.0f / H }, .afunc = -1 } };
    return f;
}

static void ge_flip(uint32_t addr, uint32_t stride, int fmt) {
    const double t0 = g_frame_log ? now_seconds() : 0;
    window_wait_shown();
    const double t1 = g_frame_log ? now_seconds() : 0;
    const int moving = scroll_moving();
    tally_wait(g_art_must, moving ? ART_MOVING : ART_MUST);
    tally_wait(g_art_urgent, moving ? ART_MOVING : ART_WAIT);
    if (g_frame_log) {
        const double t2 = now_seconds();
        fprintf(g_frame_log, "%.6f %.2f %.2f %.2f %d\n", t2, (t1 - t0) * 1e3, (t2 - t1) * 1e3, g_taking * 1e3, g_taken);
        g_taking = g_taken = 0;
    }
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

/* ---- drawing: on the renderer's thread ------------------------------------ */

/* The part of w by h that the game's picture takes, and its size. */
static void fit(int w, int h, double out[4]) {
    double fw = w, fh = h;
    const int aspect = settings_get(SET_ASPECT);
    if (aspect == 0) {
        fw = fmin(w, (double)h * W / H);
        fh = fmin(h, (double)w * H / W);
    } else if (aspect == 2) {
        fw = fmin(w, (double)h * 4.0 / 3.0);
        fh = fmin(h, (double)w * 3.0 / 4.0);
    }
    out[0] = floor((w - fw) / 2);
    out[1] = floor((h - fh) / 2);
    out[2] = fw;
    out[3] = fh;
}


/* The draws of the frame, on tw by th pixels: `at` is where the PSP's screen is on them. `when` it is seen. */
static float (*g_ft_normals)[3];
static int g_ft_normal_cap;
static float *g_ft_areas;
static int *g_ft_3d_tris;
static int g_ft_draw_cap;
static int g_ft_frame;
static float g_ft_scale = 1.0f;

/* True 4:3 (480x360 Vert+) transform. All 3 GPU backends map PSP clip coords
 * via (p.x/240 - p.w, p.w - p.y/136). Scaling 3D/centered UI vertically by K = 272/360
 * gives 1:1 square pixels and true Vert+ FOV expansion, while full-screen backgrounds
 * cover-scale uniformly and top/bottom HUD bars anchor cleanly to the 4:3 edges. */
#define K43    (272.0f / 360.0f)
#define INVK43 (360.0f / 272.0f)

static void transform_43(vertex *q, int count, int mode) {
    for (int i = 0; i < count; i++) {
        const float w = q[i].pos[3];
        if (mode == 1) {
            /* Uniform cover scale for full-screen 2D textured backgrounds */
            q[i].pos[0] = 240.0f * w + (q[i].pos[0] - 240.0f * w) * INVK43;
        } else if (mode == 2) {
            /* Top-anchored 1:1 square pixels (top bar HUD) */
            q[i].pos[1] = q[i].pos[1] * K43;
        } else if (mode == 3) {
            /* Bottom-anchored 1:1 square pixels (in-song lyrics/status bar) */
            q[i].pos[1] = 272.0f * w - (272.0f * w - q[i].pos[1]) * K43;
        } else if (mode == 4) {
            /* Centered Vert+ 1:1 square pixels (3D scene + centered 2D UI) */
            q[i].pos[1] = 136.0f * w + (q[i].pos[1] - 136.0f * w) * K43;
        }
        /* mode == 0: leave full-screen solid clear/fade untouched */
    }
}

static int is_bg_tile(float x0, float y0, float x1, float y1) {
    const float w = x1 - x0, h = y1 - y0;
    /* Strip tile: 256x32 or 256x16 aligned to x in {0, 256} and y = 32k */
    if ((fabsf(x0) < 0.5f || fabsf(x0 - 256.0f) < 0.5f) && fabsf(w - 256.0f) < 1.0f &&
        y0 >= -0.5f && fabsf(fmodf(y0 + 0.25f, 32.0f) - 0.25f) < 1.0f &&
        (fabsf(h - 32.0f) < 1.0f || fabsf(h - 16.0f) < 1.0f)) return 1;
    /* Grid tile: 64x64 aligned to x = 64k, y = 64k (32-wide right edge at 448, 16-tall bottom edge at 256) */
    if (x0 >= -0.5f && y0 >= -0.5f &&
        fabsf(fmodf(x0 + 0.25f, 64.0f) - 0.25f) < 1.0f &&
        fabsf(fmodf(y0 + 0.25f, 64.0f) - 0.25f) < 1.0f &&
        (fabsf(w - 64.0f) < 1.0f || (fabsf(x0 - 448.0f) < 1.0f && fabsf(w - 32.0f) < 1.0f)) &&
        (fabsf(h - 64.0f) < 1.0f || (fabsf(y0 - 256.0f) < 1.0f && fabsf(h - 16.0f) < 1.0f))) return 1;
    return 0;
}

static void build_43(frame *f) {
    if (!f || !f->vertices || f->buffer43) return;
    if (!f->v43) {
        f->v43 = malloc((size_t)f->vertices * sizeof *f->v43);
        if (!f->v43) return;
        memcpy(f->v43, f->v, (size_t)f->vertices * sizeof *f->v43);

        typedef struct { float x0, y0, x1, y1; uint8_t valid, flat, mode; } b43_info;
        static b43_info *info;
        static int info_cap;
        if (f->count > info_cap) {
            info_cap = f->count + 256;
            if (!(info = realloc(info, (size_t)info_cap * sizeof *info))) abort();
        }
        const int in_song = stage_where() == AT_SONG;
        for (int i = 0; i < f->count; i++) {
            const draw *d = &f->draws[i];
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            int valid = 0;
            for (int k = 0; k < d->count; k++) {
                const vertex *vv = &f->v[d->first + k];
                if (vv->pos[3] <= 1e-4f) continue;
                const float x = vv->pos[0] / vv->pos[3], y = vv->pos[1] / vv->pos[3];
                if (x < x0) x0 = x; if (x > x1) x1 = x;
                if (y < y0) y0 = y; if (y > y1) y1 = y;
                valid = 1;
            }
            const int flat = d->through || is_flat(f, d);
            uint8_t mode = 4; /* default: centered Vert+ */
            if (valid && flat) {
                if (!d->picture && x0 <= 2.0f && x1 >= 478.0f && y0 <= 2.0f && y1 >= 270.0f) {
                    mode = 0; /* full-screen solid clear/fade */
                } else if (d->picture && x0 <= 4.0f && x1 >= 476.0f && y0 <= 4.0f && y1 >= 268.0f &&
                           d->scissor[1] <= 4 && d->scissor[3] >= 268) {
                    mode = 1; /* full-screen 2D textured background (single quad) */
                } else if (y0 >= -12.0f && x0 >= 280.0f && d->scissor[3] >= 268 &&
                           (y1 <= 40.0f || (y1 <= 56.0f && (x1 - x0) <= 34.0f && (y1 - y0) <= 44.0f && x0 >= 330.0f))) {
                    mode = 2; /* top-right HUD hint bar (all icons + text + orange tab together) */
                } else if (in_song && y0 >= 236.0f && y1 <= 278.0f && d->scissor[1] <= 4) {
                    mode = 3; /* bottom-edge HUD bar during gameplay */
                }
            }
            info[i] = (b43_info){ x0, y0, x1, y1, (uint8_t)valid, (uint8_t)flat, mode };
        }
        /* Detect full-screen 2D backgrounds sliced into grid-aligned 256x32 strips or 64x64 tiles. */
        for (int i = 0; i < f->count; ) {
            const draw *d = &f->draws[i];
            const b43_info *bi = &info[i];
            if (!bi->valid || !bi->flat || !d->picture || d->scissor[1] > 4 || d->scissor[3] < 268 ||
                !is_bg_tile(bi->x0, bi->y0, bi->x1, bi->y1)) {
                i++;
                continue;
            }
            int j = i;
            float ux0 = bi->x0, uy0 = bi->y0, ux1 = bi->x1, uy1 = bi->y1;
            while (j < f->count) {
                const draw *dj = &f->draws[j];
                const b43_info *bj = &info[j];
                if (!bj->valid || !bj->flat || !dj->picture || dj->scissor[1] > 4 || dj->scissor[3] < 268 ||
                    dj->blend != d->blend || !is_bg_tile(bj->x0, bj->y0, bj->x1, bj->y1)) break;
                if (bj->x0 < ux0) ux0 = bj->x0; if (bj->x1 > ux1) ux1 = bj->x1;
                if (bj->y0 < uy0) uy0 = bj->y0; if (bj->y1 > uy1) uy1 = bj->y1;
                j++;
            }
            if (j - i >= 2 && ux0 <= 4.0f && ux1 >= 476.0f && uy0 <= 4.0f && uy1 >= 268.0f) {
                for (int k = i; k < j; k++) info[k].mode = 1;
            }
            i = j > i ? j : i + 1;
        }
        for (int i = 0; i < f->count; i++) {
            const draw *d = &f->draws[i];
            transform_43(f->v43 + d->first, d->count, info[i].mode);
            if (d->apart >= 0) transform_43(f->v43 + d->apart, d->count, info[i].mode);
        }
    }
    f->buffer43 = gpu_vertices_new(f->v43, f->vertices);
}

static void lay_out(gpu_picture *p, frame *f, frame *from, float t, double when, const double at[4], int filter, int aspect43) {
    static gpu_draw *draws;
    static int room;
    if (!f->vertices) return;
    if (f->count > room && !(draws = realloc(draws, (size_t)(room = f->count + 1024) * sizeof *draws))) abort();
    if (aspect43) {
        build_43(f);
        if (from && from->vertices) build_43(from);
        if (!f->buffer43) return;
    } else {
        if (!f->buffer) f->buffer = gpu_vertices_new(f->v, f->vertices);
        if (from && !from->buffer && from->vertices) from->buffer = gpu_vertices_new(from->v, from->vertices);
        if (!f->buffer) return;
    }
    const vertex *verts = aspect43 ? f->v43 : f->v;
    p->now = aspect43 ? f->buffer43 : f->buffer;
    p->before = aspect43 ? (from && from->buffer43 ? from->buffer43 : f->buffer43) : (from && from->buffer ? from->buffer : f->buffer);
    p->draws = draws;
    float ft_scale = g_ft_scale;
    if (p->ft_on) {
        if (f->vertices > g_ft_normal_cap) {
            g_ft_normal_cap = f->vertices + 2048;
            if (!(g_ft_normals = realloc(g_ft_normals, (size_t)g_ft_normal_cap * sizeof *g_ft_normals))) abort();
        }
        if (f->count > g_ft_draw_cap) {
            g_ft_draw_cap = f->count + 256;
            if (!(g_ft_areas = realloc(g_ft_areas, (size_t)g_ft_draw_cap * sizeof *g_ft_areas))) abort();
            if (!(g_ft_3d_tris = realloc(g_ft_3d_tris, (size_t)g_ft_draw_cap * sizeof *g_ft_3d_tris))) abort();
        }
        p->ft_normals = g_ft_normals;
        p->ft_normal_count = f->vertices;
        ft_fit_depth_proj(verts, f->vertices, p->ft_proj);
        int scan_prev_tris = 0;
        for (int i = 0; i < f->count; i++) {
            const draw *d = &f->draws[i];
            float area = 0.0f;
            int tris_3d = 0;
            ft_compute_normals(verts, d->first, d->count, p->ft_proj, g_ft_normals + d->first, &area, &tris_3d);
            g_ft_areas[i] = area;
            g_ft_3d_tris[i] = tris_3d;
            const int tris = d->count / 3;
            if (!d->through && tris_3d > 0 && (d->depth & DEPTH_WRITE) != 0) {
                if (tris == 0x10 && scan_prev_tris == 0x4E && area > 1e-6f) {
                    ft_scale = 0.0128f / area;
                    g_ft_scale = ft_scale;
                }
                scan_prev_tris = tris;
            }
        }
    }
    const double sx = at[2] / W, sy = at[3] / H;
    float tick;
    const int music = notes_tick(when, &tick);
    int prev_tris = 0;
    const int ft_debug = p->ft_on && getenv("MEGPOID_FT_DEBUG") != NULL;
    for (int i = 0; i < f->count; i++) {
        const draw *d = &f->draws[i];
        const double sy0 = aspect43 && d->scissor[1] > 0 ? 136.0 + (d->scissor[1] - 136.0) * K43 : (double)d->scissor[1];
        const double sy1 = aspect43 && d->scissor[3] < H ? 136.0 + (d->scissor[3] - 136.0) * K43 : fmin(H, (double)d->scissor[3]);
        const int x0 = (int)fmax(0, floor(at[0] + d->scissor[0] * sx + 0.5)), x1 = (int)fmin(p->tw, floor(at[0] + fmin(W, d->scissor[2]) * sx + 0.5));
        const int y0 = (int)fmax(0, floor(at[1] + sy0 * sy + 0.5)), y1 = (int)fmin(p->th, floor(at[1] + sy1 * sy + 0.5));
        if (x1 <= x0 || y1 <= y0) continue;
        gpu_texture *better = d->picture ? atomic_load(&d->picture->better) : NULL, *tex = better ? better : d->picture ? d->picture->own : NULL;
        const int larger = better ? d->picture->larger : 0;
        if (d->picture && !tex) continue;
        const int icon = music && d->apart >= 0;
        const int moves = !icon && t < 1 && d->was >= 0 && from && (aspect43 ? from->buffer43 : from->buffer);
        const int deep = !d->through && filter > 0, linear = larger || deep, sharp = !larger && deep && filter > 1;
        int ft_part = FT_PART_OTHER;
        float ft_lit = 0.0f, ft_add = 0.0f, ft_dancer = 0.0f, ft_tri = 0.0f;
        if (p->ft_on) {
            ft_classify_draw(d->count, d->through, d->blend, d->blend_colour, d->depth,
                             g_ft_areas[i], g_ft_3d_tris[i], ft_scale, prev_tris,
                             &ft_part, &ft_lit, &ft_add, &ft_dancer, &ft_tri);
            if (!d->through && g_ft_3d_tris[i] > 0 && (d->depth & DEPTH_WRITE) != 0)
                prev_tris = d->count / 3;
            if (ft_debug && (ft_part == FT_PART_IRIS || ft_part == FT_PART_BROW || (d->count / 3) == 0x10 || (d->count / 3) == 0x4E)) {
                float umin = 1e9f, umax = -1e9f, vmin = 1e9f, vmax = -1e9f;
                for (int k = 0; k < d->count; k++) {
                    const float u = verts[d->first + k].uv[0], vv = verts[d->first + k].uv[1];
                    if (u < umin) umin = u; if (u > umax) umax = u;
                    if (vv < vmin) vmin = vv; if (vv > vmax) vmax = vv;
                }
                static int dbg_n;
                if (dbg_n++ < 60)
                    fprintf(stderr, "FT draw[%d] tris=0x%X 3d=%d part=%d dancer=%.2f area=%.6f scale=%.4f tri_sz=%.5f proj=(%.4f,%.4f,%.4f,%.4f) uv=[%.1f..%.1f, %.1f..%.1f] blend=0x%x\n",
                            i, d->count / 3, g_ft_3d_tris[i], ft_part, ft_dancer, g_ft_areas[i], ft_scale, ft_tri,
                            p->ft_proj[0], p->ft_proj[1], p->ft_proj[2], p->ft_proj[3],
                            umin, umax, vmin, vmax, d->blend);
            }
        }
        gpu_draw *g = &draws[p->count++];
        *g = (gpu_draw){ .first = d->first, .count = d->count, .was = moves ? d->was : -1, .m = { t, moves, moves && d->was_uv, 0 }, .s = d->s,
                         .blend = d->blend, .constant = d->blend_colour, .depth = d->depth, .texture = tex,
                         .cull = d->cull == PSP_CULL_NONE ? CULL_NONE : d->cull == PSP_CULL_CW ? CULL_CLOCKWISE : CULL_COUNTER,
                         .look = !tex ? LOOK_PLAIN : d->smooth && !larger && at[3] > H ? LOOK_SMOOTH : d->piece ? LOOK_PIECE : LOOK_TEXTURE,
                         .sampler = (uint8_t)((d->clamp_u ? SAMPLE_CLAMP_U : 0) | (d->clamp_v ? SAMPLE_CLAMP_V : 0) | (linear || !d->nearest_min ? SAMPLE_MIN : 0) |
                                              (linear || !d->nearest_mag ? SAMPLE_MAG : 0) | (linear ? SAMPLE_MIPS : 0) | (sharp ? SAMPLE_SHARP : 0)),
                         .cut = { x0, y0, x1 - x0, y1 - y0 },
                         .ft_part = ft_part, .ft_lit = ft_lit, .ft_additive = ft_add, .ft_dancer = ft_dancer, .ft_tri_size = ft_tri };
        if (icon && g_icon_log) {
            const vertex *a = &verts[d->first], *b = &verts[d->first + d->count - 1];
            const float x0 = a->pos[0] / a->pos[3], x1 = b->pos[0] / b->pos[3], shift = (d->tick - tick) * d->per_tick;
            fprintf(g_icon_log, "%.6f %.6f %.3f %.3f %.3f %.3f %.6f\n", when, now_seconds(), d->tick, tick, (x0 + x1) / 2, shift, d->per_tick);
        }
        /* As many times that pixel as the music has gone on since the game placed it. */
        if (icon) { g->was = d->apart; g->same = 1; g->m = (moved){ 1 + (d->tick - tick) * d->per_tick, 1, 0, 0 }; }
        g->s.edge = larger ? 0.5f / (float)larger : 0.5f;
        /* In Future Tone mode, PART_BROW draws both eyebrow and eye-white passes (matches FUN_1d23d4e20). */
        if (p->ft_on && ft_part == FT_PART_BROW && p->count < room + 1024) {
            if (p->count >= room && !(draws = realloc(draws, (size_t)(room = p->count + 1024) * sizeof *draws))) abort();
            p->draws = draws;
            gpu_draw *g2 = &draws[p->count];
            *g2 = draws[p->count - 1];
            g2->ft_part = FT_PART_EYE_WHITE;
            p->count++;
        }
    }
}

static void clip_rect(float r[4], double x, double y, double rw, double rh, int w, int h) {
    r[0] = (float)(x / w * 2 - 1);
    r[1] = (float)(1 - y / h * 2);
    r[2] = (float)((x + rw) / w * 2 - 1);
    r[3] = (float)(1 - (y + rh) / h * 2);
}

static pthread_mutex_t g_drawing = PTHREAD_MUTEX_INITIALIZER;   /* gpu.h: one thread at a time */

static render_look look_now(void) { return (render_look){ settings_get(SET_RESOLUTION), settings_get(SET_SUPERSAMPLE), settings_get(SET_MSAA), settings_get(SET_FILTER) }; }

/* One picture of the window's: the frame `f`, `t` of the way to it, and what lies over it. 0 if it worked. */
static int draw_window(void *out, uint32_t *read, int w, int h, frame *f, float t, double when, render_look look) {
    gpu_picture p = { .w = w, .h = h, .samples = 1 << look.msaa };
    double at[4];
    fit(w, h, at);
    pthread_mutex_lock(&g_drawing);
    while (p.samples > 1 && !gpu_can_sample(p.samples)) p.samples /= 2;

    /* A size of its own needs a picture in between; as sharp as the window does not. */
    const int aspect = settings_get(SET_ASPECT), aspect43 = aspect == 2;
    const int fixed = look.resolution, twice = look.supersample;
    p.between = fixed || twice;
    double iw = fixed ? W * fixed : at[2], ih = fixed ? (aspect43 ? W * fixed * 3.0 / 4.0 : H * fixed) : at[3];
    if (twice) { iw *= 2; ih *= 2; }
    const double large = fmax(iw, ih);
    if (large > 16384) { iw *= 16384 / large; ih *= 16384 / large; }
    p.tw = p.between ? (int)lround(iw) : w;
    p.th = p.between ? (int)lround(ih) : h;
    if (p.between) { p.view[2] = p.tw; p.view[3] = p.th; } else memcpy(p.view, at, sizeof at);
    clip_rect(p.rect, at[0], at[1], at[2], at[3], w, h);
    if (settings_get(SET_FT_SHADER)) {
        p.ft_on = 1;
        p.ft_frame = g_ft_frame++ & 63;
        if (aspect43) {
            ft_proj_for(480.0f / 272.0f, FT_DEFAULTS.fov, p.ft_proj);
            p.ft_proj[1] *= INVK43;
        } else {
            const float asp = p.view[3] > 0 ? (float)(p.view[2] / p.view[3]) : (480.0f / 272.0f);
            ft_proj_for(asp, FT_DEFAULTS.fov, p.ft_proj);
        }
    }
    /* While this is drawn, another picture may take it away from the frame: see take. */
    pthread_mutex_lock(&g_lock);
    frame *from = f ? f->from : NULL;
    frame_keep(from);
    pthread_mutex_unlock(&g_lock);
    if (f) lay_out(&p, f, from, t, when, p.view, look.filter, aspect43);

    p.overs = bars_overs(p.over, GPU_OVERS - OVERLAYS, at, w, h, when);
    artwork *over[OVERLAYS];
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < OVERLAYS; i++) {
        const int *a = g_overlay_at[i];
        if (!(over[i] = art_hold(g_overlay[i])) || !over[i]->own) continue;
        p.over[p.overs].t = over[i]->own;
        clip_rect(p.over[p.overs++].rect, a[0], a[1], a[2], a[3], w, h);
    }
    pthread_mutex_unlock(&g_lock);
    int bad = 0;
    if (out) gpu_draw_window(&p, out); else bad = gpu_draw_off(&p, read);
    pthread_mutex_unlock(&g_drawing);
    frame_drop(from);
    for (int i = 0; i < OVERLAYS; i++) art_drop(over[i]);
    return bad;
}

/* For psprecomp's ge.c: the GE's command to copy a part of a picture, with the last arguments of all the others. */
void render_copy(const uint32_t *last, uint32_t arg) {
    const uint32_t bytes = arg & 1 ? 4 : 2, stride = last[0xB3] & 0x7F8, to_stride = last[0xB5] & 0x7F8;
    const uint32_t from = (last[0xB2] & 0xFFFFF0) | (last[0xB3] << 8 & 0xFF000000u), to = (last[0xB4] & 0xFFFFF0) | (last[0xB5] << 8 & 0xFF000000u);
    const uint32_t x = last[0xEB] & 0x3FF, y = last[0xEB] >> 10 & 0x3FF, to_x = last[0xEC] & 0x3FF, to_y = last[0xEC] >> 10 & 0x3FF;
    const uint32_t w = (last[0xEE] & 0x3FF) + 1, h = (last[0xEE] >> 10 & 0x3FF) + 1;
    target *t = render_ready() && (from & 0x0F000000) == 0x04000000 ? find_target(from) : NULL;
    if (!t) {
        /* What is drawn is in the PSP's memory, or it was never drawn. */
        for (uint32_t i = 0; i < h; i++) {
            const uint8_t *a = psp_mem_ptr(from + ((y + i) * stride + x) * bytes, w * bytes);
            uint8_t *b = psp_mem_ptr(to + ((to_y + i) * to_stride + to_x) * bytes, w * bytes);
            if (a && b) memmove(b, a, w * bytes);
        }
        return;
    }
    forget_copy();
    if (x || y || to_x || to_y || w != W || h != H) return;         /* the game copies whole pictures only */
    gpu_picture p = { .w = W * COPY, .h = H * COPY, .tw = W * COPY, .th = H * COPY, .samples = 1, .view = { 0, 0, W * COPY, H * COPY } };
    pthread_mutex_lock(&g_drawing);
    frame *f = t->f;
    const int had = f->buffer != NULL;
    lay_out(&p, f, NULL, 1, now_seconds(), p.view, settings_get(SET_FILTER), 0);
    gpu_texture *drawn = gpu_draw_texture(&p);
    if (!had && f->buffer) { gpu_vertices_free(f->buffer); f->buffer = NULL; }        /* more is drawn on it yet */
    pthread_mutex_unlock(&g_drawing);
    if (!drawn) return;
    g_copy.addr = to;
    g_copy.stride = to_stride;
    g_copy.bytes = to_stride * H * bytes;
    g_copy.under = under_copy();
    g_copy.as = (texture){ .used = 1, .w = W, .h = H, .fmt = bytes == 4 ? PSP_TPSM_8888 : PSP_TPSM_565, .data_hash = 1, .picture = art_new(NULL) };
    g_copy.as.picture->larger = COPY;
    atomic_store(&g_copy.as.picture->better, drawn);
}

/* The frame for this moment, kept for the caller. */
static frame *take(double when, float *t) {
    const int smooth = pace_between();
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

enum { GAPS = 4096 };
static float g_gap[GAPS];           /* between two pictures, since render_missed was called */
static int g_gaps;

static void present(void *out, int w, int h, double when) {
    float t = 1;
    pace_picture(now_seconds(), g_hidden || settings_get(SET_VSYNC));
    frame *f = take(when, &t);
    draw_window(out, NULL, w, h, f, t, when, look_now());
    frame_drop(f);

    static double before;
    pthread_mutex_lock(&g_lock);
    if (g_gaps < GAPS) g_gap[g_gaps++] = (float)(when - before);
    pthread_mutex_unlock(&g_lock);
    before = when;

    static double since;
    static unsigned drawn, made;
    const double now = now_seconds();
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

unsigned render_missed(double period) {
    unsigned n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_gaps; i++) if (g_gap[i] > period * 1.5) n += (unsigned)lround(g_gap[i] / period) - 1;
    g_gaps = 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

static int by_time(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

int render_measure(const render_look *look, int w, int h, double seconds, double *typical, double *worst) {
    enum { MOST = 600, SKIP = 3 };          /* the first ones make what the others use */
    double took[MOST];
    int n = 0, drawn = 0;
    *typical = *worst = 1;
    for (const double until = now_seconds() + seconds; n < MOST && (now_seconds() < until || n < 4); ) {
        pthread_mutex_lock(&g_lock);
        frame *f = g_waiting ? g_next[g_waiting - 1] : NULL;
        frame_keep(f);
        pthread_mutex_unlock(&g_lock);
        const double from = now_seconds();
        const int bad = draw_window(NULL, NULL, w, h, f, 0.5f, from, *look);
        frame_drop(f);
        if (bad) return 0;
        if (drawn++ >= SKIP) took[n++] = now_seconds() - from;
    }
    qsort(took, (size_t)n, sizeof *took, by_time);
    *typical = took[n * 9 / 10];
    *worst = took[n - 1 - n / 50];          /* but for one in fifty: the system has other things to do, too */
    return 1;
}

int render_ready(void) { return g_art_crew != NULL; }

static void *render_main(void *arg) {
    (void)arg;
    thread_urgent("render");
    double next = 0;
    while (g_hidden) {                 /* for tests, as if there were a display */
        pthread_mutex_lock(&g_lock);
        const int w = g_w, h = g_h;
        pthread_mutex_unlock(&g_lock);
        const double from = now_seconds();
        present(NULL, w, h, from);
        next = fmax(next + 1 / pace_rate(), from);
        sleep_seconds(next - now_seconds());
    }
    gpu_run(present);
    return NULL;
}

/* ---- the interface -------------------------------------------------------- */

uint64_t render_window_flags(void) { return gpu_window_flags(); }

int render_open(struct SDL_Window *window, int hidden, int w, int h) {
    if (gpu_open(window, hidden, g_device_name, sizeof g_device_name) != 0) return -1;
    g_art_crew = crew_new("art", 0);
    g_art_urgent = tally_new();
    g_art_must = tally_new();
    g_hidden = hidden;
    if (getenv("MEGPOID_FRAMES")) g_frame_log = fopen(getenv("MEGPOID_FRAMES"), "w");
    if (getenv("MEGPOID_ROWS")) g_row_log = fopen(getenv("MEGPOID_ROWS"), "w");
    if (getenv("MEGPOID_ICONS")) g_icon_log = fopen(getenv("MEGPOID_ICONS"), "w");
    render_resized(w, h);
    fprintf(stderr, "%s, %dx%d\n", g_device_name, w, h);
    pthread_t thread;
    if (pthread_create(&thread, NULL, render_main, NULL)) return -1;
    pthread_detach(thread);
    return 0;
}

void render_resized(int w, int h) {
    pthread_mutex_lock(&g_lock);
    g_w = w > 0 ? w : 1;
    g_h = h > 0 ? h : 1;
    pthread_mutex_unlock(&g_lock);
    if (!g_hidden) gpu_resized(g_w, g_h);
}

void render_overlay(int slot, const uint32_t *px, int x, int y, int w, int h) {
    artwork *p = px && w > 0 && h > 0 ? art_new(gpu_texture_new(px, w, h, 0, 1)) : NULL;
    const int at[4] = { x, y, w, h };
    pthread_mutex_lock(&g_lock);
    artwork *old = g_overlay[slot];
    g_overlay[slot] = p;
    memcpy(g_overlay_at[slot], at, sizeof at);
    pthread_mutex_unlock(&g_lock);
    art_drop(old);
}

uint32_t *render_read(int *w, int *h) {
    const char *way = getenv("MEGPOID_SHOT_AT");     /* for tests: how far between two frames */
    pthread_mutex_lock(&g_lock);
    frame *f = g_waiting ? g_next[g_waiting - 1] : NULL;
    frame_keep(f);
    *w = g_w;
    *h = g_h;
    pthread_mutex_unlock(&g_lock);
    uint32_t *px = calloc((size_t)*w * (size_t)*h, 4);
    if (px) draw_window(NULL, px, *w, *h, f, way ? strtof(way, NULL) : 1, now_seconds(), look_now());
    frame_drop(f);
    return px;
}

double gpu_steady(double now, double period) {
    static double at;
    const double steps = fmax(1, round((now - at) / period)), due = at + steps * period, off = now - due;
    at = steps > 8 || fabs(off) > period * 0.45 ? now : due + off * 0.05;
    return at;
}

/* For interfaces that make no smaller pictures by themselves: each pixel is the middle of four. */
void gpu_halve(const uint32_t *px, int w, int h, uint32_t *half) {
    const int hw = w > 1 ? w / 2 : 1, hh = h > 1 ? h / 2 : 1;
    for (int y = 0; y < hh; y++) {
        const uint32_t *a = px + (size_t)y * 2 * (size_t)w, *b = h > 1 ? a + w : a;
        for (int x = 0; x < hw; x++) {
            const int l = x * 2, r = w > 1 ? l + 1 : l;
            const uint32_t p[4] = { a[l], a[r], b[l], b[r] };
            uint32_t lo = 0x00020002, hi = 0x00020002;
            for (int i = 0; i < 4; i++) { lo += p[i] & 0x00FF00FF; hi += p[i] >> 8 & 0x00FF00FF; }
            *half++ = (lo >> 2 & 0x00FF00FF) | (hi >> 2 & 0x00FF00FF) << 8;
        }
    }
}

static int  ge_init(int w, int h) { (void)w; (void)h; return 0; }
static int  ge_thread_init(void) { return 0; }
static void ge_noop(void) { }
static void ge_set_target(uint32_t addr, uint32_t stride, int fmt) { (void)stride; (void)fmt; g_target_addr = addr; }

/* psprecomp knows its hardware renderer by this name. */
const psp_render_backend psp_render_gl = {
    "gl", ge_init, ge_noop, ge_set_target, ge_draw, ge_noop, ge_noop, ge_thread_init, ge_flip, NULL
};
