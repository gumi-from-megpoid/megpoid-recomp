/* gpu.h by way of Metal. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "gpu.h"
#include "ftshader.h"
#include "ft_metal.h"
#include "pace.h"
#include "settings.h"
#include "window.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

static NSString *const SHADER = @""
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct vertex_in { packed_float4 pos; packed_float4 piece; packed_float2 uv; packed_uchar4 colour; };\n"
"struct moved { float t; int pos, uv, pad; };\n"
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
/*           A larger picture is kept to the piece as well: its own filter must not reach the next, nor the
 *           other side of the same, and it reaches as far as a pixel of the screen does. */
"            float2 wide = clamp(max(abs(dfdx(uv)), abs(dfdy(uv))), s.edge, 0.5);\n"
"            float2 dx = dfdx(uv) * s.uvscale, dy = dfdy(uv) * s.uvscale;\n"
"            uv = clamp(uv, v.piece.xy - 0.5 + wide, v.piece.zw + 0.5 - wide);\n"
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

struct gpu_texture { CFTypeRef t; };
struct gpu_vertices { CFTypeRef b; };

static id<MTLDevice> g_device;
static id<MTLCommandQueue> g_queue;
static id<MTLLibrary> g_library;
static id<MTLLibrary> g_ft_library;
static id<MTLTexture> g_ft_white1, g_ft_stage;
static CAMetalLayer *g_layer;

uint64_t gpu_window_flags(void) { return SDL_WINDOW_METAL; }

int gpu_open(SDL_Window *window, int hidden, char *name, int size) {
    (void)hidden;
    SDL_MetalView view = SDL_Metal_CreateView(window);
    g_layer = view ? (__bridge CAMetalLayer *)SDL_Metal_GetLayer(view) : nil;
    g_device = g_layer ? MTLCreateSystemDefaultDevice() : nil;
    NSError *error = nil;
    g_library = [g_device newLibraryWithSource:SHADER options:nil error:&error];
    if (!g_library) {
        if (error) fprintf(stderr, "metal: %s\n", error.localizedDescription.UTF8String);
        if (view) SDL_Metal_DestroyView(view);
        return -1;
    }
    g_ft_library = [g_device newLibraryWithSource:FT_SHADER options:nil error:&error];
    if (!g_ft_library && error) fprintf(stderr, "metal: ft shader compile failed: %s\n", error.localizedDescription.UTF8String);
    if (g_ft_library) {
        MTLTextureDescriptor *wd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
        wd.usage = MTLTextureUsageShaderRead;
        wd.storageMode = MTLStorageModeShared;
        g_ft_white1 = [g_device newTextureWithDescriptor:wd];
        const uint32_t wpx = 0xFFFFFFFFu;
        [g_ft_white1 replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&wpx bytesPerRow:4];
        MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:YES];
        sd.usage = MTLTextureUsageShaderRead;
        sd.storageMode = MTLStorageModeShared;
        g_ft_stage = [g_device newTextureWithDescriptor:sd];
        const uint32_t spx = 0x80202020u;
        [g_ft_stage replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&spx bytesPerRow:4];
    }
    snprintf(name, (size_t)size, "Metal, %s", g_device.name.UTF8String);
    g_queue = [g_device newCommandQueue];
    g_layer.device = g_device;
    g_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    g_layer.framebufferOnly = YES;
    return 0;
}

gpu_texture *gpu_texture_new(const uint32_t *px, int w, int h, int mips, int bgra) {
    @autoreleasepool {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:bgra ? MTLPixelFormatBGRA8Unorm : MTLPixelFormatRGBA8Unorm
                                                                                     width:(NSUInteger)w height:(NSUInteger)h mipmapped:mips != 0];
        d.usage = MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModeShared;
        id<MTLTexture> t = [g_device newTextureWithDescriptor:d];
        gpu_texture *g = t ? malloc(sizeof *g) : NULL;
        if (!g) return NULL;
        [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)w * 4];
        if (t.mipmapLevelCount > 1) {
            id<MTLCommandBuffer> c = [g_queue commandBuffer];
            id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
            [b generateMipmapsForTexture:t];
            [b endEncoding];
            [c commit];
        }
        g->t = CFBridgingRetain(t);
        return g;
    }
}

/* What is on its way to the GPU holds on to what it draws with. */
void gpu_texture_free(gpu_texture *t) { CFRelease(t->t); free(t); }

int gpu_can_sample(int samples) { return [g_device supportsTextureSampleCount:(NSUInteger)samples]; }

gpu_vertices *gpu_vertices_new(const vertex *v, int n) {
    id<MTLBuffer> b = [g_device newBufferWithBytes:v length:(NSUInteger)n * sizeof *v options:MTLResourceStorageModeShared];
    gpu_vertices *g = b ? malloc(sizeof *g) : NULL;
    if (g) g->b = CFBridgingRetain(b);
    return g;
}

void gpu_vertices_free(gpu_vertices *v) { CFRelease(v->b); free(v); }

static id<MTLRenderPipelineState> game_pipeline(const gpu_draw *d, int samples) {
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *made;
    if (!made) made = [NSMutableDictionary new];
    const uint64_t key = d->blend | (uint64_t)d->look << 32 | (uint64_t)samples << 40;
    id<MTLRenderPipelineState> p = made[@(key)];
    if (p) return p;
    MTLFunctionConstantValues *c = [MTLFunctionConstantValues new];
    const bool on[3] = { d->look != LOOK_PLAIN, d->look == LOOK_SMOOTH, d->look >= LOOK_PIECE };
    [c setConstantValues:on type:MTLDataTypeBool withRange:NSMakeRange(0, 3)];
    NSError *error = nil;
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_library newFunctionWithName:@"game_vertex"];
    r.fragmentFunction = [g_library newFunctionWithName:@"game_fragment" constantValues:c error:&error];
    r.rasterSampleCount = (NSUInteger)samples;
    r.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    MTLRenderPipelineColorAttachmentDescriptor *a = r.colorAttachments[0];
    a.pixelFormat = MTLPixelFormatBGRA8Unorm;
    a.writeMask = (d->blend & BLEND_RGB ? MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue : 0) | (d->blend & BLEND_ALPHA ? MTLColorWriteMaskAlpha : 0);
    if (d->blend & BLEND_ON) {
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

static id<MTLRenderPipelineState> flat_pipeline(int solid) {
    static id<MTLRenderPipelineState> made[2];
    if (made[solid]) return made[solid];
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_library newFunctionWithName:@"flat_vertex"];
    r.fragmentFunction = [g_library newFunctionWithName:solid ? @"solid_fragment" : @"flat_fragment"];
    r.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    if (!solid) {
        r.colorAttachments[0].blendingEnabled = YES;
        r.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        r.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError *error = nil;
    made[solid] = [g_device newRenderPipelineStateWithDescriptor:r error:&error];
    if (!made[solid]) fprintf(stderr, "metal: %s\n", error.localizedDescription.UTF8String);
    return made[solid];
}

static id<MTLDepthStencilState> depth_state(int which) {
    static id<MTLDepthStencilState> made[DEPTHS];
    if (made[which]) return made[which];
    static const MTLCompareFunction FUNC[8] = { MTLCompareFunctionNever, MTLCompareFunctionAlways, MTLCompareFunctionEqual, MTLCompareFunctionNotEqual,
                                                MTLCompareFunctionLess, MTLCompareFunctionLessEqual, MTLCompareFunctionGreater, MTLCompareFunctionGreaterEqual };
    MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
    d.depthCompareFunction = FUNC[which & 7];
    d.depthWriteEnabled = (which & DEPTH_WRITE) != 0;
    return made[which] = [g_device newDepthStencilStateWithDescriptor:d];
}

static id<MTLSamplerState> sampler(int key) {
    static id<MTLSamplerState> made[SAMPLERS];
    if (made[key]) return made[key];
    MTLSamplerDescriptor *s = [MTLSamplerDescriptor new];
    s.sAddressMode = key & SAMPLE_CLAMP_U ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    s.tAddressMode = key & SAMPLE_CLAMP_V ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    s.minFilter = key & SAMPLE_MIN ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    s.magFilter = key & SAMPLE_MAG ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    s.mipFilter = key & SAMPLE_MIPS ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNotMipmapped;
    s.maxAnisotropy = key & SAMPLE_SHARP ? 16 : 1;
    return made[key] = [g_device newSamplerStateWithDescriptor:s];
}

static id<MTLTexture> target_texture(MTLPixelFormat format, int w, int h, int samples, MTLStorageMode mode) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | (mode == MTLStorageModeMemoryless ? 0 : MTLTextureUsageShaderRead);
    d.storageMode = mode;
    d.sampleCount = (NSUInteger)samples;
    if (samples > 1) d.textureType = MTLTextureType2DMultisample;
    return [g_device newTextureWithDescriptor:d];
}

/* The targets with several samples a pixel live in the GPU's tile memory alone, where it has one. */
static MTLStorageMode passing(void) { return [g_device supportsFamily:MTLGPUFamilyApple1] ? MTLStorageModeMemoryless : MTLStorageModePrivate; }

static void encode_draws(id<MTLRenderCommandEncoder> e, const gpu_picture *p) {
    [e setViewport:(MTLViewport){ p->view[0], p->view[1], p->view[2], p->view[3], 0, 1 }];
    [e setDepthClipMode:MTLDepthClipModeClamp];     /* the GE keeps what is out of its range */
    [e setCullMode:MTLCullModeNone];
    [e setVertexBuffer:(__bridge id<MTLBuffer>)p->now->b offset:0 atIndex:0];
    [e setVertexBuffer:(__bridge id<MTLBuffer>)p->before->b offset:0 atIndex:1];
    id<MTLRenderPipelineState> pipeline = nil;
    const gpu_texture *bound = NULL;
    const gpu_vertices *moving = p->before;
    int depth = -1, cull = CULL_NONE, sampled = -1;
    int64_t colour = -1;
    const int *cut = NULL;
    for (int i = 0; i < p->count; i++) {
        const gpu_draw *d = &p->draws[i];
        id<MTLRenderPipelineState> want = game_pipeline(d, p->samples);
        if (!want) continue;
        if (want != pipeline) [e setRenderPipelineState:pipeline = want];
        if (d->depth != depth) [e setDepthStencilState:depth_state(depth = d->depth)];
        if (d->cull != cull) {
            cull = d->cull;
            [e setCullMode:cull == CULL_NONE ? MTLCullModeNone : MTLCullModeBack];
            [e setFrontFacingWinding:cull == CULL_CLOCKWISE ? MTLWindingCounterClockwise : MTLWindingClockwise];
        }
        if (d->blend & BLEND_ON && d->constant != colour) {
            colour = d->constant;
            [e setBlendColorRed:(float)(colour & 255) / 255.0f green:(float)(colour >> 8 & 255) / 255.0f blue:(float)(colour >> 16 & 255) / 255.0f alpha:1];
        }
        if (d->texture) {
            if (d->texture != bound) { [e setFragmentTexture:(__bridge id<MTLTexture>)d->texture->t atIndex:0]; bound = d->texture; }
            if (d->sampler != sampled) [e setFragmentSamplerState:sampler(sampled = d->sampler) atIndex:0];
        }
        if (!cut || memcmp(d->cut, cut, sizeof d->cut)) {
            cut = d->cut;
            [e setScissorRect:(MTLScissorRect){ (NSUInteger)cut[0], (NSUInteger)cut[1], (NSUInteger)cut[2], (NSUInteger)cut[3] }];
        }
        [e setFragmentBytes:&d->s length:sizeof d->s atIndex:0];
        [e setVertexBytes:&d->m length:sizeof d->m atIndex:2];
        [e setVertexBufferOffset:(NSUInteger)d->first * sizeof(vertex) atIndex:0];
        if (d->was >= 0) {
            const gpu_vertices *from = d->same ? p->now : p->before;
            if (from != moving) { [e setVertexBuffer:(__bridge id<MTLBuffer>)(moving = from)->b offset:0 atIndex:1]; }
            [e setVertexBufferOffset:(NSUInteger)d->was * sizeof(vertex) atIndex:1];
        }
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)d->count];
    }
}

static void encode_flat(id<MTLRenderCommandEncoder> e, id<MTLTexture> t, const float rect[4]) {
    [e setVertexBytes:rect length:4 * sizeof *rect atIndex:0];
    [e setFragmentTexture:t atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

static id<MTLRenderPipelineState> ft_surface_pipeline(const gpu_draw *d) {
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *made;
    if (!made) made = [NSMutableDictionary new];
    const uint64_t key = d->blend | (uint64_t)d->look << 32;
    id<MTLRenderPipelineState> p = made[@(key)];
    if (p) return p;
    MTLFunctionConstantValues *c = [MTLFunctionConstantValues new];
    const bool on[3] = { d->look != LOOK_PLAIN, d->look == LOOK_SMOOTH, d->look >= LOOK_PIECE };
    [c setConstantValues:on type:MTLDataTypeBool withRange:NSMakeRange(0, 3)];
    NSError *error = nil;
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_ft_library newFunctionWithName:@"ft_vertex"];
    r.fragmentFunction = [g_ft_library newFunctionWithName:@"ft_fragment" constantValues:c error:&error];
    r.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    r.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    r.colorAttachments[0].writeMask = (d->blend & BLEND_RGB ? MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue : 0) | (d->blend & BLEND_ALPHA ? MTLColorWriteMaskAlpha : 0);
    r.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA8Unorm;
    r.colorAttachments[1].writeMask = MTLColorWriteMaskAll;
    if (d->blend & BLEND_ON) {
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
        r.colorAttachments[0].blendingEnabled = YES;
        r.colorAttachments[0].sourceRGBBlendFactor = SRC[d->blend >> 4 & 15];
        r.colorAttachments[0].destinationRGBBlendFactor = DST[d->blend >> 8 & 15];
        r.colorAttachments[0].rgbBlendOperation = OP[d->blend >> 12 & 15];
        r.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        r.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorZero;
    }
    p = r.fragmentFunction ? [g_device newRenderPipelineStateWithDescriptor:r error:&error] : nil;
    if (!p) { fprintf(stderr, "metal: ft pipeline: %s\n", error.localizedDescription.UTF8String); return nil; }
    made[@(key)] = p;
    return p;
}

static id<MTLRenderPipelineState> ft_pass_pipeline(NSString *frag, MTLPixelFormat fmt) {
    static NSMutableDictionary<NSString *, id<MTLRenderPipelineState>> *made;
    if (!made) made = [NSMutableDictionary new];
    id<MTLRenderPipelineState> p = made[frag];
    if (p) return p;
    MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new];
    r.vertexFunction = [g_ft_library newFunctionWithName:@"full_vertex"];
    r.fragmentFunction = [g_ft_library newFunctionWithName:frag];
    r.colorAttachments[0].pixelFormat = fmt;
    NSError *error = nil;
    p = [g_device newRenderPipelineStateWithDescriptor:r error:&error];
    if (!p) fprintf(stderr, "metal: ft pass %s: %s\n", frag.UTF8String, error.localizedDescription.UTF8String);
    else made[frag] = p;
    return p;
}

static void encode_ft(id<MTLCommandBuffer> c, id<MTLTexture> out, const gpu_picture *q) {
    static id<MTLTexture> ft_color, ft_normal, ft_depth, ft_w, ft_shade, ft_shade2;
    static id<MTLTexture> ft_bloom[5], ft_up[4];
    static id<MTLBuffer> ft_norm_buf;
    static NSUInteger ft_norm_cap;
    const int tw = q->tw, th = q->th;
    const int hw = tw / 2 > 0 ? tw / 2 : 1, hh = th / 2 > 0 ? th / 2 : 1;
    if ((int)ft_color.width != tw || (int)ft_color.height != th) {
        ft_color  = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, 1, MTLStorageModePrivate);
        ft_normal = target_texture(MTLPixelFormatRGBA8Unorm, tw, th, 1, MTLStorageModePrivate);
        ft_depth  = target_texture(MTLPixelFormatDepth32Float, tw, th, 1, MTLStorageModePrivate);
        ft_w      = target_texture(MTLPixelFormatR32Float, hw, hh, 1, MTLStorageModePrivate);
        ft_shade  = target_texture(MTLPixelFormatRG8Unorm, hw, hh, 1, MTLStorageModePrivate);
        ft_shade2 = target_texture(MTLPixelFormatRG8Unorm, hw, hh, 1, MTLStorageModePrivate);
        for (int i = 0; i < 5; i++) {
            const int bw = tw >> (i + 1) > 0 ? tw >> (i + 1) : 1;
            const int bh = th >> (i + 1) > 0 ? th >> (i + 1) : 1;
            ft_bloom[i] = target_texture(MTLPixelFormatRGBA16Float, bw, bh, 1, MTLStorageModePrivate);
            if (i < 4) ft_up[i] = target_texture(MTLPixelFormatRGBA16Float, bw, bh, 1, MTLStorageModePrivate);
        }
    }
    const NSUInteger nbytes = (NSUInteger)(q->ft_normal_count > 0 ? q->ft_normal_count : 1) * 3 * sizeof(float);
    if (nbytes > ft_norm_cap) {
        ft_norm_cap = nbytes + 65536;
        ft_norm_buf = [g_device newBufferWithLength:ft_norm_cap options:MTLResourceStorageModeShared];
    }
    if (q->ft_normals && q->ft_normal_count > 0) memcpy(ft_norm_buf.contents, q->ft_normals, nbytes);

    ft_effect fx;
    ft_effect_defaults(&fx, q->ft_proj, q->view, tw, th, q->ft_frame);

    /* Pass 1: MRT color + normal + depth */
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = ft_color;
    p.colorAttachments[0].loadAction = MTLLoadActionClear;
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.colorAttachments[1].texture = ft_normal;
    p.colorAttachments[1].loadAction = MTLLoadActionClear;
    p.colorAttachments[1].storeAction = MTLStoreActionStore;
    p.colorAttachments[1].clearColor = MTLClearColorMake(0.5, 0.5, 0, 0);
    p.depthAttachment.texture = ft_depth;
    p.depthAttachment.loadAction = MTLLoadActionClear;
    p.depthAttachment.storeAction = MTLStoreActionStore;
    p.depthAttachment.clearDepth = 0;
    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:p];
    [e setViewport:(MTLViewport){ q->view[0], q->view[1], q->view[2], q->view[3], 0, 1 }];
    [e setDepthClipMode:MTLDepthClipModeClamp];
    [e setVertexBuffer:(__bridge id<MTLBuffer>)q->now->b offset:0 atIndex:0];
    [e setVertexBuffer:(__bridge id<MTLBuffer>)q->before->b offset:0 atIndex:1];
    [e setVertexBuffer:ft_norm_buf offset:0 atIndex:3];
    [e setFragmentTexture:g_ft_stage atIndex:4];
    [e setFragmentTexture:g_ft_white1 atIndex:5];
    id<MTLRenderPipelineState> pipe = nil;
    const gpu_texture *bound = NULL;
    const gpu_vertices *moving = q->before;
    int depth = -1, cull = CULL_NONE, sampled = -1;
    int64_t colour = -1;
    const int *cut = NULL;
    for (int i = 0; i < q->count; i++) {
        const gpu_draw *d = &q->draws[i];
        id<MTLRenderPipelineState> want = ft_surface_pipeline(d);
        if (!want) continue;
        if (want != pipe) [e setRenderPipelineState:pipe = want];
        if (d->depth != depth) [e setDepthStencilState:depth_state(depth = d->depth)];
        if (d->cull != cull) {
            cull = d->cull;
            [e setCullMode:cull == CULL_NONE ? MTLCullModeNone : MTLCullModeBack];
            [e setFrontFacingWinding:cull == CULL_CLOCKWISE ? MTLWindingCounterClockwise : MTLWindingClockwise];
        }
        if (d->blend & BLEND_ON && d->constant != colour) {
            colour = d->constant;
            [e setBlendColorRed:(float)(colour & 255) / 255.0f green:(float)(colour >> 8 & 255) / 255.0f blue:(float)(colour >> 16 & 255) / 255.0f alpha:1];
        }
        if (d->texture) {
            if (d->texture != bound) { [e setFragmentTexture:(__bridge id<MTLTexture>)d->texture->t atIndex:0]; bound = d->texture; }
            if (d->sampler != sampled) [e setFragmentSamplerState:sampler(sampled = d->sampler) atIndex:0];
        }
        if (!cut || memcmp(d->cut, cut, sizeof d->cut)) {
            cut = d->cut;
            [e setScissorRect:(MTLScissorRect){ (NSUInteger)cut[0], (NSUInteger)cut[1], (NSUInteger)cut[2], (NSUInteger)cut[3] }];
        }
        fx.lit = d->ft_lit;
        fx.additive = d->ft_additive;
        fx.dancer = d->ft_dancer;
        fx.part = d->ft_part;
        fx.triangle_size = d->ft_tri_size;
        [e setVertexBytes:&d->m length:sizeof d->m atIndex:2];
        [e setVertexBytes:&fx length:sizeof fx atIndex:4];
        [e setFragmentBytes:&d->s length:sizeof d->s atIndex:0];
        [e setFragmentBytes:&fx length:sizeof fx atIndex:1];
        [e setVertexBufferOffset:(NSUInteger)d->first * sizeof(vertex) atIndex:0];
        [e setVertexBufferOffset:(NSUInteger)d->first * 3 * sizeof(float) atIndex:3];
        if (d->was >= 0) {
            const gpu_vertices *from = d->same ? q->now : q->before;
            if (from != moving) [e setVertexBuffer:(__bridge id<MTLBuffer>)(moving = from)->b offset:0 atIndex:1];
            [e setVertexBufferOffset:(NSUInteger)d->was * sizeof(vertex) atIndex:1];
        }
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)d->count];
    }
    [e endEncoding];

    /* Helper for full-screen passes */
    void (^run_pass)(NSString *, id<MTLTexture>, id<MTLTexture>, id<MTLTexture>, id<MTLTexture>, ft_effect *) =
        ^(NSString *frag, id<MTLTexture> dst, id<MTLTexture> t0, id<MTLTexture> t1, id<MTLTexture> t2, ft_effect *efx) {
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = dst;
            rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> en = [c renderCommandEncoderWithDescriptor:rp];
            [en setRenderPipelineState:ft_pass_pipeline(frag, dst.pixelFormat)];
            [en setFragmentBytes:efx length:sizeof *efx atIndex:0];
            if (t0) [en setFragmentTexture:t0 atIndex:0];
            if (t1) [en setFragmentTexture:t1 atIndex:1];
            if (t2) [en setFragmentTexture:t2 atIndex:2];
            [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [en endEncoding];
        };

    /* Pass 2: linear depth resolve */
    run_pass(@"depth_fragment", ft_w, ft_depth, nil, nil, &fx);
    /* Pass 3: SSAO + contact shadows */
    ft_effect sfx = fx;
    sfx.source_size[0] = (float)hw; sfx.source_size[1] = (float)hh;
    sfx.source_size[2] = 1.0f / (float)hw; sfx.source_size[3] = 1.0f / (float)hh;
    run_pass(@"shade_fragment", ft_shade, ft_w, ft_normal, nil, &sfx);
    /* Pass 4: depth-aware blur */
    run_pass(@"smooth_fragment", ft_shade2, ft_shade, ft_w, nil, &sfx);
    /* Pass 5: bright + 5-level bloom downsample/upsample */
    run_pass(@"bright_fragment", ft_bloom[0], ft_color, ft_normal, nil, &sfx);
    for (int i = 1; i < 5; i++) {
        ft_effect bfx = fx;
        const int pw = (int)ft_bloom[i - 1].width, ph = (int)ft_bloom[i - 1].height;
        bfx.source_size[0] = (float)pw; bfx.source_size[1] = (float)ph;
        bfx.source_size[2] = 1.0f / (float)pw; bfx.source_size[3] = 1.0f / (float)ph;
        run_pass(@"down_fragment", ft_bloom[i], ft_bloom[i - 1], nil, nil, &bfx);
    }
    id<MTLTexture> bloom_final = ft_bloom[4];
    for (int i = 3; i >= 0; i--) {
        ft_effect ufx = fx;
        const int pw = (int)bloom_final.width, ph = (int)bloom_final.height;
        ufx.source_size[0] = (float)pw; ufx.source_size[1] = (float)ph;
        ufx.source_size[2] = 1.0f / (float)pw; ufx.source_size[3] = 1.0f / (float)ph;
        run_pass(@"up_fragment", ft_up[i], bloom_final, nil, nil, &ufx);
        bloom_final = ft_up[i];
    }

    /* Pass 6: final tone map into target (or middle if q->between) */
    static id<MTLTexture> ft_middle;
    id<MTLTexture> tone_dst = q->between ? ((int)ft_middle.width == tw && (int)ft_middle.height == th ? ft_middle : (ft_middle = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, 1, MTLStorageModePrivate))) : out;
    run_pass(@"tone_fragment", tone_dst, ft_color, bloom_final, ft_shade2, &fx);

    if (!q->between && !q->overs) return;
    p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = out;
    p.colorAttachments[0].loadAction = q->between ? MTLLoadActionClear : MTLLoadActionLoad;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    e = [c renderCommandEncoderWithDescriptor:p];
    if (q->between) {
        [e setRenderPipelineState:flat_pipeline(1)];
        encode_flat(e, tone_dst, q->rect);
    }
    if (q->overs) [e setRenderPipelineState:flat_pipeline(0)];
    for (int i = 0; i < q->overs; i++) encode_flat(e, (__bridge id<MTLTexture>)q->over[i].t->t, q->over[i].rect);
    [e endEncoding];
}

/* `aside`: for a texture. It has targets of its own, as its size is another than the window's. */
static void encode(id<MTLCommandBuffer> c, id<MTLTexture> out, const gpu_picture *q, int aside) {
    if (q->ft_on && g_ft_library && !aside && q->count > 0) { encode_ft(c, out, q); return; }
    static id<MTLTexture> manys[2], depths[2], middle;
    id<MTLTexture> many = manys[aside], depth = depths[aside];
    const int tw = q->tw, th = q->th, samples = q->samples;
    if (!q->between) middle = nil;
    else if ((int)middle.width != tw || (int)middle.height != th) middle = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, 1, MTLStorageModePrivate);
    id<MTLTexture> to = q->between ? middle : out;
    if (samples == 1) many = nil;
    else if ((int)many.width != tw || (int)many.height != th || (int)many.sampleCount != samples) many = target_texture(MTLPixelFormatBGRA8Unorm, tw, th, samples, passing());
    if ((int)depth.width != tw || (int)depth.height != th || (int)depth.sampleCount != samples) depth = target_texture(MTLPixelFormatDepth32Float, tw, th, samples, passing());

    manys[aside] = many;
    depths[aside] = depth;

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
    if (q->count) encode_draws(e, q);
    [e endEncoding];

    if (!q->between && !q->overs) return;
    p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = out;
    p.colorAttachments[0].loadAction = q->between ? MTLLoadActionClear : MTLLoadActionLoad;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    e = [c renderCommandEncoderWithDescriptor:p];
    if (q->between) {
        [e setRenderPipelineState:flat_pipeline(1)];
        encode_flat(e, middle, q->rect);
    }
    if (q->overs) [e setRenderPipelineState:flat_pipeline(0)];
    for (int i = 0; i < q->overs; i++) encode_flat(e, (__bridge id<MTLTexture>)q->over[i].t->t, q->over[i].rect);
    [e endEncoding];
}

static id<MTLCommandBuffer> commands(void) {
    id<MTLCommandBuffer> c = [g_queue commandBuffer];
    [c addCompletedHandler:^(id<MTLCommandBuffer> done) { if (done.error) fprintf(stderr, "metal: %s\n", done.error.localizedDescription.UTF8String); }];
    return c;
}

int gpu_draw_off(const gpu_picture *p, uint32_t *read) {
    static id<MTLTexture> off;
    @autoreleasepool {
        const NSUInteger w = (NSUInteger)p->w, h = (NSUInteger)p->h;
        if (off.width != w || off.height != h) off = target_texture(MTLPixelFormatBGRA8Unorm, p->w, p->h, 1, MTLStorageModeShared);
        id<MTLCommandBuffer> c = commands();
        encode(c, off, p, 0);
        [c commit];
        [c waitUntilCompleted];
        if (!read) return 0;
        [off getBytes:read bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
        for (size_t i = 0; i < w * h; i++) read[i] = (read[i] & 0xFF00FF00) | (read[i] >> 16 & 255) | (read[i] & 255) << 16;
        return 0;
    }
}

gpu_texture *gpu_draw_texture(const gpu_picture *p) {
    @autoreleasepool {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:(NSUInteger)p->w height:(NSUInteger)p->h mipmapped:YES];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        id<MTLTexture> t = [g_device newTextureWithDescriptor:d];
        gpu_texture *g = t ? malloc(sizeof *g) : NULL;
        if (!g) return NULL;
        id<MTLCommandBuffer> c = commands();
        encode(c, t, p, 1);
        id<MTLBlitCommandEncoder> b = [c blitCommandEncoder];
        [b generateMipmapsForTexture:t];
        [b endEncoding];
        [c commit];
        g->t = CFBridgingRetain(t);
        return g;
    }
}

void gpu_draw_window(const gpu_picture *p, void *out) {
    id<CAMetalDrawable> d = (__bridge id<CAMetalDrawable>)out;
    id<MTLCommandBuffer> c = commands();
    encode(c, d.texture, p, 0);
    [c presentDrawable:d];
    [c commit];
}

void gpu_resized(int w, int h) { (void)w; (void)h; }     /* the layer knows */

static void (*g_present)(void *, int, int, double);

static void show(id<CAMetalDrawable> d, double when) {
    g_present((__bridge void *)d, (int)d.texture.width, (int)d.texture.height, when);
}

@interface Pace : NSObject <CAMetalDisplayLinkDelegate>
@end
@implementation Pace
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    show(update.drawable, update.targetPresentationTimestamp - CACurrentMediaTime() + now_seconds());
}
@end

void gpu_run(void (*present)(void *, int, int, double)) {
    Pace *pace = [Pace new];
    CAMetalDisplayLink *link = nil;
    int linked = -1;
    g_present = present;
    for (;;) @autoreleasepool {
        window_wait_shown();        /* iOS lets nobody draw who is not seen */
        const int all = settings_get(SET_FPS) == RATE_DISPLAY, sync = settings_get(SET_VSYNC), want = !sync ? 0 : all ? 1000 : (int)lround(pace_rate());
        if (want != linked) {
            [link invalidate];
            link = nil;
#ifndef PORT_IOS               /* where it always is */
            g_layer.displaySyncEnabled = want != 0;
#endif
            if (want) {
                link = [[CAMetalDisplayLink alloc] initWithMetalLayer:g_layer];
                link.delegate = pace;
                link.preferredFrameLatency = 1;
                link.preferredFrameRateRange = all ? CAFrameRateRangeMake(60, 1000, 1000) : CAFrameRateRangeMake(want, want, want);
                [link addToRunLoop:NSRunLoop.currentRunLoop forMode:NSDefaultRunLoopMode];
            }
            linked = want;
        }
        if (link) { [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.25]]; continue; }
        const double from = now_seconds();
        id<CAMetalDrawable> d = [g_layer nextDrawable];
        if (d) show(d, now_seconds());
        sleep_seconds(all ? 0.0005 : 1 / pace_rate() - (now_seconds() - from));
    }
}
