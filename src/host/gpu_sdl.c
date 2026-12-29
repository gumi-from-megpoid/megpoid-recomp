/* gpu.h by way of SDL's GPU interface, which is Vulkan here. */
#include "gpu.h"
#include "ftshader.h"
#include "pace.h"
#include "settings.h"
#include "shaders_spv.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

struct gpu_texture { SDL_GPUTexture *t; };
struct gpu_vertices { SDL_GPUBuffer *b; };

static SDL_GPUDevice *g_device;
static SDL_Window *g_window;
static SDL_GPUTextureFormat g_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, g_depth_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
static int g_clamps, g_aniso;               /* what the device has */
static SDL_GPUShader *g_game_vert, *g_game_frag[LOOKS], *g_flat_vert, *g_flat_frag[2];
static SDL_GPUShader *g_ft_vert, *g_ft_frag[3], *g_ft_full_vert, *g_ft_bright_frag, *g_ft_down_frag, *g_ft_up_frag, *g_ft_tone_frag;
static SDL_GPUSampler *g_flat_sampler;

uint64_t gpu_window_flags(void) { return SDL_WINDOW_VULKAN; }

static SDL_GPUShader *shader(const uint32_t *code, size_t bytes, int fragment, int samplers, int uniforms) {
    SDL_GPUShader *s = SDL_CreateGPUShader(g_device, &(SDL_GPUShaderCreateInfo){
        .code = (const Uint8 *)code, .code_size = bytes, .entrypoint = "main", .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        .num_samplers = (Uint32)samplers, .num_uniform_buffers = (Uint32)uniforms });
    if (!s) fprintf(stderr, "vulkan: %s\n", SDL_GetError());
    return s;
}
#define SHADER(code, fragment, samplers, uniforms) shader(code, sizeof code, fragment, samplers, uniforms)

static SDL_GPUDevice *device(int clamps, int aniso) {
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetStringProperty(p, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, getenv("MEGPOID_GPU_DEBUG") != NULL);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_VERBOSE_BOOLEAN, getenv("MEGPOID_GPU_DEBUG") != NULL);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, clamps);
    SDL_SetBooleanProperty(p, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, aniso);
    SDL_GPUDevice *d = SDL_CreateGPUDeviceWithProperties(p);
    SDL_DestroyProperties(p);
    if (d) { g_clamps = clamps; g_aniso = aniso; }
    return d;
}

int gpu_open(SDL_Window *window, int hidden, char *name, int size) {
    for (int i = 3; i >= 0 && !g_device; i--) g_device = device(i & 1, i >> 1);
    if (!g_device) { fprintf(stderr, "vulkan: %s\n", SDL_GetError()); return -1; }
    if (!hidden) {
        if (!SDL_ClaimWindowForGPUDevice(g_device, window)) { fprintf(stderr, "vulkan: %s\n", SDL_GetError()); return -1; }
        g_window = window;
        g_format = SDL_GetGPUSwapchainTextureFormat(g_device, window);
    }
    const SDL_GPUTextureFormat DEPTH[] = { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D16_UNORM };
    for (size_t i = SDL_arraysize(DEPTH); i--; )
        if (SDL_GPUTextureSupportsFormat(g_device, DEPTH[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) g_depth_format = DEPTH[i];
    g_game_vert = SHADER(GAME_VERT, 0, 0, 1);
    g_game_frag[0] = SHADER(GAME_FRAG0, 1, 0, 1);
    g_game_frag[1] = SHADER(GAME_FRAG1, 1, 1, 1);
    g_game_frag[2] = SHADER(GAME_FRAG2, 1, 1, 1);
    g_game_frag[3] = SHADER(GAME_FRAG3, 1, 1, 1);
    g_flat_vert = SHADER(FLAT_VERT, 0, 0, 1);
    g_flat_frag[0] = SHADER(FLAT_FRAG0, 1, 1, 0);
    g_flat_frag[1] = SHADER(FLAT_FRAG1, 1, 1, 0);
    g_ft_vert = SHADER(FT_SURF_VERT, 0, 0, 1);
    g_ft_frag[0] = SHADER(FT_SURF_FRAG0, 1, 0, 1);
    g_ft_frag[1] = SHADER(FT_SURF_FRAG1, 1, 1, 1);
    g_ft_frag[2] = SHADER(FT_SURF_FRAG2, 1, 1, 1);
    g_ft_full_vert = SHADER(FT_FULL_VERT, 0, 0, 0);
    g_ft_bright_frag = SHADER(FT_BRIGHT_FRAG, 1, 2, 1);
    g_ft_down_frag = SHADER(FT_DOWN_FRAG, 1, 1, 1);
    g_ft_up_frag = SHADER(FT_UP_FRAG, 1, 1, 1);
    g_ft_tone_frag = SHADER(FT_TONE_FRAG, 1, 2, 1);
    g_flat_sampler = SDL_CreateGPUSampler(g_device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
    if (!g_game_vert || !g_game_frag[0] || !g_game_frag[1] || !g_game_frag[2] || !g_game_frag[3] || !g_flat_vert || !g_flat_frag[0] || !g_flat_frag[1] || !g_flat_sampler) return -1;
    const char *what = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(g_device), SDL_PROP_GPU_DEVICE_NAME_STRING, "?");
    snprintf(name, (size_t)size, "Vulkan, %s", what);
    return 0;
}

/* ---- what is given to the GPU ---------------------------------------------------- */

gpu_texture *gpu_texture_new(const uint32_t *px, int w, int h, int mips, int bgra) {
    Uint32 levels = 1;
    while (mips && (w >> levels || h >> levels)) levels++;
    const Uint32 bytes = (Uint32)w * (Uint32)h * 4;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(g_device, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = bgra ? SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
        .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = levels });
    SDL_GPUTransferBuffer *b = t ? SDL_CreateGPUTransferBuffer(g_device, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0 }) : NULL;
    void *to = b ? SDL_MapGPUTransferBuffer(g_device, b, false) : NULL;
    SDL_GPUCommandBuffer *c = to ? SDL_AcquireGPUCommandBuffer(g_device) : NULL;
    gpu_texture *g = c ? malloc(sizeof *g) : NULL;
    if (!g) {
        fprintf(stderr, "vulkan: %s\n", SDL_GetError());
        if (b) SDL_ReleaseGPUTransferBuffer(g_device, b);
        if (t) SDL_ReleaseGPUTexture(g_device, t);
        return NULL;
    }
    memcpy(to, px, bytes);
    SDL_UnmapGPUTransferBuffer(g_device, b);
    SDL_GPUCopyPass *p = SDL_BeginGPUCopyPass(c);
    SDL_UploadToGPUTexture(p, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = b, .pixels_per_row = (Uint32)w, .rows_per_layer = (Uint32)h },
                           &(SDL_GPUTextureRegion){ .texture = t, .w = (Uint32)w, .h = (Uint32)h, .d = 1 }, false);
    SDL_EndGPUCopyPass(p);
    if (levels > 1) SDL_GenerateMipmapsForGPUTexture(c, t);
    SDL_SubmitGPUCommandBuffer(c);
    SDL_ReleaseGPUTransferBuffer(g_device, b);
    g->t = t;
    return g;
}

void gpu_texture_free(gpu_texture *t) { SDL_ReleaseGPUTexture(g_device, t->t); free(t); }

static SDL_GPUSampleCount samples_of(int n) { return n >= 8 ? SDL_GPU_SAMPLECOUNT_8 : n >= 4 ? SDL_GPU_SAMPLECOUNT_4 : n >= 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1; }

int gpu_can_sample(int n) {
    return SDL_GPUTextureSupportsSampleCount(g_device, g_format, samples_of(n)) && SDL_GPUTextureSupportsSampleCount(g_device, g_depth_format, samples_of(n));
}

gpu_vertices *gpu_vertices_new(const vertex *v, int n) {
    static SDL_GPUTransferBuffer *by;
    static Uint32 room;
    const Uint32 bytes = (Uint32)((size_t)n * sizeof *v);
    if (bytes > room) {
        if (by) SDL_ReleaseGPUTransferBuffer(g_device, by);
        room = bytes * 2;
        by = SDL_CreateGPUTransferBuffer(g_device, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, room, 0 });
    }
    void *to = by ? SDL_MapGPUTransferBuffer(g_device, by, true) : NULL;
    if (!to) { room = 0; by = NULL; return NULL; }
    memcpy(to, v, bytes);
    SDL_UnmapGPUTransferBuffer(g_device, by);
    SDL_GPUBuffer *b = SDL_CreateGPUBuffer(g_device, &(SDL_GPUBufferCreateInfo){ SDL_GPU_BUFFERUSAGE_VERTEX, bytes, 0 });
    SDL_GPUCommandBuffer *c = b ? SDL_AcquireGPUCommandBuffer(g_device) : NULL;
    gpu_vertices *g = c ? malloc(sizeof *g) : NULL;
    if (!g) { if (b) SDL_ReleaseGPUBuffer(g_device, b); return NULL; }
    SDL_GPUCopyPass *p = SDL_BeginGPUCopyPass(c);
    SDL_UploadToGPUBuffer(p, &(SDL_GPUTransferBufferLocation){ by, 0 }, &(SDL_GPUBufferRegion){ b, 0, bytes }, false);
    SDL_EndGPUCopyPass(p);
    SDL_SubmitGPUCommandBuffer(c);
    g->b = b;
    return g;
}

void gpu_vertices_free(gpu_vertices *v) { SDL_ReleaseGPUBuffer(g_device, v->b); free(v); }

/* ---- what is made once and kept -------------------------------------------------- */

static SDL_GPUGraphicsPipeline *game_pipeline(const gpu_draw *d, int samples) {
    static struct { uint64_t key; SDL_GPUGraphicsPipeline *p; } *made;
    static int count, room, last;
    const uint64_t key = d->blend | (uint64_t)d->look << 32 | (uint64_t)samples << 40 | (uint64_t)d->depth << 48 | (uint64_t)d->cull << 56;
    if (last < count && made[last].key == key) return made[last].p;
    for (int i = 0; i < count; i++) if (made[i].key == key) return made[last = i].p;
    /* Codes 6 to 9 are of twice the alpha, which there is no factor for. The game uses none. */
    static const SDL_GPUBlendFactor SRC[16] = {
        SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_CONSTANT_COLOR };
    static const SDL_GPUBlendFactor DST[16] = {
        SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_CONSTANT_COLOR };
    static const SDL_GPUBlendOp OP[16] = { SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT, SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX, SDL_GPU_BLENDOP_ADD };
    static const SDL_GPUCompareOp FUNC[8] = { SDL_GPU_COMPAREOP_NEVER, SDL_GPU_COMPAREOP_ALWAYS, SDL_GPU_COMPAREOP_EQUAL, SDL_GPU_COMPAREOP_NOT_EQUAL,
                                              SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_LESS_OR_EQUAL, SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_GREATER_OR_EQUAL };
    const SDL_GPUVertexAttribute at[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, pos) }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, piece) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(vertex, uv) }, { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(vertex, rgba) },
        { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, pos) }, { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(vertex, uv) } };
    const SDL_GPUVertexBufferDescription from[2] = { { .slot = 0, .pitch = sizeof(vertex) }, { .slot = 1, .pitch = sizeof(vertex) } };
    const int on = (d->blend & BLEND_ON) != 0;
    const SDL_GPUColorTargetDescription to = { .format = g_format, .blend_state = {
        .enable_blend = on, .enable_color_write_mask = true,
        .color_write_mask = (SDL_GPUColorComponentFlags)((d->blend & BLEND_RGB ? SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B : 0) | (d->blend & BLEND_ALPHA ? SDL_GPU_COLORCOMPONENT_A : 0)),
        .src_color_blendfactor = on ? SRC[d->blend >> 4 & 15] : SDL_GPU_BLENDFACTOR_ONE, .dst_color_blendfactor = on ? DST[d->blend >> 8 & 15] : SDL_GPU_BLENDFACTOR_ZERO,
        .color_blend_op = on ? OP[d->blend >> 12 & 15] : SDL_GPU_BLENDOP_ADD,
        .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO, .alpha_blend_op = SDL_GPU_BLENDOP_ADD } };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(g_device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = g_game_vert, .fragment_shader = g_game_frag[d->look],
        .vertex_input_state = { from, 2, at, SDL_arraysize(at) }, .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = d->cull == CULL_NONE ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK,
                              .front_face = d->cull == CULL_CLOCKWISE ? SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE : SDL_GPU_FRONTFACE_CLOCKWISE, .enable_depth_clip = !g_clamps },
        .multisample_state = { .sample_count = samples_of(samples) },
        .depth_stencil_state = { .compare_op = FUNC[d->depth & 7], .enable_depth_test = true, .enable_depth_write = (d->depth & DEPTH_WRITE) != 0 },
        .target_info = { &to, 1, g_depth_format, true } });
    if (!p) { fprintf(stderr, "vulkan: no pipeline: %s\n", SDL_GetError()); return NULL; }
    if (count == room && !(made = realloc(made, (size_t)(room = room ? room * 2 : 64) * sizeof *made))) abort();
    made[last = count].key = key;
    made[count++].p = p;
    return p;
}

static SDL_GPUGraphicsPipeline *flat_pipeline(int solid) {
    static SDL_GPUGraphicsPipeline *made[2];
    if (made[solid]) return made[solid];
    const SDL_GPUColorTargetDescription to = { .format = g_format, .blend_state = { .enable_blend = !solid,
        .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, .color_blend_op = SDL_GPU_BLENDOP_ADD,
        .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, .alpha_blend_op = SDL_GPU_BLENDOP_ADD } };
    made[solid] = SDL_CreateGPUGraphicsPipeline(g_device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = g_flat_vert, .fragment_shader = g_flat_frag[solid], .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
        .rasterizer_state = { .enable_depth_clip = true }, .target_info = { &to, 1, SDL_GPU_TEXTUREFORMAT_INVALID, false } });
    if (!made[solid]) fprintf(stderr, "vulkan: %s\n", SDL_GetError());
    return made[solid];
}

static SDL_GPUSampler *sampler(int key) {
    static SDL_GPUSampler *made[SAMPLERS];
    if (made[key]) return made[key];
    return made[key] = SDL_CreateGPUSampler(g_device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = key & SAMPLE_MIN ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST, .mag_filter = key & SAMPLE_MAG ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = key & SAMPLE_MIPS ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = key & SAMPLE_CLAMP_U ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_v = key & SAMPLE_CLAMP_V ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .enable_anisotropy = key & SAMPLE_SHARP && g_aniso, .max_anisotropy = 16,
        .max_lod = key & SAMPLE_MIPS ? 1000.0f : 0.25f });      /* at 0 there would be no filter for smaller ones */
}

typedef struct { SDL_GPUTexture *t; int w, h, samples; } target;

static SDL_GPUTexture *fitting(target *t, int w, int h, int samples, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
    if (t->t && t->w == w && t->h == h && t->samples == samples) return t->t;
    if (t->t) SDL_ReleaseGPUTexture(g_device, t->t);
    *t = (target){ SDL_CreateGPUTexture(g_device, &(SDL_GPUTextureCreateInfo){ .type = SDL_GPU_TEXTURETYPE_2D, .format = format, .usage = usage, .width = (Uint32)w,
                       .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = samples_of(samples) }), w, h, samples };
    if (!t->t) fprintf(stderr, "vulkan: %s\n", SDL_GetError());
    return t->t;
}

/* ---- drawing --------------------------------------------------------------------- */

static void encode_draws(SDL_GPUCommandBuffer *c, SDL_GPURenderPass *e, const gpu_picture *p) {
    SDL_SetGPUViewport(e, &(SDL_GPUViewport){ (float)p->view[0], (float)p->view[1], (float)p->view[2], (float)p->view[3], 0, 1 });
    SDL_GPUGraphicsPipeline *bound = NULL;
    const gpu_texture *shown = NULL;
    const state *said = NULL;
    const moved *way = NULL;
    const int *cut = NULL;
    int sampled = -1;
    int64_t colour = -1;
    for (int i = 0; i < p->count; i++) {
        const gpu_draw *d = &p->draws[i];
        SDL_GPUGraphicsPipeline *want = game_pipeline(d, p->samples);
        if (!want) continue;
        if (want != bound) SDL_BindGPUGraphicsPipeline(e, bound = want);
        if (d->blend & BLEND_ON && d->constant != colour) {
            colour = d->constant;
            SDL_SetGPUBlendConstants(e, (SDL_FColor){ (float)(colour & 255) / 255.0f, (float)(colour >> 8 & 255) / 255.0f, (float)(colour >> 16 & 255) / 255.0f, 1 });
        }
        if (d->texture && (d->texture != shown || d->sampler != sampled)) {
            shown = d->texture;
            sampled = d->sampler;
            SDL_BindGPUFragmentSamplers(e, 0, &(SDL_GPUTextureSamplerBinding){ shown->t, sampler(sampled) }, 1);
        }
        if (!cut || memcmp(cut, d->cut, sizeof d->cut)) { cut = d->cut; SDL_SetGPUScissor(e, &(SDL_Rect){ cut[0], cut[1], cut[2], cut[3] }); }
        if (!said || memcmp(said, &d->s, sizeof *said)) SDL_PushGPUFragmentUniformData(c, 0, said = &d->s, sizeof *said);
        if (!way || memcmp(way, &d->m, sizeof *way)) {
            way = &d->m;
            moved m = *way;
            m.pad = !g_clamps;
            SDL_PushGPUVertexUniformData(c, 0, &m, sizeof m);
        }
        const Uint32 first = (Uint32)d->first * (Uint32)sizeof(vertex), was = (Uint32)d->was * (Uint32)sizeof(vertex);
        const SDL_GPUBufferBinding from[2] = { { p->now->b, first }, { d->was >= 0 && !d->same ? p->before->b : p->now->b, d->was >= 0 ? was : first } };
        SDL_BindGPUVertexBuffers(e, 0, from, 2);
        SDL_DrawGPUPrimitives(e, (Uint32)d->count, 1, 0, 0);
    }
}

static void encode_flat(SDL_GPUCommandBuffer *c, SDL_GPURenderPass *e, SDL_GPUTexture *t, const float rect[4]) {
    SDL_PushGPUVertexUniformData(c, 0, rect, 4 * sizeof *rect);
    SDL_BindGPUFragmentSamplers(e, 0, &(SDL_GPUTextureSamplerBinding){ t, g_flat_sampler }, 1);
    SDL_DrawGPUPrimitives(e, 4, 1, 0, 0);
}

static SDL_GPUGraphicsPipeline *ft_surface_pipeline(const gpu_draw *d) {
    static struct { uint64_t key; SDL_GPUGraphicsPipeline *p; } *made;
    static int count, room, last;
    const int fl = d->look >= LOOK_PIECE ? 2 : d->look == LOOK_PLAIN ? 0 : 1;
    const uint64_t key = d->blend | (uint64_t)fl << 32 | (uint64_t)d->depth << 48 | (uint64_t)d->cull << 56;
    if (last < count && made[last].key == key) return made[last].p;
    for (int i = 0; i < count; i++) if (made[i].key == key) return made[last = i].p;
    static const SDL_GPUBlendFactor SRC[16] = {
        SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_CONSTANT_COLOR };
    static const SDL_GPUBlendFactor DST[16] = {
        SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_CONSTANT_COLOR };
    static const SDL_GPUBlendOp OP[16] = { SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT, SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX, SDL_GPU_BLENDOP_ADD };
    static const SDL_GPUCompareOp FUNC[8] = { SDL_GPU_COMPAREOP_NEVER, SDL_GPU_COMPAREOP_ALWAYS, SDL_GPU_COMPAREOP_EQUAL, SDL_GPU_COMPAREOP_NOT_EQUAL,
                                              SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_LESS_OR_EQUAL, SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_GREATER_OR_EQUAL };
    const SDL_GPUVertexAttribute at[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, pos) }, { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, piece) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(vertex, uv) }, { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(vertex, rgba) },
        { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(vertex, pos) }, { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(vertex, uv) },
        { 6, 2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0 } };
    const SDL_GPUVertexBufferDescription from[3] = { { .slot = 0, .pitch = sizeof(vertex) }, { .slot = 1, .pitch = sizeof(vertex) }, { .slot = 2, .pitch = 3 * sizeof(float) } };
    const int on = (d->blend & BLEND_ON) != 0;
    const SDL_GPUColorTargetDescription to[2] = {
        { .format = g_format, .blend_state = {
            .enable_blend = on, .enable_color_write_mask = true,
            .color_write_mask = (SDL_GPUColorComponentFlags)((d->blend & BLEND_RGB ? SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B : 0) | (d->blend & BLEND_ALPHA ? SDL_GPU_COLORCOMPONENT_A : 0)),
            .src_color_blendfactor = on ? SRC[d->blend >> 4 & 15] : SDL_GPU_BLENDFACTOR_ONE, .dst_color_blendfactor = on ? DST[d->blend >> 8 & 15] : SDL_GPU_BLENDFACTOR_ZERO,
            .color_blend_op = on ? OP[d->blend >> 12 & 15] : SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO, .alpha_blend_op = SDL_GPU_BLENDOP_ADD } },
        { .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM } };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(g_device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = g_ft_vert, .fragment_shader = g_ft_frag[fl],
        .vertex_input_state = { from, 3, at, SDL_arraysize(at) }, .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = d->cull == CULL_NONE ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK,
                              .front_face = d->cull == CULL_CLOCKWISE ? SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE : SDL_GPU_FRONTFACE_CLOCKWISE, .enable_depth_clip = !g_clamps },
        .depth_stencil_state = { .compare_op = FUNC[d->depth & 7], .enable_depth_test = true, .enable_depth_write = (d->depth & DEPTH_WRITE) != 0 },
        .target_info = { to, 2, g_depth_format, true } });
    if (!p) { fprintf(stderr, "vulkan: ft pipeline: %s\n", SDL_GetError()); return NULL; }
    if (count == room && !(made = realloc(made, (size_t)(room = room ? room * 2 : 64) * sizeof *made))) abort();
    made[last = count].key = key;
    made[count++].p = p;
    return p;
}

static SDL_GPUGraphicsPipeline *ft_pass_pipeline(SDL_GPUShader *frag, SDL_GPUTextureFormat fmt, int slot) {
    static SDL_GPUGraphicsPipeline *made[4];
    if (made[slot]) return made[slot];
    const SDL_GPUColorTargetDescription to = { .format = fmt };
    made[slot] = SDL_CreateGPUGraphicsPipeline(g_device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = g_ft_full_vert, .fragment_shader = frag, .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .enable_depth_clip = true }, .target_info = { &to, 1, SDL_GPU_TEXTUREFORMAT_INVALID, false } });
    if (!made[slot]) fprintf(stderr, "vulkan: ft pass %d: %s\n", slot, SDL_GetError());
    return made[slot];
}

static void encode_ft(SDL_GPUCommandBuffer *c, SDL_GPUTexture *out, const gpu_picture *q) {
    static target ft_color, ft_normal, ft_depth, ft_bloom[5], ft_up[4], ft_out;
    static SDL_GPUBuffer *ft_nb;
    static SDL_GPUTransferBuffer *ft_tb;
    static Uint32 ft_ncap;
    const int tw = q->tw, th = q->th, hw = tw / 2 > 0 ? tw / 2 : 1, hh = th / 2 > 0 ? th / 2 : 1;
    const SDL_GPUTextureUsageFlags rs = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture *col = fitting(&ft_color, tw, th, 1, g_format, rs);
    SDL_GPUTexture *nrm = fitting(&ft_normal, tw, th, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, rs);
    SDL_GPUTexture *dep = fitting(&ft_depth, tw, th, 1, g_depth_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    SDL_GPUTexture *tout = q->between ? fitting(&ft_out, tw, th, 1, g_format, rs) : out;
    if (!col || !nrm || !dep || !tout) return;
    for (int i = 0; i < 5; i++) {
        const int bw = tw >> (i + 1) > 0 ? tw >> (i + 1) : 1, bh = th >> (i + 1) > 0 ? th >> (i + 1) : 1;
        if (!fitting(&ft_bloom[i], bw, bh, 1, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, rs)) return;
        if (i < 4 && !fitting(&ft_up[i], bw, bh, 1, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, rs)) return;
    }
    const Uint32 nbytes = (Uint32)((q->ft_normal_count > 0 ? q->ft_normal_count : 1) * 3 * sizeof(float));
    if (nbytes > ft_ncap) {
        if (ft_nb) SDL_ReleaseGPUBuffer(g_device, ft_nb);
        if (ft_tb) SDL_ReleaseGPUTransferBuffer(g_device, ft_tb);
        ft_ncap = nbytes + 65536;
        ft_nb = SDL_CreateGPUBuffer(g_device, &(SDL_GPUBufferCreateInfo){ SDL_GPU_BUFFERUSAGE_VERTEX, ft_ncap, 0 });
        ft_tb = SDL_CreateGPUTransferBuffer(g_device, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, ft_ncap, 0 });
    }
    if (ft_nb && ft_tb && q->ft_normals && q->ft_normal_count > 0) {
        void *to = SDL_MapGPUTransferBuffer(g_device, ft_tb, true);
        if (to) {
            memcpy(to, q->ft_normals, nbytes);
            SDL_UnmapGPUTransferBuffer(g_device, ft_tb);
            SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(c);
            SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ ft_tb, 0 }, &(SDL_GPUBufferRegion){ ft_nb, 0, nbytes }, true);
            SDL_EndGPUCopyPass(cp);
        }
    }
    ft_effect fx;
    ft_effect_defaults(&fx, q->ft_proj, q->view, tw, th, q->ft_frame);
    SDL_GPUColorTargetInfo mrt[2] = {
        { .texture = col, .clear_color = { 0, 0, 0, 1 }, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE },
        { .texture = nrm, .clear_color = { 0.5f, 0.5f, 0, 0 }, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE } };
    SDL_GPURenderPass *e = SDL_BeginGPURenderPass(c, mrt, 2,
        &(SDL_GPUDepthStencilTargetInfo){ .texture = dep, .clear_depth = 0, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
                                          .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true });
    if (!e) return;
    SDL_SetGPUViewport(e, &(SDL_GPUViewport){ (float)q->view[0], (float)q->view[1], (float)q->view[2], (float)q->view[3], 0, 1 });
    SDL_GPUGraphicsPipeline *bound = NULL;
    const gpu_texture *shown = NULL;
    const int *cut = NULL;
    int sampled = -1;
    int64_t colour = -1;
    struct { state s; ft_effect fx; } fu;
    struct { moved m; float proj[4]; int part, p0, p1, p2; } vu;
    for (int i = 0; i < q->count; i++) {
        const gpu_draw *d = &q->draws[i];
        SDL_GPUGraphicsPipeline *want = ft_surface_pipeline(d);
        if (!want) continue;
        if (want != bound) SDL_BindGPUGraphicsPipeline(e, bound = want);
        if (d->blend & BLEND_ON && d->constant != colour) {
            colour = d->constant;
            SDL_SetGPUBlendConstants(e, (SDL_FColor){ (float)(colour & 255) / 255.0f, (float)(colour >> 8 & 255) / 255.0f, (float)(colour >> 16 & 255) / 255.0f, 1 });
        }
        if (d->texture && (d->texture != shown || d->sampler != sampled)) {
            shown = d->texture; sampled = d->sampler;
            SDL_BindGPUFragmentSamplers(e, 0, &(SDL_GPUTextureSamplerBinding){ shown->t, sampler(sampled) }, 1);
        }
        if (!cut || memcmp(cut, d->cut, sizeof d->cut)) { cut = d->cut; SDL_SetGPUScissor(e, &(SDL_Rect){ cut[0], cut[1], cut[2], cut[3] }); }
        fx.lit = d->ft_lit; fx.additive = d->ft_additive; fx.dancer = d->ft_dancer; fx.part = d->ft_part; fx.triangle_size = d->ft_tri_size;
        fu.s = d->s; fu.fx = fx;
        vu.m = d->m; vu.m.pad = !g_clamps; memcpy(vu.proj, q->ft_proj, sizeof vu.proj); vu.part = d->ft_part; vu.p0 = vu.p1 = vu.p2 = 0;
        SDL_PushGPUFragmentUniformData(c, 0, &fu, sizeof fu);
        SDL_PushGPUVertexUniformData(c, 0, &vu, sizeof vu);
        const Uint32 first = (Uint32)d->first * (Uint32)sizeof(vertex), was = (Uint32)d->was * (Uint32)sizeof(vertex);
        const SDL_GPUBufferBinding from[3] = { { q->now->b, first }, { d->was >= 0 && !d->same ? q->before->b : q->now->b, d->was >= 0 ? was : first }, { ft_nb, (Uint32)d->first * 3u * (Uint32)sizeof(float) } };
        SDL_BindGPUVertexBuffers(e, 0, from, 3);
        SDL_DrawGPUPrimitives(e, (Uint32)d->count, 1, 0, 0);
    }
    SDL_EndGPURenderPass(e);

    /* Bright pass */
    ft_effect bfx = fx;
    bfx.source_size[0] = (float)hw; bfx.source_size[1] = (float)hh;
    bfx.source_size[2] = 1.0f / hw; bfx.source_size[3] = 1.0f / hh;
    e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = ft_bloom[0].t, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
    if (e) {
        SDL_BindGPUGraphicsPipeline(e, ft_pass_pipeline(g_ft_bright_frag, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 0));
        SDL_GPUTextureSamplerBinding sb[2] = { { col, g_flat_sampler }, { nrm, g_flat_sampler } };
        SDL_BindGPUFragmentSamplers(e, 0, sb, 2);
        SDL_PushGPUFragmentUniformData(c, 0, &bfx, sizeof bfx);
        SDL_DrawGPUPrimitives(e, 3, 1, 0, 0);
        SDL_EndGPURenderPass(e);
    }
    for (int i = 1; i < 5; i++) {
        ft_effect dfx = fx;
        dfx.source_size[0] = (float)ft_bloom[i - 1].w; dfx.source_size[1] = (float)ft_bloom[i - 1].h;
        dfx.source_size[2] = 1.0f / dfx.source_size[0]; dfx.source_size[3] = 1.0f / dfx.source_size[1];
        e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = ft_bloom[i].t, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
        if (e) {
            SDL_BindGPUGraphicsPipeline(e, ft_pass_pipeline(g_ft_down_frag, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 1));
            SDL_BindGPUFragmentSamplers(e, 0, &(SDL_GPUTextureSamplerBinding){ ft_bloom[i - 1].t, g_flat_sampler }, 1);
            SDL_PushGPUFragmentUniformData(c, 0, &dfx, sizeof dfx);
            SDL_DrawGPUPrimitives(e, 3, 1, 0, 0);
            SDL_EndGPURenderPass(e);
        }
    }
    target *bloom_final = &ft_bloom[4];
    for (int i = 3; i >= 0; i--) {
        ft_effect ufx = fx;
        ufx.source_size[0] = (float)bloom_final->w; ufx.source_size[1] = (float)bloom_final->h;
        ufx.source_size[2] = 1.0f / ufx.source_size[0]; ufx.source_size[3] = 1.0f / ufx.source_size[1];
        e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = ft_up[i].t, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
        if (e) {
            SDL_BindGPUGraphicsPipeline(e, ft_pass_pipeline(g_ft_up_frag, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 2));
            SDL_BindGPUFragmentSamplers(e, 0, &(SDL_GPUTextureSamplerBinding){ bloom_final->t, g_flat_sampler }, 1);
            SDL_PushGPUFragmentUniformData(c, 0, &ufx, sizeof ufx);
            SDL_DrawGPUPrimitives(e, 3, 1, 0, 0);
            SDL_EndGPURenderPass(e);
        }
        bloom_final = &ft_up[i];
    }
    e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = tout, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
    if (e) {
        SDL_BindGPUGraphicsPipeline(e, ft_pass_pipeline(g_ft_tone_frag, g_format, 3));
        SDL_GPUTextureSamplerBinding sb[2] = { { col, g_flat_sampler }, { bloom_final->t, g_flat_sampler } };
        SDL_BindGPUFragmentSamplers(e, 0, sb, 2);
        SDL_PushGPUFragmentUniformData(c, 0, &fx, sizeof fx);
        SDL_DrawGPUPrimitives(e, 3, 1, 0, 0);
        SDL_EndGPURenderPass(e);
    }
    if (!q->between && !q->overs) return;
    e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = out, .clear_color = { 0, 0, 0, 1 },
                                       .load_op = q->between ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
    if (!e) return;
    if (q->between) { SDL_BindGPUGraphicsPipeline(e, flat_pipeline(1)); encode_flat(c, e, tout, q->rect); }
    if (q->overs) SDL_BindGPUGraphicsPipeline(e, flat_pipeline(0));
    for (int i = 0; i < q->overs; i++) encode_flat(c, e, q->over[i].t->t, q->over[i].rect);
    SDL_EndGPURenderPass(e);
}

/* `aside`: for a texture. It has targets of its own, as its size is another than the window's. */
static void encode(SDL_GPUCommandBuffer *c, SDL_GPUTexture *out, const gpu_picture *q, int aside) {
    if (q->ft_on && g_ft_tone_frag && !aside && q->count > 0) { encode_ft(c, out, q); return; }
    static target many[2], depth[2], middle;
    const int tw = q->tw, th = q->th, samples = q->samples;
    const SDL_GPUTextureUsageFlags colour = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    SDL_GPUTexture *to = q->between ? fitting(&middle, tw, th, 1, g_format, colour | SDL_GPU_TEXTUREUSAGE_SAMPLER) : out;
    SDL_GPUTexture *on = samples > 1 ? fitting(&many[aside], tw, th, samples, g_format, colour) : to;
    SDL_GPUTexture *deep = fitting(&depth[aside], tw, th, samples, g_depth_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    if (!to || !on || !deep) return;
    SDL_GPURenderPass *e = SDL_BeginGPURenderPass(c,
        &(SDL_GPUColorTargetInfo){ .texture = on, .clear_color = { 0, 0, 0, 1 }, .load_op = SDL_GPU_LOADOP_CLEAR,
                                   .store_op = samples > 1 ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE, .resolve_texture = samples > 1 ? to : NULL, .cycle = samples > 1 }, 1,
        &(SDL_GPUDepthStencilTargetInfo){ .texture = deep, .clear_depth = 0, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
                                          .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true });
    if (!e) { fprintf(stderr, "vulkan: %s\n", SDL_GetError()); return; }
    if (q->count) encode_draws(c, e, q);
    SDL_EndGPURenderPass(e);

    if (!q->between && !q->overs) return;
    e = SDL_BeginGPURenderPass(c, &(SDL_GPUColorTargetInfo){ .texture = out, .clear_color = { 0, 0, 0, 1 },
                                       .load_op = q->between ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE }, 1, NULL);
    if (!e) return;
    if (q->between) { SDL_BindGPUGraphicsPipeline(e, flat_pipeline(1)); encode_flat(c, e, to, q->rect); }
    if (q->overs) SDL_BindGPUGraphicsPipeline(e, flat_pipeline(0));
    for (int i = 0; i < q->overs; i++) encode_flat(c, e, q->over[i].t->t, q->over[i].rect);
    SDL_EndGPURenderPass(e);
}

int gpu_draw_off(const gpu_picture *p, uint32_t *read) {
    static target off;
    SDL_GPUTexture *t = fitting(&off, p->w, p->h, 1, g_format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUCommandBuffer *c = t ? SDL_AcquireGPUCommandBuffer(g_device) : NULL;
    if (!c) return -1;
    encode(c, t, p, 0);
    const Uint32 bytes = (Uint32)p->w * (Uint32)p->h * 4;
    SDL_GPUTransferBuffer *b = read ? SDL_CreateGPUTransferBuffer(g_device, &(SDL_GPUTransferBufferCreateInfo){ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0 }) : NULL;
    if (b) {
        SDL_GPUCopyPass *y = SDL_BeginGPUCopyPass(c);
        SDL_DownloadFromGPUTexture(y, &(SDL_GPUTextureRegion){ .texture = t, .w = (Uint32)p->w, .h = (Uint32)p->h, .d = 1 },
                                   &(SDL_GPUTextureTransferInfo){ .transfer_buffer = b, .pixels_per_row = (Uint32)p->w, .rows_per_layer = (Uint32)p->h });
        SDL_EndGPUCopyPass(y);
    }
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(c);
    if (f) { SDL_WaitForGPUFences(g_device, true, &f, 1); SDL_ReleaseGPUFence(g_device, f); }
    const uint32_t *px = b && f ? SDL_MapGPUTransferBuffer(g_device, b, false) : NULL;
    if (px) {
        memcpy(read, px, bytes);
        SDL_UnmapGPUTransferBuffer(g_device, b);
        if (g_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM)
            for (Uint32 i = 0; i < bytes / 4; i++) read[i] = (read[i] & 0xFF00FF00) | (read[i] >> 16 & 255) | (read[i] & 255) << 16;
    }
    if (b) SDL_ReleaseGPUTransferBuffer(g_device, b);
    return !read || px ? 0 : -1;
}

gpu_texture *gpu_draw_texture(const gpu_picture *p) {
    Uint32 levels = 1;
    while (p->w >> levels || p->h >> levels) levels++;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(g_device, &(SDL_GPUTextureCreateInfo){ .type = SDL_GPU_TEXTURETYPE_2D, .format = g_format,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, .width = (Uint32)p->w, .height = (Uint32)p->h, .layer_count_or_depth = 1, .num_levels = levels });
    SDL_GPUCommandBuffer *c = t ? SDL_AcquireGPUCommandBuffer(g_device) : NULL;
    gpu_texture *g = c ? malloc(sizeof *g) : NULL;
    if (!g) {
        fprintf(stderr, "vulkan: %s\n", SDL_GetError());
        if (c) SDL_CancelGPUCommandBuffer(c);
        if (t) SDL_ReleaseGPUTexture(g_device, t);
        return NULL;
    }
    encode(c, t, p, 1);
    SDL_GenerateMipmapsForGPUTexture(c, t);
    SDL_SubmitGPUCommandBuffer(c);
    g->t = t;
    return g;
}

typedef struct { SDL_GPUCommandBuffer *c; SDL_GPUTexture *t; } window_out;

void gpu_draw_window(const gpu_picture *p, void *out) {
    const window_out *o = out;
    encode(o->c, o->t, p, 0);
}

void gpu_resized(int w, int h) { (void)w; (void)h; }     /* SDL sees to it */

/* With the app out of sight on a phone there is no window to draw on. */
static atomic_int g_away, g_idle;

static bool SDLCALL on_event(void *arg, SDL_Event *e) {
    (void)arg;
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        atomic_store(&g_away, 1);
        for (int i = 0; i < 100 && !atomic_load(&g_idle); i++) SDL_Delay(5);
    }
    if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) atomic_store(&g_away, 0);
    return true;
}

void gpu_run(void (*present)(void *, int, int, double)) {
    int mode = -1;
    double last = 0, period = 1 / 60.0;
    SDL_AddEventWatch(on_event, NULL);
    for (;;) {
        if (atomic_load(&g_away)) { atomic_store(&g_idle, 1); SDL_Delay(20); continue; }
        atomic_store(&g_idle, 0);
        const int sync = settings_get(SET_VSYNC);
        if (sync != mode) {
            SDL_GPUPresentMode want = SDL_GPU_PRESENTMODE_VSYNC;
            if (!sync) want = SDL_WindowSupportsGPUPresentMode(g_device, g_window, SDL_GPU_PRESENTMODE_IMMEDIATE) ? SDL_GPU_PRESENTMODE_IMMEDIATE :
                              SDL_WindowSupportsGPUPresentMode(g_device, g_window, SDL_GPU_PRESENTMODE_MAILBOX) ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
            SDL_SetGPUSwapchainParameters(g_device, g_window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, want);
            const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
            period = m && m->refresh_rate > 20 ? 1 / m->refresh_rate : 1 / 60.0;
            mode = sync;
        }
        if (sync || settings_get(SET_FPS) != RATE_DISPLAY) pace_hold(last, period, sync);
        window_out o = { SDL_AcquireGPUCommandBuffer(g_device), NULL };
        Uint32 w = 0, h = 0;
        if (!o.c) { SDL_Delay(10); continue; }
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(o.c, g_window, &o.t, &w, &h) || !o.t) {      /* minimized */
            SDL_CancelGPUCommandBuffer(o.c);
            SDL_Delay(10);
            continue;
        }
        last = sync ? gpu_steady(now_seconds(), period) + period : now_seconds();
        present(&o, (int)w, (int)h, last);
        SDL_SubmitGPUCommandBuffer(o.c);
    }
}
