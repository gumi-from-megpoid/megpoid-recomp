#include "screen.h"
#include "pace.h"
#include "text.h"
#include "render.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/render.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STILL_US 100000u   /* without a new frame for this long, look at the buffer itself */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_frame[SCREEN_W * SCREEN_H];
static uint32_t g_addr, g_stride, g_format;
static uint64_t g_shown_at, g_flips;
static int g_gpu;

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static void copy_frame(void) {
    const uint32_t bpp = g_format == 3 ? 4 : 2;
    for (uint32_t y = 0; y < SCREEN_H; y++) {
        const uint8_t *row = psp_mem_ptr(g_addr + y * g_stride * bpp, SCREEN_W * bpp);
        uint32_t *out = g_frame + y * SCREEN_W;
        if (!row) memset(out, 0, SCREEN_W * 4);
        else if (bpp == 4) memcpy(out, row, SCREEN_W * 4);
        else for (uint32_t x = 0; x < SCREEN_W; x++)
            out[x] = psp_color_expand(row[x * 2] | (uint32_t)row[x * 2 + 1] << 8, (int)g_format);
    }
}

/* (buffer, width of its rows in pixels, format, when). Finished: a game waits for the GE first. */
static void hle_SetFrameBuf(void) {
    text_frame();
    pthread_mutex_lock(&g_lock);
    if (psp_arg(0) && psp_arg(0) != g_addr) g_flips++;
    g_addr = psp_arg(0);
    g_stride = psp_arg(1) ? psp_arg(1) : 512;
    g_format = psp_arg(2) & 3;
    g_shown_at = now_us();
    if (g_addr && g_gpu) psp_ge_flip(g_addr, g_stride, (int)g_format);   /* in turn with what draws it */
    else if (g_addr) copy_frame();
    pthread_mutex_unlock(&g_lock);
    psp_ret(0);
}

/* psprecomp counts waits, so two threads waiting for the same refresh make it two. */
static void hle_GetVcount(void) {
    static uint64_t start;
    if (!start) start = now_us();
    psp_ret((uint32_t)((double)(now_us() - start) * (REFRESH_HZ / 1e6)));
}

/* As psprecomp's, but by pace.c's display. */
static uint64_t g_refreshes;
static void hle_WaitVblank(void) {
    pace_wait();
    g_refreshes++;
    psp_threadman_frame_wait();
    psp_ret(0);
}
uint64_t screen_refreshes(void) { return g_refreshes; }

int screen_read(uint32_t *out) {
    pthread_mutex_lock(&g_lock);
    const int on = g_addr != 0;
    if (on) {
        if (now_us() - g_shown_at > STILL_US) copy_frame();
        memcpy(out, g_frame, sizeof g_frame);
    }
    pthread_mutex_unlock(&g_lock);
    return on ? 0 : -1;
}

int screen_save(const char *path) {
    int w = SCREEN_W, h = SCREEN_H;
    uint32_t *px = g_gpu ? render_read(&w, &h) : malloc(sizeof g_frame);
    if (!px || (!g_gpu && screen_read(px) != 0)) { free(px); return -1; }
    /* Three bytes a pixel, packed over the four they came as. */
    uint8_t *rgb = (uint8_t *)px;
    for (int i = 0; i < w * h; i++) {
        const uint32_t p = px[i];
        for (int c = 0; c < 3; c++) rgb[i * 3 + c] = (uint8_t)(p >> (c * 8));
    }
    FILE *f = fopen(path, "wb");
    int ok = 0;
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        ok = fwrite(rgb, (size_t)w * (size_t)h * 3, 1, f) == 1;
        ok = fclose(f) == 0 && ok;
    }
    free(px);
    return ok ? 0 : -1;
}

uint64_t screen_flips(void) { return g_flips; }

void screen_uses(int gpu) { g_gpu = gpu; }

void screen_register(int gpu) {
    g_gpu = gpu;
    psp_hle_register(0x289D82FE, "sceDisplay", "sceDisplaySetFrameBuf", hle_SetFrameBuf);
    psp_hle_register(0x9C6EAAD7, "sceDisplay", "sceDisplayGetVcount", hle_GetVcount);
    psp_hle_register(0x984C27E7, "sceDisplay", "sceDisplayWaitVblankStart", hle_WaitVblank);
    psp_hle_register(0x36CDFADE, "sceDisplay", "sceDisplayWaitVblank", hle_WaitVblank);
    psp_hle_register(0x46F186C3, "sceDisplay", "sceDisplayWaitVblankStartCB", hle_WaitVblank);
}
