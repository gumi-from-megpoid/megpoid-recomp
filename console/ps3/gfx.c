/* PlayStation 3 RSX/GCM video output with 16:9 and 4:3 aspect support. */
#include "../rt/gfx.h"
#include "ps3.h"

#include <rsx/rsx.h>
#include <sysutil/video.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#define PSP_W 480
#define PSP_H 272
#define FB_COUNT 2

static gcmContextData *g_ctx;
static void *g_host_mem;
static u32 g_fb_offset[FB_COUNT];
static u32 *g_fb[FB_COUNT];
static int g_fb_w = 1280, g_fb_h = 720;
static u32 g_fb_pitch;
static int g_cur_fb;
static int g_aspect_4_3;
static u32 g_frame_buf[PSP_W * PSP_H];

static void wait_flip(void) {
    while (gcmGetFlipStatus() != 0) usleep(200);
    gcmResetFlipStatus();
}

int ps3_gfx_init(int aspect_4_3) {
    g_aspect_4_3 = aspect_4_3 != 0;
    videoState state;
    videoResolution res;
    if (videoGetState(0, 0, &state) != 0) return -1;
    if (videoGetResolution(state.displayMode.resolution, &res) != 0) return -1;
    g_fb_w = res.width;
    g_fb_h = res.height;

    videoConfiguration vcfg;
    memset(&vcfg, 0, sizeof vcfg);
    vcfg.resolution = state.displayMode.resolution;
    vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    vcfg.pitch = (u32)g_fb_w * 4;
    vcfg.aspect = g_aspect_4_3 ? VIDEO_ASPECT_4_3 : VIDEO_ASPECT_16_9;
    if (videoConfigure(0, &vcfg, NULL, 0) != 0) return -1;

    g_host_mem = memalign(1024 * 1024, 16 * 1024 * 1024);
    if (!g_host_mem) return -1;
    g_ctx = rsxInit(0x10000, 16 * 1024 * 1024, g_host_mem);
    if (!g_ctx) return -1;

    g_fb_pitch = (u32)g_fb_w * 4;
    for (int i = 0; i < FB_COUNT; i++) {
        g_fb[i] = rsxMemalign(64, g_fb_pitch * (u32)g_fb_h);
        if (!g_fb[i]) return -1;
        rsxAddressToOffset(g_fb[i], &g_fb_offset[i]);
        gcmSetDisplayBuffer((u8)i, g_fb_offset[i], g_fb_pitch, (u32)g_fb_w, (u32)g_fb_h);
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    gcmResetFlipStatus();
    return 0;
}

void ps3_gfx_set_aspect(int aspect_4_3) {
    g_aspect_4_3 = aspect_4_3 != 0;
}

void ps3_gfx_shutdown(void) {
    if (g_ctx) { rsxFinish(g_ctx, 1); g_ctx = NULL; }
    if (g_host_mem) { free(g_host_mem); g_host_mem = NULL; }
}

/* Present the current 480x272 buffer scaled with proper 4:3 or PSP 30:17 aspect ratio. */
void gfx_flip(uint32_t addr, uint32_t stride, int fmt) {
    (void)addr; (void)stride; (void)fmt;
    ps3_poll_input();
    wait_flip();
    u32 *dst = g_fb[g_cur_fb];
    memset(dst, 0, (size_t)g_fb_pitch * (size_t)g_fb_h);

    int dw = g_fb_w, dh = g_fb_h;
    if (g_aspect_4_3) {
        if (dw * 3 > dh * 4) dw = dh * 4 / 3;
        else dh = dw * 3 / 4;
    } else {
        if (dw * PSP_H > dh * PSP_W) dw = dh * PSP_W / PSP_H;
        else dh = dw * PSP_H / PSP_W;
    }
    const int ox = (g_fb_w - dw) / 2;
    const int oy = (g_fb_h - dh) / 2;
    for (int y = 0; y < dh; y++) {
        const int sy = y * PSP_H / dh;
        u32 *row = dst + (oy + y) * g_fb_w + ox;
        const u32 *src = g_frame_buf + sy * PSP_W;
        for (int x = 0; x < dw; x++) row[x] = src[x * PSP_W / dw];
    }
    gcmSetFlip(g_ctx, (u8)g_cur_fb);
    rsxFlushBuffer(g_ctx);
    gcmSetWaitFlip(g_ctx);
    g_cur_fb ^= 1;
}

void gfx_touched(uint32_t addr, uint32_t size) { (void)addr; (void)size; }
void gfx_draw(uint32_t prim, uint32_t vtype, uint32_t count, uint32_t vaddr, uint32_t iaddr) {
    (void)prim; (void)vtype; (void)count; (void)vaddr; (void)iaddr;
}
