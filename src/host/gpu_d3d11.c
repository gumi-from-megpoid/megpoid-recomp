/* gpu.h by way of Direct3D 11, which every Windows since 7 has. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_5.h>

#include "gpu.h"
#include "ftshader.h"
#include "ft_d3d11.h"
#include "pace.h"
#include "settings.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* The same as in gpu_metal.m, which says why. Compiled with LOOK from 0 to 3 (gpu.h) and SOLID 0 or 1. */
static const char SHADER[] =
"#define TEXTURED (LOOK > 0)\n"
"#define PIECE (LOOK > 1)\n"
"#define SMOOTH (LOOK > 2)\n"
"cbuffer moved : register(b0) { float t; int move_pos, move_uv, pad0; };\n"
"cbuffer state : register(b1) { float3 env; int func; float3 sfix; int talpha; float2 uvscale; int twice, afunc, aref, amask; float edge; int pad1; };\n"
"cbuffer place : register(b2) { float4 rect; };\n"
"Texture2D tex : register(t0);\n"
"SamplerState smp : register(s0);\n"
"struct varying { float4 pos : SV_Position; float4 colour : COLOR; float2 uv : TEXCOORD0; nointerpolation float4 piece : TEXCOORD1; };\n"
"struct corner { float4 pos : POSITION0; float4 piece : TEXCOORD1; float2 uv : TEXCOORD0; float4 colour : COLOR; float4 was_pos : POSITION1; float2 was_uv : TEXCOORD2; };\n"
"varying game_vertex(corner v) {\n"
"    varying o;\n"
"    float4 p = move_pos ? lerp(v.was_pos, v.pos, t) : v.pos;\n"
"    o.uv = move_uv ? lerp(v.was_uv, v.uv, t) : v.uv;\n"
"    o.pos = float4(p.x / 240.0 - p.w, p.w - p.y / 136.0, p.z / 65535.0, p.w);\n"
"    o.colour = v.colour;\n"
"    o.piece = v.piece;\n"
"    return o;\n"
"}\n"
"#if SMOOTH\n"
"float4 texel(float4 i_piece, float2 at) {\n"
"    float4 c = tex.Load(int3(clamp(at, i_piece.xy, i_piece.zw), 0));\n"
"    return float4(c.rgb * c.a, c.a);\n"
"}\n"
"float light(float4 c) { return dot(c, float4(0.5, 1.0, 0.25, 1.0)); }\n"
"void feel(inout float2 dir, inout float len, float w, float up, float left, float mid, float right, float down) {\n"
"    float2 d = float2(right - left, down - up);\n"
"    float2 most = max(abs(float2(right, down) - mid), abs(mid - float2(left, up)));\n"
"    float2 f = clamp(abs(d) / max(most, (float2)(1e-5)), 0.0, 1.0);\n"
"    dir += d * w;\n"
"    len += dot(f * f, (float2)(w));\n"
"}\n"
"void weigh(inout float4 sum, inout float all, float2 off, float2 dir, float2 len, float lob, float clip, float4 c) {\n"
"    float2 v = float2(dot(off, dir), dot(off, float2(-dir.y, dir.x))) * len;\n"
"    float d2 = min(dot(v, v), clip);\n"
"    float a = 0.4 * d2 - 1.0, b = lob * d2 - 1.0;\n"
"    float w = (1.5625 * a * a - 0.5625) * b * b;\n"
"    sum += c * w;\n"
"    all += w;\n"
"}\n"
"float4 smooth_piece(float4 q, float2 uv) {\n"
"    float2 at = floor(uv - 0.5) + 0.5, p = uv - at;\n"
"    float4 b = texel(q, at + float2(0, -1)), c = texel(q, at + float2(1, -1));\n"
"    float4 e = texel(q, at + float2(-1, 0)), f = texel(q, at), g = texel(q, at + float2(1, 0)), h = texel(q, at + float2(2, 0));\n"
"    float4 i = texel(q, at + float2(-1, 1)), j = texel(q, at + float2(0, 1)), k = texel(q, at + float2(1, 1)), l = texel(q, at + float2(2, 1));\n"
"    float4 n = texel(q, at + float2(0, 2)), o = texel(q, at + float2(1, 2));\n"
"    float B = light(b), C = light(c), E = light(e), F = light(f), G = light(g), H = light(h);\n"
"    float I = light(i), J = light(j), K = light(k), L = light(l), N = light(n), O = light(o);\n"
"    float2 dir = (float2)(0.0);\n"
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
"    float4 sum = (float4)(0.0);\n"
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
"    return float4(r.a > 0.0 ? r.rgb / r.a : (float3)(0.0), r.a);\n"
"}\n"
"#endif\n"
"float4 game_fragment(varying v) : SV_Target {\n"
"    float4 c = v.colour;\n"
"#if TEXTURED\n"
"    float2 uv = v.uv;\n"
"    float4 t;\n"
"#if PIECE\n"
"    float2 ax = ddx(uv), ay = ddy(uv);\n"
"    float2 wide = clamp(max(abs(ax), abs(ay)), edge, 0.5);\n"
"    uv = clamp(uv, v.piece.xy - 0.5 + wide, v.piece.zw + 0.5 - wide);\n"
"    t = tex.SampleGrad(smp, uv * uvscale, ax * uvscale, ay * uvscale);\n"
"#else\n"
"    t = tex.Sample(smp, uv * uvscale);\n"
"#endif\n"
"#if SMOOTH\n"
"    float2 onward = abs(ax) + abs(ay);\n"
"    if (max(onward.x, onward.y) < 0.9) t = smooth_piece(v.piece, v.uv);\n"
"#endif\n"
"    float a = talpha != 0 ? t.a * c.a : c.a;\n"
"    float3 rgb;\n"
"    if (func == 0) rgb = t.rgb * c.rgb;\n"
"    else if (func == 1) rgb = talpha != 0 ? lerp(c.rgb, t.rgb, t.a) : t.rgb;\n"
"    else if (func == 2) rgb = lerp(c.rgb, env, t.rgb);\n"
"    else if (func == 3) rgb = t.rgb;\n"
"    else rgb = t.rgb + c.rgb;\n"
"    if (func == 1) a = c.a;\n"
"    else if (func == 3) a = talpha != 0 ? t.a : c.a;\n"
"    if (twice != 0) rgb *= 2.0;\n"
"    c = float4(clamp(rgb, 0.0, 1.0), a);\n"
"#endif\n"
"    if (afunc >= 0) {\n"
"        int a = int(c.a * 255.0 + 0.5) & amask, r = aref & amask;\n"
"        bool ok = afunc == 1;\n"
"        if (afunc == 2) ok = a == r;\n"
"        else if (afunc == 3) ok = a != r;\n"
"        else if (afunc == 4) ok = a < r;\n"
"        else if (afunc == 5) ok = a <= r;\n"
"        else if (afunc == 6) ok = a > r;\n"
"        else if (afunc == 7) ok = a >= r;\n"
"        if (!ok) discard;\n"
"    }\n"
"    return float4(c.rgb * sfix, c.a);\n"
"}\n"
"struct flat { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"flat flat_vertex(uint i : SV_VertexID) {\n"
"    flat o;\n"
"    o.uv = float2(i & 1, i >> 1);\n"
"    o.pos = float4(lerp(rect.x, rect.z, o.uv.x), lerp(rect.y, rect.w, o.uv.y), 0, 1);\n"
"    return o;\n"
"}\n"
"float4 flat_fragment(flat v) : SV_Target {\n"
"    float4 c = tex.Sample(smp, v.uv);\n"
"    return SOLID ? float4(c.rgb, 1) : c;\n"
"}\n";

struct gpu_texture { ID3D11ShaderResourceView *v; };
struct gpu_vertices { ID3D11Buffer *b; };

static ID3D11Device *g_device;
static ID3D11DeviceContext *g_context;
static IDXGISwapChain2 *g_chain;
static HANDLE g_ready;                      /* the chain takes another picture */
static int g_tears;                         /* it can show one before the display is done with the last */
static atomic_int g_w, g_h, g_sized;
static ID3D11VertexShader *g_game_vert, *g_flat_vert, *g_ft_vert, *g_ft_full_vert;
static ID3D11PixelShader *g_game_frag[LOOKS], *g_flat_frag[2];
static ID3D11PixelShader *g_ft_frag[LOOKS], *g_ft_depth_ps, *g_ft_shade_ps, *g_ft_smooth_ps, *g_ft_bright_ps, *g_ft_down_ps, *g_ft_up_ps, *g_ft_tone_ps;
static ID3D11InputLayout *g_layout, *g_ft_layout;
static ID3D11Buffer *g_state, *g_moved, *g_place, *g_ft_cb;
static ID3D11ShaderResourceView *g_ft_white, *g_ft_stage;
static ID3D11SamplerState *g_flat_sampler;
static ID3D11RasterizerState *g_raster[3], *g_flat_raster;
static ID3D11BlendState *g_flat_blend;
static ID3D11DepthStencilState *g_flat_depth;

uint64_t gpu_window_flags(void) { return 0; }

static int bad(HRESULT r, const char *what) {
    if (SUCCEEDED(r)) return 0;
    fprintf(stderr, "d3d11: %s: 0x%08lX\n", what, (unsigned long)r);
    if (r == DXGI_ERROR_DEVICE_REMOVED) fprintf(stderr, "d3d11: removed: 0x%08lX\n", (unsigned long)ID3D11Device_GetDeviceRemovedReason(g_device));
    return 1;
}
#define DROP(x) do { if (x) { IUnknown_Release((IUnknown *)(x)); (x) = NULL; } } while (0)

static ID3DBlob *compile_src(const char *src, size_t len, const char *entry, const char *target, int look, int solid) {
    static pD3DCompile make;
    if (!make) {
        HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
        if (!m || !(make = (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile"))) { fprintf(stderr, "d3d11: no d3dcompiler_47.dll\n"); return NULL; }
    }
    const char l[2] = { (char)('0' + look), 0 }, s[2] = { (char)('0' + solid), 0 };
    const D3D_SHADER_MACRO with[] = { { "LOOK", l }, { "SOLID", s }, { NULL, NULL } };
    ID3DBlob *code = NULL, *said = NULL;
    const HRESULT r = make(src, len, entry, with, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &said);
    if (FAILED(r)) fprintf(stderr, "d3d11: %s: %s\n", entry, said ? (const char *)ID3D10Blob_GetBufferPointer(said) : "?");
    DROP(said);
    return code;
}

static ID3DBlob *compile(const char *entry, const char *target, int look, int solid) {
    return compile_src(SHADER, sizeof SHADER - 1, entry, target, look, solid);
}

static ID3D11Buffer *constants(UINT size);

static int ft_shaders(void) {
    const size_t n1 = sizeof SHADER - 1, n2 = sizeof FT_HLSL - 1;
    char *both = malloc(n1 + n2 + 4);
    if (!both) return -1;
    memcpy(both, SHADER, n1);
    both[n1] = '\n';
    memcpy(both + n1 + 1, FT_HLSL, n2);
    both[n1 + 1 + n2] = 0;
    const size_t n = n1 + 1 + n2;
    static const D3D11_INPUT_ELEMENT_DESC FT_AT[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(vertex, pos), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(vertex, piece), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(vertex, rgba), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "POSITION", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(vertex, pos), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 1, offsetof(vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 2, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    int ok = 1;
    ID3DBlob *b = compile_src(both, n, "ft_vertex", "vs_4_0", 0, 0);
    if (b) {
        ok &= !bad(ID3D11Device_CreateVertexShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &g_ft_vert), "ft_vertex");
        ok &= !bad(ID3D11Device_CreateInputLayout(g_device, FT_AT, ARRAYSIZE(FT_AT), ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &g_ft_layout), "ft_layout");
        DROP(b);
    } else ok = 0;
    if ((b = compile_src(both, n, "full_vertex", "vs_4_0", 0, 0))) {
        ok &= !bad(ID3D11Device_CreateVertexShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &g_ft_full_vert), "full_vertex");
        DROP(b);
    } else ok = 0;
    for (int i = 0; i < LOOKS; i++) {
        if ((b = compile_src(both, n, "ft_fragment", "ps_4_0", i, 0))) {
            ok &= !bad(ID3D11Device_CreatePixelShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &g_ft_frag[i]), "ft_fragment");
            DROP(b);
        } else ok = 0;
    }
    struct { const char *name; ID3D11PixelShader **out; } PS[] = {
        { "depth_fragment", &g_ft_depth_ps }, { "shade_fragment", &g_ft_shade_ps }, { "smooth_fragment", &g_ft_smooth_ps },
        { "bright_fragment", &g_ft_bright_ps }, { "down_fragment", &g_ft_down_ps }, { "up_fragment", &g_ft_up_ps }, { "tone_fragment", &g_ft_tone_ps } };
    for (size_t i = 0; i < ARRAYSIZE(PS); i++) {
        if ((b = compile_src(both, n, PS[i].name, "ps_4_0", 0, 0))) {
            ok &= !bad(ID3D11Device_CreatePixelShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, PS[i].out), PS[i].name);
            DROP(b);
        } else ok = 0;
    }
    free(both);
    if (ok) {
        g_ft_cb = constants((sizeof(ft_effect) + 15u) & ~15u);
        const uint32_t wpx = 0xFFFFFFFFu, spx = 0x80202020u;
        D3D11_SUBRESOURCE_DATA wd = { &wpx, 4, 0 }, sd = { &spx, 4, 0 };
        D3D11_TEXTURE2D_DESC td = { 1, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
        ID3D11Texture2D *t = NULL;
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(g_device, &td, &wd, &t))) { ID3D11Device_CreateShaderResourceView(g_device, (ID3D11Resource *)t, NULL, &g_ft_white); DROP(t); }
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(g_device, &td, &sd, &t))) { ID3D11Device_CreateShaderResourceView(g_device, (ID3D11Resource *)t, NULL, &g_ft_stage); DROP(t); }
    }
    return ok ? 0 : -1;
}

static int shaders(void) {
    static const D3D11_INPUT_ELEMENT_DESC AT[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(vertex, pos), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(vertex, piece), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(vertex, rgba), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "POSITION", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(vertex, pos), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 1, offsetof(vertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    ID3DBlob *b = compile("game_vertex", "vs_4_0", 0, 0);
    int no = !b;
    if (b) {
        no |= bad(ID3D11Device_CreateVertexShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &g_game_vert), "game_vertex");
        no |= bad(ID3D11Device_CreateInputLayout(g_device, AT, ARRAYSIZE(AT), ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &g_layout), "layout");
        DROP(b);
    }
    if ((b = compile("flat_vertex", "vs_4_0", 0, 0))) {
        no |= bad(ID3D11Device_CreateVertexShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &g_flat_vert), "flat_vertex");
        DROP(b);
    } else no = 1;
    for (int i = 0; i < LOOKS + 2; i++) {
        const int flat = i >= LOOKS;
        if (!(b = compile(flat ? "flat_fragment" : "game_fragment", "ps_4_0", flat ? 0 : i, flat ? i - LOOKS : 0))) return -1;
        no |= bad(ID3D11Device_CreatePixelShader(g_device, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, flat ? &g_flat_frag[i - LOOKS] : &g_game_frag[i]), "fragment");
        DROP(b);
    }
    return no ? -1 : 0;
}

static ID3D11Buffer *constants(UINT size) {
    const D3D11_BUFFER_DESC d = { size, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
    ID3D11Buffer *b = NULL;
    bad(ID3D11Device_CreateBuffer(g_device, &d, NULL, &b), "constants");
    return b;
}

static int open_chain(SDL_Window *window) {
    const HWND hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    IDXGIDevice1 *d = NULL;
    IDXGIAdapter *a = NULL;
    IDXGIFactory2 *f = NULL;
    IDXGIFactory5 *f5 = NULL;
    IDXGISwapChain1 *chain = NULL;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    if (bad(ID3D11Device_QueryInterface(g_device, &IID_IDXGIDevice1, (void **)&d), "device") || bad(IDXGIDevice1_GetAdapter(d, &a), "adapter") ||
        bad(IDXGIAdapter_GetParent(a, &IID_IDXGIFactory2, (void **)&f), "factory")) return -1;
    BOOL tears = FALSE;
    if (SUCCEEDED(IDXGIFactory2_QueryInterface(f, &IID_IDXGIFactory5, (void **)&f5))) {
        IDXGIFactory5_CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tears, sizeof tears);
        DROP(f5);
    }
    g_tears = tears;
    DXGI_SWAP_CHAIN_DESC1 s = { .Width = (UINT)w, .Height = (UINT)h, .Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc = { 1, 0 }, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
                                .BufferCount = 3, .Scaling = DXGI_SCALING_NONE, .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
                                .Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tears ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0) };
    const HRESULT r = IDXGIFactory2_CreateSwapChainForHwnd(f, (IUnknown *)g_device, hwnd, &s, NULL, NULL, &chain);
    IDXGIFactory2_MakeWindowAssociation(f, hwnd, DXGI_MWA_NO_ALT_ENTER);
    DROP(f); DROP(a); DROP(d);
    if (bad(r, "swap chain") || bad(IDXGISwapChain1_QueryInterface(chain, &IID_IDXGISwapChain2, (void **)&g_chain), "swap chain 2")) return -1;
    DROP(chain);
    IDXGISwapChain2_SetMaximumFrameLatency(g_chain, 1);
    g_ready = IDXGISwapChain2_GetFrameLatencyWaitableObject(g_chain);
    atomic_store(&g_w, w);
    atomic_store(&g_h, h);
    return 0;
}

int gpu_open(SDL_Window *window, int hidden, char *name, int size) {
    static const D3D_FEATURE_LEVEL LEVEL[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    /* The last way is Windows' own renderer without a GPU. */
    HRESULT r = E_FAIL;
    for (int i = 0; i < 2 && FAILED(r); i++)
        for (UINT skip = 0; skip < 2 && FAILED(r); skip++)
            r = D3D11CreateDevice(NULL, i ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, NULL, getenv("MEGPOID_GPU_DEBUG") ? D3D11_CREATE_DEVICE_DEBUG : 0,
                                  LEVEL + skip, ARRAYSIZE(LEVEL) - skip, D3D11_SDK_VERSION, &g_device, NULL, &g_context);
    if (bad(r, "no device")) return -1;
    IDXGIDevice *d = NULL;
    IDXGIAdapter *a = NULL;
    DXGI_ADAPTER_DESC what = { 0 };
    if (SUCCEEDED(ID3D11Device_QueryInterface(g_device, &IID_IDXGIDevice, (void **)&d)) && SUCCEEDED(IDXGIDevice_GetAdapter(d, &a))) IDXGIAdapter_GetDesc(a, &what);
    DROP(a); DROP(d);
    char utf8[256] = "?";
    WideCharToMultiByte(CP_UTF8, 0, what.Description, -1, utf8, sizeof utf8, NULL, NULL);
    snprintf(name, (size_t)size, "Direct3D 11, %s", utf8);
    /* Textures are made by other threads, but this has only the renderer's. */
    if (shaders()) return -1;
    if (ft_shaders() != 0) fprintf(stderr, "d3d11: future tone shaders unavailable\n");
    g_state = constants(sizeof(state));
    g_moved = constants(sizeof(moved));
    g_place = constants(16);
    for (int i = 0; i < 3; i++) {
        const D3D11_RASTERIZER_DESC s = { .FillMode = D3D11_FILL_SOLID, .CullMode = i == CULL_NONE ? D3D11_CULL_NONE : D3D11_CULL_BACK, .FrontCounterClockwise = i == CULL_CLOCKWISE,
                                          .DepthClipEnable = FALSE, .ScissorEnable = TRUE, .MultisampleEnable = TRUE };
        if (bad(ID3D11Device_CreateRasterizerState(g_device, &s, &g_raster[i]), "rasterizer")) return -1;
    }
    const D3D11_RASTERIZER_DESC flat = { .FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE, .DepthClipEnable = TRUE };
    const D3D11_SAMPLER_DESC smooth = { .Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
                                        .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, .ComparisonFunc = D3D11_COMPARISON_NEVER };
    const D3D11_BLEND_DESC over = { .RenderTarget[0] = { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA,
                                                         D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL } };
    const D3D11_DEPTH_STENCIL_DESC none = { .DepthFunc = D3D11_COMPARISON_ALWAYS };
    if (!g_state || !g_moved || !g_place || bad(ID3D11Device_CreateRasterizerState(g_device, &flat, &g_flat_raster), "rasterizer") ||
        bad(ID3D11Device_CreateSamplerState(g_device, &smooth, &g_flat_sampler), "sampler") || bad(ID3D11Device_CreateBlendState(g_device, &over, &g_flat_blend), "blending") ||
        bad(ID3D11Device_CreateDepthStencilState(g_device, &none, &g_flat_depth), "depth")) return -1;
    return hidden ? 0 : open_chain(window);
}

/* ---- what is given to the GPU ---------------------------------------------------- */

gpu_texture *gpu_texture_new(const uint32_t *px, int w, int h, int mips, int bgra) {
    D3D11_SUBRESOURCE_DATA in[16] = { { px, (UINT)w * 4, 0 } };
    uint32_t *smaller = NULL;
    UINT levels = 1;
    if (mips && (w > 1 || h > 1)) {
        smaller = malloc(((size_t)w * (size_t)h / 2 + (size_t)w + (size_t)h + 16) * 4);
        uint32_t *to = smaller;
        const uint32_t *from = px;
        for (int x = w, y = h; to && (x > 1 || y > 1) && levels < 16; levels++) {
            gpu_halve(from, x, y, to);
            x = x > 1 ? x / 2 : 1;
            y = y > 1 ? y / 2 : 1;
            in[levels] = (D3D11_SUBRESOURCE_DATA){ to, (UINT)x * 4, 0 };
            from = to;
            to += (size_t)x * (size_t)y;
        }
    }
    const D3D11_TEXTURE2D_DESC d = { (UINT)w, (UINT)h, levels, 1, bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    ID3D11Texture2D *t = NULL;
    gpu_texture *g = calloc(1, sizeof *g);
    if (g && (bad(ID3D11Device_CreateTexture2D(g_device, &d, in, &t), "texture") || bad(ID3D11Device_CreateShaderResourceView(g_device, (ID3D11Resource *)t, NULL, &g->v), "view"))) {
        free(g);
        g = NULL;
    }
    DROP(t);
    free(smaller);
    return g;
}

/* What the context still draws with stays until it is done. */
void gpu_texture_free(gpu_texture *t) { DROP(t->v); free(t); }

int gpu_can_sample(int n) {
    UINT a = 0, b = 0;
    ID3D11Device_CheckMultisampleQualityLevels(g_device, DXGI_FORMAT_B8G8R8A8_UNORM, (UINT)n, &a);
    ID3D11Device_CheckMultisampleQualityLevels(g_device, DXGI_FORMAT_D32_FLOAT, (UINT)n, &b);
    return a && b;
}

gpu_vertices *gpu_vertices_new(const vertex *v, int n) {
    const D3D11_BUFFER_DESC d = { (UINT)((size_t)n * sizeof *v), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
    const D3D11_SUBRESOURCE_DATA in = { v, 0, 0 };
    gpu_vertices *g = calloc(1, sizeof *g);
    if (g && bad(ID3D11Device_CreateBuffer(g_device, &d, &in, &g->b), "vertices")) { free(g); g = NULL; }
    return g;
}

void gpu_vertices_free(gpu_vertices *v) { DROP(v->b); free(v); }

/* ---- what is made once and kept -------------------------------------------------- */

static ID3D11BlendState *blend_state(uint32_t key) {
    static struct { uint32_t key; ID3D11BlendState *b; } made[256];
    static int count;
    for (int i = 0; i < count; i++) if (made[i].key == key) return made[i].b;
    /* Codes 6 to 9 are of twice the alpha, which there is no factor for. The game uses none. */
    static const D3D11_BLEND SRC[16] = {
        D3D11_BLEND_DEST_COLOR, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_DEST_ALPHA, D3D11_BLEND_INV_DEST_ALPHA,
        D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_DEST_ALPHA, D3D11_BLEND_INV_DEST_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_BLEND_FACTOR };
    static const D3D11_BLEND DST[16] = {
        D3D11_BLEND_SRC_COLOR, D3D11_BLEND_INV_SRC_COLOR, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_DEST_ALPHA, D3D11_BLEND_INV_DEST_ALPHA,
        D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_DEST_ALPHA, D3D11_BLEND_INV_DEST_ALPHA, D3D11_BLEND_BLEND_FACTOR };
    static const D3D11_BLEND_OP OP[16] = { D3D11_BLEND_OP_ADD, D3D11_BLEND_OP_SUBTRACT, D3D11_BLEND_OP_REV_SUBTRACT, D3D11_BLEND_OP_MIN, D3D11_BLEND_OP_MAX, D3D11_BLEND_OP_ADD };
    const int on = (key & BLEND_ON) != 0;
    const D3D11_BLEND_DESC d = { .RenderTarget[0] = { on, on ? SRC[key >> 4 & 15] : D3D11_BLEND_ONE, on ? DST[key >> 8 & 15] : D3D11_BLEND_ZERO, on ? OP[key >> 12 & 15] : D3D11_BLEND_OP_ADD,
        D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, (UINT8)((key & BLEND_RGB ? 7 : 0) | (key & BLEND_ALPHA ? 8 : 0)) } };
    ID3D11BlendState *b = NULL;
    if (bad(ID3D11Device_CreateBlendState(g_device, &d, &b), "blending") || count == ARRAYSIZE(made)) return b;
    made[count].key = key;
    return made[count++].b = b;
}

static ID3D11DepthStencilState *depth_state(int which) {
    static ID3D11DepthStencilState *made[DEPTHS];
    static const D3D11_COMPARISON_FUNC FUNC[8] = { D3D11_COMPARISON_NEVER, D3D11_COMPARISON_ALWAYS, D3D11_COMPARISON_EQUAL, D3D11_COMPARISON_NOT_EQUAL,
                                                   D3D11_COMPARISON_LESS, D3D11_COMPARISON_LESS_EQUAL, D3D11_COMPARISON_GREATER, D3D11_COMPARISON_GREATER_EQUAL };
    const D3D11_DEPTH_STENCIL_DESC d = { .DepthEnable = TRUE, .DepthWriteMask = which & DEPTH_WRITE ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO, .DepthFunc = FUNC[which & 7] };
    if (!made[which]) bad(ID3D11Device_CreateDepthStencilState(g_device, &d, &made[which]), "depth");
    return made[which];
}

static ID3D11SamplerState *sampler(int key) {
    static ID3D11SamplerState *made[SAMPLERS];
    const D3D11_SAMPLER_DESC d = {
        .Filter = key & SAMPLE_SHARP ? D3D11_FILTER_ANISOTROPIC : D3D11_ENCODE_BASIC_FILTER(key & SAMPLE_MIN ? D3D11_FILTER_TYPE_LINEAR : D3D11_FILTER_TYPE_POINT,
            key & SAMPLE_MAG ? D3D11_FILTER_TYPE_LINEAR : D3D11_FILTER_TYPE_POINT, key & SAMPLE_MIPS ? D3D11_FILTER_TYPE_LINEAR : D3D11_FILTER_TYPE_POINT, FALSE),
        .AddressU = key & SAMPLE_CLAMP_U ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP, .AddressV = key & SAMPLE_CLAMP_V ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP,
        .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, .MaxAnisotropy = 16, .ComparisonFunc = D3D11_COMPARISON_NEVER, .MaxLOD = key & SAMPLE_MIPS ? D3D11_FLOAT32_MAX : 0 };
    if (!made[key]) bad(ID3D11Device_CreateSamplerState(g_device, &d, &made[key]), "sampler");
    return made[key];
}

typedef struct { ID3D11Texture2D *t; ID3D11RenderTargetView *colour; ID3D11DepthStencilView *depth; ID3D11ShaderResourceView *seen; int w, h, samples; } target;

/* 0 if there is none. */
static int fitting(target *t, int w, int h, int samples, DXGI_FORMAT format, UINT bind) {
    if (t->t && t->w == w && t->h == h && t->samples == samples) return 1;
    DROP(t->colour); DROP(t->depth); DROP(t->seen); DROP(t->t);
    const D3D11_TEXTURE2D_DESC d = { (UINT)w, (UINT)h, 1, 1, format, { (UINT)samples, 0 }, D3D11_USAGE_DEFAULT, bind, 0, 0 };
    ID3D11Resource *r = NULL;
    if (bad(ID3D11Device_CreateTexture2D(g_device, &d, NULL, &t->t), "target")) return 0;
    r = (ID3D11Resource *)t->t;
    t->w = w;
    t->h = h;
    t->samples = samples;
    const D3D11_DEPTH_STENCIL_VIEW_DESC dsvd = { .Format = DXGI_FORMAT_D32_FLOAT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D };
    const D3D11_SHADER_RESOURCE_VIEW_DESC srvd = { .Format = DXGI_FORMAT_R32_FLOAT, .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, .Texture2D = { 0, 1 } };
    const int typeless = format == DXGI_FORMAT_R32_TYPELESS;
    return !((bind & D3D11_BIND_RENDER_TARGET && bad(ID3D11Device_CreateRenderTargetView(g_device, r, NULL, &t->colour), "target")) ||
             (bind & D3D11_BIND_DEPTH_STENCIL && bad(ID3D11Device_CreateDepthStencilView(g_device, r, typeless ? &dsvd : NULL, &t->depth), "depth")) ||
             (bind & D3D11_BIND_SHADER_RESOURCE && bad(ID3D11Device_CreateShaderResourceView(g_device, r, typeless ? &srvd : NULL, &t->seen), "view")));
}

/* ---- drawing --------------------------------------------------------------------- */

static void say(ID3D11Buffer *b, const void *what, size_t n) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ID3D11DeviceContext_Map(g_context, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, what, n);
    ID3D11DeviceContext_Unmap(g_context, (ID3D11Resource *)b, 0);
}

static void encode_draws(const gpu_picture *p) {
    ID3D11DeviceContext *c = g_context;
    const D3D11_VIEWPORT view = { (float)p->view[0], (float)p->view[1], (float)p->view[2], (float)p->view[3], 0, 1 };
    const UINT step[2] = { sizeof(vertex), sizeof(vertex) };
    ID3D11DeviceContext_RSSetViewports(c, 1, &view);
    ID3D11DeviceContext_IASetInputLayout(c, g_layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_game_vert, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 1, &g_moved);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 1, 1, &g_state);
    const gpu_texture *shown = NULL;
    const state *said = NULL;
    const moved *way = NULL;
    const int *cut = NULL;
    int look = -1, depth = -1, cull = -1, sampled = -1;
    int64_t blend = -1, colour = -1;
    for (int i = 0; i < p->count; i++) {
        const gpu_draw *d = &p->draws[i];
        if (d->look != look) ID3D11DeviceContext_PSSetShader(c, g_game_frag[look = d->look], NULL, 0);
        if (d->depth != depth) ID3D11DeviceContext_OMSetDepthStencilState(c, depth_state(depth = d->depth), 0);
        if (d->cull != cull) ID3D11DeviceContext_RSSetState(c, g_raster[cull = d->cull]);
        if (d->blend != blend || d->constant != colour) {
            blend = d->blend;
            colour = d->constant;
            const float f[4] = { (float)(colour & 255) / 255.0f, (float)(colour >> 8 & 255) / 255.0f, (float)(colour >> 16 & 255) / 255.0f, 1 };
            ID3D11DeviceContext_OMSetBlendState(c, blend_state(d->blend), f, 0xFFFFFFFF);
        }
        if (d->texture && d->texture != shown) { shown = d->texture; ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &shown->v); }
        if (d->texture && d->sampler != sampled) { ID3D11SamplerState *s = sampler(sampled = d->sampler); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &s); }
        if (!cut || memcmp(cut, d->cut, sizeof d->cut)) {
            cut = d->cut;
            const D3D11_RECT r = { cut[0], cut[1], cut[0] + cut[2], cut[1] + cut[3] };
            ID3D11DeviceContext_RSSetScissorRects(c, 1, &r);
        }
        if (!said || memcmp(said, &d->s, sizeof *said)) say(g_state, said = &d->s, sizeof *said);
        if (!way || memcmp(way, &d->m, sizeof *way)) say(g_moved, way = &d->m, sizeof *way);
        const UINT first = (UINT)d->first * (UINT)sizeof(vertex);
        ID3D11Buffer *const from[2] = { p->now->b, d->was >= 0 && !d->same ? p->before->b : p->now->b };
        const UINT at[2] = { first, d->was >= 0 ? (UINT)d->was * (UINT)sizeof(vertex) : first };
        ID3D11DeviceContext_IASetVertexBuffers(c, 0, 2, from, step, at);
        ID3D11DeviceContext_Draw(c, (UINT)d->count, 0);
    }
}

static void encode_flat(ID3D11ShaderResourceView *t, const float rect[4]) {
    say(g_place, rect, 4 * sizeof *rect);
    ID3D11DeviceContext_PSSetShaderResources(g_context, 0, 1, &t);
    ID3D11DeviceContext_Draw(g_context, 4, 0);
}

static void ft_pass4(ID3D11PixelShader *ps, target *dst, ID3D11ShaderResourceView *t0, ID3D11ShaderResourceView *t1, ID3D11ShaderResourceView *t2, ID3D11ShaderResourceView *t3, const ft_effect *fx) {
    ID3D11DeviceContext *c = g_context;
    ID3D11ShaderResourceView *const none[4] = { NULL, NULL, NULL, NULL };
    const D3D11_VIEWPORT vp = { 0, 0, (float)dst->w, (float)dst->h, 0, 1 };
    say(g_ft_cb, fx, sizeof *fx);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 4, none);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &dst->colour, NULL);
    ID3D11DeviceContext_RSSetViewports(c, 1, &vp);
    ID3D11DeviceContext_RSSetState(c, g_flat_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_flat_depth, 0);
    ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xFFFFFFFF);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_ft_full_vert, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 3, 1, &g_ft_cb);
    ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_flat_sampler);
    ID3D11DeviceContext_PSSetSamplers(c, 1, 1, &g_flat_sampler);
    ID3D11ShaderResourceView *const srvs[4] = { t0, t1, t2, t3 };
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 4, srvs);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 4, none);
}
static void ft_pass(ID3D11PixelShader *ps, target *dst, ID3D11ShaderResourceView *t0, ID3D11ShaderResourceView *t1, ID3D11ShaderResourceView *t2, const ft_effect *fx) {
    ft_pass4(ps, dst, t0, t1, t2, NULL, fx);
}

static void encode_ft(ID3D11RenderTargetView *seen, const gpu_picture *q) {
    static target ft_color, ft_normal, ft_depth, ft_w, ft_shade, ft_shade2, ft_bloom[5], ft_up[4], ft_out;
    static ID3D11Buffer *ft_nb;
    static UINT ft_ncap;
    static const float BLACK[4] = { 0, 0, 0, 1 }, NORM0[4] = { 0.5f, 0.5f, 0, 0 };
    ID3D11DeviceContext *c = g_context;
    const int tw = q->tw, th = q->th, hw = tw / 2 > 0 ? tw / 2 : 1, hh = th / 2 > 0 ? th / 2 : 1;
    const UINT rs = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (!fitting(&ft_color, tw, th, 1, DXGI_FORMAT_B8G8R8A8_UNORM, rs) ||
        !fitting(&ft_normal, tw, th, 1, DXGI_FORMAT_R8G8B8A8_UNORM, rs) ||
        !fitting(&ft_depth, tw, th, 1, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE) ||
        !fitting(&ft_w, hw, hh, 1, DXGI_FORMAT_R32_FLOAT, rs) ||
        !fitting(&ft_shade, hw, hh, 1, DXGI_FORMAT_R8G8_UNORM, rs) ||
        !fitting(&ft_shade2, hw, hh, 1, DXGI_FORMAT_R8G8_UNORM, rs) ||
        !fitting(&ft_out, tw, th, 1, DXGI_FORMAT_B8G8R8A8_UNORM, rs)) return;
    for (int i = 0; i < 5; i++) {
        const int bw = tw >> (i + 1) > 0 ? tw >> (i + 1) : 1, bh = th >> (i + 1) > 0 ? th >> (i + 1) : 1;
        if (!fitting(&ft_bloom[i], bw, bh, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, rs)) return;
        if (i < 4 && !fitting(&ft_up[i], bw, bh, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, rs)) return;
    }
    const UINT nbytes = (UINT)((q->ft_normal_count > 0 ? q->ft_normal_count : 1) * 3 * sizeof(float));
    if (nbytes > ft_ncap) {
        DROP(ft_nb);
        ft_ncap = nbytes + 65536;
        const D3D11_BUFFER_DESC bd = { ft_ncap, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        if (bad(ID3D11Device_CreateBuffer(g_device, &bd, NULL, &ft_nb), "ft_normals")) return;
    }
    if (q->ft_normals && q->ft_normal_count > 0) say(ft_nb, q->ft_normals, nbytes);
    ft_effect fx;
    ft_effect_defaults(&fx, q->ft_proj, q->view, tw, th, q->ft_frame);
    ID3D11RenderTargetView *const mrt[2] = { ft_color.colour, ft_normal.colour };
    ID3D11DeviceContext_OMSetRenderTargets(c, 2, mrt, ft_depth.depth);
    ID3D11DeviceContext_ClearRenderTargetView(c, ft_color.colour, BLACK);
    ID3D11DeviceContext_ClearRenderTargetView(c, ft_normal.colour, NORM0);
    ID3D11DeviceContext_ClearDepthStencilView(c, ft_depth.depth, D3D11_CLEAR_DEPTH, 0, 0);
    const D3D11_VIEWPORT vp = { (float)q->view[0], (float)q->view[1], (float)q->view[2], (float)q->view[3], 0, 1 };
    ID3D11DeviceContext_RSSetViewports(c, 1, &vp);
    ID3D11DeviceContext_IASetInputLayout(c, g_ft_layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_ft_vert, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 1, &g_moved);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 3, 1, &g_ft_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 1, 1, &g_state);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 3, 1, &g_ft_cb);
    ID3D11DeviceContext_PSSetShaderResources(c, 4, 1, &g_ft_stage);
    ID3D11DeviceContext_PSSetShaderResources(c, 5, 1, &g_ft_white);
    const UINT step[3] = { sizeof(vertex), sizeof(vertex), 3 * sizeof(float) };
    int look = -1, depth = -1, cull = -1, sampled = -1;
    int64_t blend = -1, colour = -1;
    const gpu_texture *shown = NULL;
    const int *cut = NULL;
    for (int i = 0; i < q->count; i++) {
        const gpu_draw *d = &q->draws[i];
        if (d->look != look) ID3D11DeviceContext_PSSetShader(c, g_ft_frag[look = d->look], NULL, 0);
        if (d->depth != depth) ID3D11DeviceContext_OMSetDepthStencilState(c, depth_state(depth = d->depth), 0);
        if (d->cull != cull) ID3D11DeviceContext_RSSetState(c, g_raster[cull = d->cull]);
        if (d->blend != blend || d->constant != colour) {
            blend = d->blend; colour = d->constant;
            const float f[4] = { (float)(colour & 255) / 255.0f, (float)(colour >> 8 & 255) / 255.0f, (float)(colour >> 16 & 255) / 255.0f, 1 };
            ID3D11DeviceContext_OMSetBlendState(c, blend_state(d->blend), f, 0xFFFFFFFF);
        }
        if (d->texture && d->texture != shown) { shown = d->texture; ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &shown->v); }
        if (d->texture && d->sampler != sampled) { ID3D11SamplerState *s = sampler(sampled = d->sampler); ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &s); }
        if (!cut || memcmp(cut, d->cut, sizeof d->cut)) { cut = d->cut; const D3D11_RECT r = { cut[0], cut[1], cut[0] + cut[2], cut[1] + cut[3] }; ID3D11DeviceContext_RSSetScissorRects(c, 1, &r); }
        fx.lit = d->ft_lit; fx.additive = d->ft_additive; fx.dancer = d->ft_dancer; fx.part = d->ft_part; fx.triangle_size = d->ft_tri_size;
        say(g_ft_cb, &fx, sizeof fx);
        say(g_state, &d->s, sizeof d->s);
        say(g_moved, &d->m, sizeof d->m);
        ID3D11Buffer *const from[3] = { q->now->b, d->was >= 0 && !d->same ? q->before->b : q->now->b, ft_nb };
        const UINT at[3] = { (UINT)d->first * (UINT)sizeof(vertex), (UINT)(d->was >= 0 ? d->was : d->first) * (UINT)sizeof(vertex), (UINT)d->first * 3u * (UINT)sizeof(float) };
        ID3D11DeviceContext_IASetVertexBuffers(c, 0, 3, from, step, at);
        ID3D11DeviceContext_Draw(c, (UINT)d->count, 0);
    }
    ft_effect sfx = fx;
    sfx.source_size[0] = (float)hw; sfx.source_size[1] = (float)hh; sfx.source_size[2] = 1.0f / hw; sfx.source_size[3] = 1.0f / hh;
    ft_pass4(g_ft_depth_ps, &ft_w, NULL, NULL, NULL, ft_depth.seen, &fx);
    ft_pass(g_ft_shade_ps, &ft_shade, ft_w.seen, ft_normal.seen, NULL, &sfx);
    ft_pass(g_ft_smooth_ps, &ft_shade2, ft_shade.seen, ft_w.seen, NULL, &sfx);
    ft_pass(g_ft_bright_ps, &ft_bloom[0], ft_color.seen, ft_normal.seen, NULL, &sfx);
    for (int i = 1; i < 5; i++) {
        ft_effect bfx = fx;
        bfx.source_size[0] = (float)ft_bloom[i - 1].w; bfx.source_size[1] = (float)ft_bloom[i - 1].h;
        bfx.source_size[2] = 1.0f / bfx.source_size[0]; bfx.source_size[3] = 1.0f / bfx.source_size[1];
        ft_pass(g_ft_down_ps, &ft_bloom[i], ft_bloom[i - 1].seen, NULL, NULL, &bfx);
    }
    target *bloom_final = &ft_bloom[4];
    for (int i = 3; i >= 0; i--) {
        ft_effect ufx = fx;
        ufx.source_size[0] = (float)bloom_final->w; ufx.source_size[1] = (float)bloom_final->h;
        ufx.source_size[2] = 1.0f / ufx.source_size[0]; ufx.source_size[3] = 1.0f / ufx.source_size[1];
        ft_pass(g_ft_up_ps, &ft_up[i], bloom_final->seen, NULL, NULL, &ufx);
        bloom_final = &ft_up[i];
    }
    fx.fakehdr = 0.0f;
    ft_pass(g_ft_tone_ps, &ft_out, ft_color.seen, bloom_final->seen, ft_shade2.seen, &fx);
    const D3D11_VIEWPORT whole = { 0, 0, (float)q->w, (float)q->h, 0, 1 };
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &seen, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(c, seen, BLACK);
    ID3D11DeviceContext_RSSetViewports(c, 1, &whole);
    ID3D11DeviceContext_RSSetState(c, g_flat_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_flat_depth, 0);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(c, g_flat_vert, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 2, 1, &g_place);
    ID3D11DeviceContext_PSSetShader(c, g_flat_frag[1], NULL, 0);
    ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_flat_sampler);
    ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xFFFFFFFF);
    static const float FULL[4] = { -1, 1, 1, -1 };
    encode_flat(ft_out.seen, q->between ? q->rect : FULL);
    if (q->overs) {
        ID3D11DeviceContext_PSSetShader(c, g_flat_frag[0], NULL, 0);
        ID3D11DeviceContext_OMSetBlendState(c, g_flat_blend, NULL, 0xFFFFFFFF);
        for (int i = 0; i < q->overs; i++) encode_flat(q->over[i].t->v, q->over[i].rect);
    }
}

/* `aside`: for a texture. It has targets of its own, as its size is another than the window's. */
static void encode(ID3D11Texture2D *out, ID3D11RenderTargetView *seen, const gpu_picture *q, int aside) {
    if (q->ft_on && g_ft_tone_ps && !aside && q->count > 0) { encode_ft(seen, q); return; }
    static target manys[2], depths[2], middle;
    target *const many = &manys[aside], *const depth = &depths[aside];
    static const float BLACK[4] = { 0, 0, 0, 1 };
    ID3D11DeviceContext *c = g_context;
    ID3D11ShaderResourceView *const nothing = NULL;
    const DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (q->between && !fitting(&middle, q->tw, q->th, 1, format, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE)) return;
    if (q->samples > 1 && !fitting(many, q->tw, q->th, q->samples, format, D3D11_BIND_RENDER_TARGET)) return;
    if (!fitting(depth, q->tw, q->th, q->samples, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL)) return;
    ID3D11Texture2D *to = q->between ? middle.t : out;
    ID3D11RenderTargetView *on = q->samples > 1 ? many->colour : q->between ? middle.colour : seen;
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &nothing);       /* it may be the picture in between */
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &on, depth->depth);
    ID3D11DeviceContext_ClearRenderTargetView(c, on, BLACK);
    ID3D11DeviceContext_ClearDepthStencilView(c, depth->depth, D3D11_CLEAR_DEPTH, 0, 0);
    if (q->count) encode_draws(q);
    if (q->samples > 1) ID3D11DeviceContext_ResolveSubresource(c, (ID3D11Resource *)to, 0, (ID3D11Resource *)many->t, 0, format);

    if (!q->between && !q->overs) return;
    const D3D11_VIEWPORT whole = { 0, 0, (float)q->w, (float)q->h, 0, 1 };
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &seen, NULL);
    if (q->between) ID3D11DeviceContext_ClearRenderTargetView(c, seen, BLACK);
    ID3D11DeviceContext_RSSetViewports(c, 1, &whole);
    ID3D11DeviceContext_RSSetState(c, g_flat_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_flat_depth, 0);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(c, g_flat_vert, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 2, 1, &g_place);
    ID3D11DeviceContext_PSSetSamplers(c, 0, 1, &g_flat_sampler);
    if (q->between) {
        ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xFFFFFFFF);
        ID3D11DeviceContext_PSSetShader(c, g_flat_frag[1], NULL, 0);
        encode_flat(middle.seen, q->rect);
    }
    ID3D11DeviceContext_OMSetBlendState(c, g_flat_blend, NULL, 0xFFFFFFFF);
    ID3D11DeviceContext_PSSetShader(c, g_flat_frag[0], NULL, 0);
    for (int i = 0; i < q->overs; i++) encode_flat(q->over[i].t->v, q->over[i].rect);
}

int gpu_draw_off(const gpu_picture *p, uint32_t *read) {
    static target off;
    if (!fitting(&off, p->w, p->h, 1, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET)) return -1;
    encode(off.t, off.colour, p, 0);
    if (!read) {                /* until it is done, for those who time it */
        static ID3D11Query *done;
        const D3D11_QUERY_DESC q = { D3D11_QUERY_EVENT, 0 };
        if (!done && bad(ID3D11Device_CreateQuery(g_device, &q, &done), "waiting")) { ID3D11DeviceContext_Flush(g_context); return 0; }
        ID3D11DeviceContext_End(g_context, (ID3D11Asynchronous *)done);
        while (ID3D11DeviceContext_GetData(g_context, (ID3D11Asynchronous *)done, NULL, 0, 0) == S_FALSE) Sleep(0);
        return 0;
    }
    const D3D11_TEXTURE2D_DESC d = { (UINT)p->w, (UINT)p->h, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0 };
    ID3D11Texture2D *t = NULL;
    D3D11_MAPPED_SUBRESOURCE m;
    if (bad(ID3D11Device_CreateTexture2D(g_device, &d, NULL, &t), "reading")) return -1;
    ID3D11DeviceContext_CopyResource(g_context, (ID3D11Resource *)t, (ID3D11Resource *)off.t);
    const int no = bad(ID3D11DeviceContext_Map(g_context, (ID3D11Resource *)t, 0, D3D11_MAP_READ, 0, &m), "reading");
    if (!no) {
        for (int y = 0; y < p->h; y++) {
            const uint32_t *px = (const uint32_t *)(const void *)((const uint8_t *)m.pData + (size_t)y * m.RowPitch);
            for (int x = 0; x < p->w; x++) *read++ = (px[x] & 0xFF00FF00) | (px[x] >> 16 & 255) | (px[x] & 255) << 16;
        }
        ID3D11DeviceContext_Unmap(g_context, (ID3D11Resource *)t, 0);
    }
    DROP(t);
    return no ? -1 : 0;
}

gpu_texture *gpu_draw_texture(const gpu_picture *p) {
    const D3D11_TEXTURE2D_DESC d = { (UINT)p->w, (UINT)p->h, 0, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT,
                                     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS };
    ID3D11Texture2D *t = NULL;
    ID3D11RenderTargetView *on = NULL;
    gpu_texture *g = calloc(1, sizeof *g);
    if (g && (bad(ID3D11Device_CreateTexture2D(g_device, &d, NULL, &t), "texture") || bad(ID3D11Device_CreateRenderTargetView(g_device, (ID3D11Resource *)t, NULL, &on), "target") ||
              bad(ID3D11Device_CreateShaderResourceView(g_device, (ID3D11Resource *)t, NULL, &g->v), "view"))) {
        free(g);
        g = NULL;
    }
    if (g) {
        encode(t, on, p, 1);
        ID3D11DeviceContext_OMSetRenderTargets(g_context, 0, NULL, NULL);
        ID3D11DeviceContext_GenerateMips(g_context, g->v);
    }
    DROP(on);
    DROP(t);
    return g;
}

typedef struct { ID3D11Texture2D *t; ID3D11RenderTargetView *v; } window_out;

void gpu_draw_window(const gpu_picture *p, void *out) {
    const window_out *o = out;
    encode(o->t, o->v, p, 0);
}

void gpu_resized(int w, int h) {
    const int was_w = atomic_exchange(&g_w, w), was_h = atomic_exchange(&g_h, h);
    if (was_w != w || was_h != h) atomic_store(&g_sized, 1);
}

static double refresh(void) {
    IDXGIOutput *o = NULL;
    DXGI_OUTPUT_DESC d;
    DEVMODEW m = { .dmSize = sizeof m };
    double hz = 60;
    if (SUCCEEDED(IDXGISwapChain2_GetContainingOutput(g_chain, &o))) {
        if (SUCCEEDED(IDXGIOutput_GetDesc(o, &d)) && EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &m) && m.dmDisplayFrequency > 20) hz = m.dmDisplayFrequency;
        DROP(o);
    }
    return hz;
}

void gpu_run(void (*present)(void *, int, int, double)) {
    double last = 0, period = 1 / refresh();
    unsigned count = 0;
    for (;;) {
        const int sync = settings_get(SET_VSYNC);
        if (atomic_exchange(&g_sized, 0) || ++count % 512 == 0) {
            DXGI_SWAP_CHAIN_DESC1 d;
            IDXGISwapChain2_GetDesc1(g_chain, &d);
            const UINT w = (UINT)atomic_load(&g_w), h = (UINT)atomic_load(&g_h);
            if (d.Width != w || d.Height != h) {
                ID3D11DeviceContext_ClearState(g_context);
                ID3D11DeviceContext_Flush(g_context);
                bad(IDXGISwapChain2_ResizeBuffers(g_chain, 0, w, h, DXGI_FORMAT_UNKNOWN, d.Flags), "new size");
            }
            period = 1 / refresh();
        }
        WaitForSingleObjectEx(g_ready, 100, TRUE);
        if (sync || settings_get(SET_FPS) != RATE_DISPLAY) pace_hold(last, period, sync);
        window_out o = { NULL, NULL };
        D3D11_TEXTURE2D_DESC d;
        if (bad(IDXGISwapChain2_GetBuffer(g_chain, 0, &IID_ID3D11Texture2D, (void **)&o.t), "picture") ||
            bad(ID3D11Device_CreateRenderTargetView(g_device, (ID3D11Resource *)o.t, NULL, &o.v), "picture")) { DROP(o.t); sleep_seconds(0.1); continue; }
        ID3D11Texture2D_GetDesc(o.t, &d);
        last = sync ? gpu_steady(now_seconds(), period) + period : now_seconds();
        present(&o, (int)d.Width, (int)d.Height, last);
        ID3D11DeviceContext_OMSetRenderTargets(g_context, 0, NULL, NULL);
        DROP(o.v);
        DROP(o.t);
        const HRESULT r = IDXGISwapChain2_Present(g_chain, sync ? 1 : 0, !sync && g_tears ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (r == DXGI_STATUS_OCCLUDED) sleep_seconds(0.05); else if (bad(r, "showing")) sleep_seconds(0.5);
    }
}
