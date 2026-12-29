/* What render.c wants of a graphics interface: gpu_metal.m, gpu_d3d11.c or gpu_sdl.c, which is Vulkan. All of them
 * draw the same picture. Clip space is y up, the pixels of a texture and of the window y down. */
#ifndef MEGPOID_GPU_H
#define MEGPOID_GPU_H

#include <stdint.h>

struct SDL_Window;
typedef struct gpu_texture gpu_texture;
typedef struct gpu_vertices gpu_vertices;

/* Shaders have these too, with the same names. */
typedef struct { float pos[4], piece[4], uv[2]; uint32_t rgba; } vertex;
typedef struct { float t; int pos, uv, pad; } moved;
typedef struct { float env[3]; int func; float sfix[3]; int talpha; float uvscale[2]; int twice, afunc, aref, amask; float edge; int pad; } state;

enum { LOOK_PLAIN, LOOK_TEXTURE, LOOK_PIECE, LOOK_SMOOTH, LOOKS };      /* LOOK_SMOOTH is a piece, too */
enum { SAMPLE_CLAMP_U = 1, SAMPLE_CLAMP_V = 2, SAMPLE_MIN = 4, SAMPLE_MAG = 8, SAMPLE_MIPS = 16, SAMPLE_SHARP = 32, SAMPLERS = 64 };
enum { BLEND_RGB = 1, BLEND_ALPHA = 2, BLEND_ON = 4 };          /* what is written, and then: source << 4, destination << 8, operation << 12 */
enum { DEPTH_WRITE = 8, DEPTHS = 16 };                          /* and the PSP's comparison: never, always, ==, !=, <, <=, >, >= */
enum { CULL_NONE, CULL_CLOCKWISE, CULL_COUNTER };               /* which of them is not drawn, as seen on the screen */

typedef struct {
    int first, count, was, same;            /* vertices, and where those it moves from are, or -1: in `before`, or in `now` if `same` */
    moved m;
    state s;
    uint32_t blend, constant;               /* 0xBBGGRR */
    uint8_t look, depth, cull, sampler;
    gpu_texture *texture;                   /* unless LOOK_PLAIN */
    int cut[4];                             /* scissor: x, y, w, h */
    int ft_part;                            /* FT_PART_* when gpu_picture.ft_on */
    float ft_lit, ft_additive, ft_dancer, ft_tri_size;
} gpu_draw;

enum { GPU_OVERS = 480 };
typedef struct { gpu_texture *t; float rect[4]; } gpu_over;     /* left, top, right and bottom in clip space */

typedef struct {
    int w, h;                               /* the window's */
    int tw, th, samples;                    /* of what the game is drawn on. Cleared to black, its depth to 0 */
    int between;                            /* that is a picture of its own, shown at `rect`; else it is the window */
    float rect[4];
    double view[4];                         /* viewport on it: x, y, w, h; depth 0 to 1, and what is beyond is clamped */
    gpu_vertices *now, *before;             /* NULL if nothing is drawn */
    const gpu_draw *draws;
    int count;
    gpu_over over[GPU_OVERS];                       /* premultiplied */
    int overs;
    int ft_on;                              /* non-zero: run Project Diva Future Tone shader pipeline */
    float ft_proj[4];                       /* 1/P00, 1/P11, A, B */
    int ft_frame;                           /* noise frame counter (0..63) */
    const float (*ft_normals)[3];           /* optional smooth view-space normals (one per vertex in `now`) */
    int ft_normal_count;
} gpu_picture;

/* What SDL_CreateWindow is to be told. */
uint64_t gpu_window_flags(void);
/* On the main thread. 0 if it worked; `name` is of the device. */
int  gpu_open(struct SDL_Window *window, int hidden, char *name, int size);

/* 0xAABBGGRR, or 0xAARRGGBB if `bgra`. Any thread. What is freed may still be in use by the GPU. */
gpu_texture *gpu_texture_new(const uint32_t *px, int w, int h, int mips, int bgra);
void gpu_texture_free(gpu_texture *t);

/* From here on one thread at a time. */
int  gpu_can_sample(int samples);
gpu_vertices *gpu_vertices_new(const vertex *v, int n);
void gpu_vertices_free(gpu_vertices *v);
/* Draws it for nobody; into `read`, 0xAABBGGRR, unless that is NULL. 0 if it worked. */
int  gpu_draw_off(const gpu_picture *p, uint32_t *read);
/* Draws it into a texture of its own, w by h, without waiting for it: for a picture that is part of the next. Or NULL. */
gpu_texture *gpu_draw_texture(const gpu_picture *p);
/* Shows it: only inside of what gpu_run calls. */
void gpu_draw_window(const gpu_picture *p, void *out);
/* Never comes back: calls `present` whenever the window wants a picture w by h, that is seen at `when`. */
void gpu_run(void (*present)(void *out, int w, int h, double when));
/* The window's size in pixels is another. Any thread. */
void gpu_resized(int w, int h);

/* `now`, without the jitter of the thread that asks, for pictures that follow each other every `period` seconds. */
double gpu_steady(double now, double period);

/* The next smaller mip level of w by h pixels, for interfaces that make none. */
void gpu_halve(const uint32_t *px, int w, int h, uint32_t *half);

#endif
