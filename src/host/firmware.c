#include "firmware.h"
#include "../port/port.h"
#include "caption.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static void ok(void) { psp_ret(0); }
static void fail(void) { psp_ret(0xFFFFFFFFu); }

/* ---- fixed-size pools ---------------------------------------------------- */

#define MAX_POOLS 16
#define MAX_BLOCKS 512
#define POOL_UID 0x00F70000u
#define ERROR_BAD_POOL 0x8002019Du
#define ERROR_NO_MEMORY 0x80020190u
#define ERROR_ILLEGAL_SIZE 0x800201BCu

static struct { uint32_t base, block, count; uint8_t taken[MAX_BLOCKS]; } g_pool[MAX_POOLS];

/* (name, partition, attr, block size, block count, option) */
static void hle_CreateFpl(void) {
    const uint32_t size = psp_arg(3), count = psp_arg(4), option = psp_arg(5);
    uint32_t align = option && psp_read32(option) >= 8 ? psp_read32(option + 4) : 4;
    if (align < 4) align = 4;
    if (!size || !count || count > MAX_BLOCKS || (align & (align - 1))) { psp_ret(ERROR_ILLEGAL_SIZE); return; }
    for (uint32_t i = 0; i < MAX_POOLS; i++) {
        if (g_pool[i].base) continue;
        const uint32_t block = (size + align - 1) & ~(align - 1);
        const uint64_t total = (uint64_t)block * count;
        const uint32_t base = total <= psp_sysmem_free() ? psp_sysmem_alloc((uint32_t)total, (int)(psp_arg(2) & 0x4000)) : 0;
        if (!base) { fprintf(stderr, "firmware: no memory for a pool of %u x %u\n", count, size); break; }
        if (base & (align - 1)) fprintf(stderr, "firmware: pool at 0x%08X is not aligned to %u\n", base, align);
        memset(&g_pool[i], 0, sizeof g_pool[i]);
        g_pool[i].base = base;
        g_pool[i].block = block;
        g_pool[i].count = count;
        psp_ret(POOL_UID + i);
        return;
    }
    psp_ret(ERROR_NO_MEMORY);
}

static void hle_DeleteFpl(void) {
    const uint32_t i = psp_arg(0) - POOL_UID;
    if (i >= MAX_POOLS || !g_pool[i].base) { psp_ret(ERROR_BAD_POOL); return; }
    psp_sysmem_release(g_pool[i].base);
    g_pool[i].base = 0;
    psp_ret(0);
}

/* (pool, address of the address). The game never frees a block or waits for one. */
static void hle_TryAllocateFpl(void) {
    const uint32_t i = psp_arg(0) - POOL_UID;
    if (i >= MAX_POOLS || !g_pool[i].base) { psp_ret(ERROR_BAD_POOL); return; }
    for (uint32_t b = 0; b < g_pool[i].count; b++) {
        if (g_pool[i].taken[b]) continue;
        g_pool[i].taken[b] = 1;
        psp_write32(psp_arg(1), g_pool[i].base + b * g_pool[i].block);
        psp_ret(0);
        return;
    }
    psp_ret(ERROR_NO_MEMORY);
}

/* ---- memory -------------------------------------------------------------- */

static void hle_Memset(void) {
    const uint32_t to = psp_arg(0), n = psp_arg(2);
    void *p = n ? psp_mem_ptr(to, n) : NULL;
    if (p) memset(p, (int)(psp_arg(1) & 0xFF), n);
    else if (n) fprintf(stderr, "firmware: memset outside memory, 0x%08X + %u\n", to, n);
    psp_ret(to);
}

static void hle_Memcpy(void) {
    const uint32_t to = psp_arg(0), from = psp_arg(1), n = psp_arg(2);
    void *d = n ? psp_mem_ptr(to, n) : NULL, *s = n ? psp_mem_ptr(from, n) : NULL;
    if (d && s) memmove(d, s, n);
    else if (n) fprintf(stderr, "firmware: memcpy outside memory, 0x%08X from 0x%08X + %u\n", to, from, n);
    psp_ret(to);
}

static void hle_TotalFree(void) { psp_ret(psp_sysmem_free()); }

/* ---- the clock: microseconds since the start of year 1 ------------------- */

#define EPOCH_TICKS 62135596800000000ull   /* 1 January 1970 */

static uint64_t read64(uint32_t a) { return psp_read32(a) | (uint64_t)psp_read32(a + 4) << 32; }
static void write64(uint32_t a, uint64_t v) { psp_write32(a, (uint32_t)v); psp_write32(a + 4, (uint32_t)(v >> 32)); }

static void hle_RtcGetCurrentTick(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    write64(psp_arg(0), EPOCH_TICKS + (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec);
    psp_ret(0);
}

/* (date out, tick) */
static void hle_RtcSetTick(void) {
    const uint32_t out = psp_arg(0);
    const int64_t us = (int64_t)(read64(psp_arg(1)) - EPOCH_TICKS);
    int64_t s = us / 1000000, rest = us % 1000000;
    if (rest < 0) { rest += 1000000; s--; }
    const time_t t = (time_t)s;
    struct tm tm;
    if (!gmtime_r(&t, &tm)) { psp_ret(0xFFFFFFFFu); return; }
    const int f[6] = { tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec };
    for (uint32_t i = 0; i < 6; i++) psp_write16(out + i * 2, (uint16_t)f[i]);
    psp_write32(out + 12, (uint32_t)rest);
    psp_ret(0);
}

/* (out, in, s64 seconds) */
static void hle_RtcTickAddSeconds(void) {
    const uint64_t add = psp_arg(2) | (uint64_t)psp_arg(3) << 32;
    write64(psp_arg(0), read64(psp_arg(1)) + add * 1000000u);
    psp_ret(0);
}

/* Since 1970. */
static int64_t days_from(int y, int m, int d) {
    y -= m <= 2;
    const int era = y / 400, of_era = y - era * 400, of_year = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return (int64_t)era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
}

/* (utc tick, local tick out) */
static void hle_RtcUtcToLocal(void) {
    const uint64_t utc = read64(psp_arg(0));
    const time_t t = (time_t)((int64_t)(utc - EPOCH_TICKS) / 1000000);
    struct tm tm;
    /* The same numbers, read as if they were of Greenwich. */
    const int64_t days = localtime_r(&t, &tm) ? days_from(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) : 0;
    const int64_t off = days ? days * 86400 + tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec - (int64_t)t : 0;
    write64(psp_arg(1), utc + (uint64_t)(off * 1000000));
    psp_ret(0);
}

/* ---- threads ------------------------------------------------------------- */

/* (thread): gives the status back. psprecomp's takes an address to write it to, which this game,
 * as the console, does not pass. */
#define ERROR_NOT_DORMANT 0x800201A4u
#define DORMANT 0x10u
static void hle_GetThreadExitStatus(void) {
    const uint32_t a1 = psp_cpu.r[PSP_REG_A1];
    const uint32_t info = (psp_cpu.r[PSP_REG_SP] - 256) & ~15u;   /* below the stack: free to use */
    psp_cpu.r[PSP_REG_A1] = info;
    psp_hle_call(0x17C1684E);   /* sceKernelReferThreadStatus */
    psp_cpu.r[PSP_REG_A1] = a1;
    if (psp_cpu.r[PSP_REG_V0]) return;
    psp_ret(psp_read32(info + 40) == DORMANT ? psp_read32(info + 80) : ERROR_NOT_DORMANT);
}

/* Event flags. A wait may ask that all of the flag's bits be cleared after it (0x10), or only those
 * waited for (0x20). psprecomp knows only the second; the game's music threads use the first, and
 * without it open the same song for ever. */
#define WAIT_OR 0x01u
#define WAIT_CLEAR_ALL 0x10u
#define ERROR_FLAG_NOT_SET 0x800201AFu

/* (flag, bits, mode, bits out, timeout) */
static void hle_WaitEventFlag(void) {
    const uint32_t flag = psp_arg(0), mode = psp_arg(2);
    psp_hle_call(0x328C546A);   /* sceKernelWaitEventFlagCB, psprecomp's own: the same function */
    if (psp_cpu.r[PSP_REG_V0] || !(mode & WAIT_CLEAR_ALL)) return;
    psp_cpu.r[PSP_REG_A0] = flag;
    psp_cpu.r[PSP_REG_A1] = 0;  /* the bits to keep */
    psp_hle_call(0x812346E4);   /* sceKernelClearEventFlag */
}

/* (flag, bits, mode, bits out) */
static void hle_PollEventFlag(void) {
    const uint32_t bits = psp_arg(1), mode = psp_arg(2), out = psp_arg(3);
    const uint32_t info = (psp_cpu.r[PSP_REG_SP] - 256) & ~15u;
    psp_cpu.r[PSP_REG_A1] = info;
    psp_hle_call(0xA66B0120);   /* sceKernelReferEventFlagStatus */
    psp_cpu.r[PSP_REG_A1] = bits;
    if (psp_cpu.r[PSP_REG_V0]) return;
    const uint32_t now = psp_read32(info + 44);
    if (mode & WAIT_OR ? (now & bits) != 0 : (now & bits) == bits) {
        psp_cpu.r[PSP_REG_T0] = 0;  /* no timeout, and none needed: it is set */
        hle_WaitEventFlag();
        return;
    }
    if (out) psp_write32(out, now);
    psp_ret(ERROR_FLAG_NOT_SET);
}

/* ---- movies --------------------------------------------------------------
 *
 * The game decodes pictures ahead into buffers of YCbCr, whose size it asks for, and converts each
 * to pixels when it is due. Here such a buffer holds finished 8888 pixels, MOVIE_W to a row, and
 * converting is copying. */
#define MOVIE_W 480u
#define MOVIE_H 272u
static uint32_t g_movie_format = 3;    /* 565, 5551, 4444, 8888 */

/* (mpeg, mode address): the second word is the pixel format, -1 to leave it */
static void hle_AvcDecodeMode(void) {
    const uint32_t f = psp_read32(psp_arg(1) + 4);
    if (f <= 3) g_movie_format = f;
    psp_ret(0);
}

/* (mpeg, mode, width, height, size address) */
static void hle_AvcQueryYCbCrSize(void) {
    psp_write32(psp_arg(4), MOVIE_W * MOVIE_H * 4);
    psp_ret(0);
}

/* (mpeg, au, address of the buffer, got a picture) */
static void hle_AvcDecodeYCbCr(void) {
    const uint32_t buffer = psp_arg(2), got = psp_arg(3);
    psp_cpu.r[PSP_REG_A0 + 2] = MOVIE_W;
    psp_cpu.r[PSP_REG_A0 + 3] = buffer;
    psp_cpu.r[PSP_REG_T0] = got;
    psp_hle_call(0x0E3C2E9D);   /* sceMpegAvcDecode */
}

/* (mpeg, address of the buffer, got a picture) */
static void hle_AvcDecodeStopYCbCr(void) {
    if (psp_arg(2)) psp_write32(psp_arg(2), 0);
    psp_ret(0);
}

/* (mpeg, to, from) */
static void hle_AvcConvertToYuv420(void) {
    void *to = psp_mem_ptr(psp_arg(1), MOVIE_W * MOVIE_H * 4), *from = psp_mem_ptr(psp_arg(2), MOVIE_W * MOVIE_H * 4);
    if (to && from) memmove(to, from, MOVIE_W * MOVIE_H * 4);
    psp_ret(0);
}

static void show_picture(uint32_t to, uint32_t from, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t stride, uint32_t format) {
    if (x >= MOVIE_W || y >= MOVIE_H) return;
    if (w > MOVIE_W - x) w = MOVIE_W - x;
    if (h > MOVIE_H - y) h = MOVIE_H - y;
    const uint32_t bytes = format == 3 ? 4 : 2;
    for (uint32_t row = 0; row < h; row++) {
        const uint32_t *in = psp_mem_ptr(from + ((y + row) * MOVIE_W + x) * 4, w * 4);
        uint8_t *out = psp_mem_ptr(to + row * stride * bytes, w * bytes);
        if (!in || !out) return;
        if (format == 3) { memcpy(out, in, w * 4); continue; }
        for (uint32_t i = 0; i < w; i++) {
            const uint32_t r = in[i] & 0xFF, g = in[i] >> 8 & 0xFF, b = in[i] >> 16 & 0xFF;
            const uint16_t v = (uint16_t)(format == 0 ? r >> 3 | (g >> 2) << 5 | (b >> 3) << 11
                                        : format == 1 ? r >> 3 | (g >> 3) << 5 | (b >> 3) << 10 | 0x8000
                                                      : r >> 4 | (g >> 4) << 4 | (b >> 4) << 8 | 0xF000);
            memcpy(out + i * 2, &v, 2);
        }
    }
}

/* (mpeg, from, part of the picture: x, y, w, h, pixels to a row, to) */
static void hle_AvcCsc(void) {
    const uint32_t part = psp_arg(2);
    caption_on_movie();
    show_picture(psp_arg(4), psp_arg(1), psp_read32(part), psp_read32(part + 4), psp_read32(part + 8),
                 psp_read32(part + 12), psp_arg(3), g_movie_format);
    psp_ret(0);
}

/* (to, from, width << 16 | height, pixels to a row) */
static void hle_JpegCsc(void) {
    show_picture(psp_arg(0), psp_arg(1), 0, 0, psp_arg(2) >> 16, psp_arg(2) & 0xFFFF, psp_arg(3), 3);
    psp_ret(0);
}

/* ---- the rest ------------------------------------------------------------ */

static void hle_GetFramePerSec(void) { psp_cpu.f[0] = 59.940060f; }

/* The game leaves by unloading itself. */
static void hle_StopUnloadSelf(void) { psp_hle_call(0x05572A5F); }   /* sceKernelExitGame */

/* Copying the disc's data to the Memory Stick to load faster: nothing here is slow to load, so it
 * runs through its states and reports that the player cancelled. */
static uint32_t g_install, g_install_param;
static void hle_InstallInit(void) {
    g_install_param = psp_arg(0);
    g_install = 2;
    psp_ret(0);
}
static void hle_InstallUpdate(void) {
    if (g_install == 2) { psp_write32(g_install_param + 28, 1); g_install = 3; }
    psp_ret(0);
}
static void hle_InstallShutdown(void) { g_install = 4; psp_ret(0); }
static void hle_InstallStatus(void) {
    psp_ret(g_install);
    if (g_install == 4) g_install = 0;
}

void firmware_register(void) {
    psp_hle_register(0xC07BB470, "ThreadManForUser", "sceKernelCreateFpl", hle_CreateFpl);
    psp_hle_register(0xED1410E0, "ThreadManForUser", "sceKernelDeleteFpl", hle_DeleteFpl);
    psp_hle_register(0x623AE665, "ThreadManForUser", "sceKernelTryAllocateFpl", hle_TryAllocateFpl);
    psp_hle_register(0xA089ECA4, "Kernel_Library", "sceKernelMemset", hle_Memset);
    psp_hle_register(0x1839852A, "Kernel_Library", "sceKernelMemcpy", hle_Memcpy);
    psp_hle_register(0xF919F628, "SysMemUserForUser", "sceKernelTotalFreeMemSize", hle_TotalFree);
    psp_hle_register(0x358CA1BB, "SysMemUserForUser", "sceKernelSetCompiledSdkVersion606", ok);
    psp_hle_register(0xBFA98062, "UtilsForUser", "sceKernelDcacheInvalidateRange", ok);
    psp_hle_register(0x34B9FA9E, "UtilsForUser", "sceKernelDcacheWritebackInvalidateRange", ok);
    psp_hle_register(0x8F2DF740, "ModuleMgrForUser", "sceKernelStopUnloadSelfModuleWithStatus", hle_StopUnloadSelf);
    psp_hle_register(0x3F7AD767, "sceRtc", "sceRtcGetCurrentTick", hle_RtcGetCurrentTick);
    psp_hle_register(0x7ED29E40, "sceRtc", "sceRtcSetTick", hle_RtcSetTick);
    psp_hle_register(0xF2A4AFE5, "sceRtc", "sceRtcTickAddSeconds", hle_RtcTickAddSeconds);
    psp_hle_register(0x34885E0D, "sceRtc", "sceRtcConvertUtcToLocalTime", hle_RtcUtcToLocal);
    psp_hle_register(0xDBA6C4C4, "sceDisplay", "sceDisplayGetFramePerSec", hle_GetFramePerSec);
    psp_hle_register(0x36AA6E91, "sceImpose", "sceImposeSetLanguageMode", ok);
    psp_hle_register(0x4A9E5E29, "sceUmdUser", "sceUmdWaitDriveStatCB", ok);
    psp_hle_register(0x63632449, "IoFileMgrForUser", "sceIoIoctl", ok);
    psp_hle_register(0x24AC31EB, "sceUtility", "sceUtilityGamedataInstallInitStart", hle_InstallInit);
    psp_hle_register(0x32E32DCB, "sceUtility", "sceUtilityGamedataInstallShutdownStart", hle_InstallShutdown);
    psp_hle_register(0x4AECD179, "sceUtility", "sceUtilityGamedataInstallUpdate", hle_InstallUpdate);
    psp_hle_register(0xB57E95D9, "sceUtility", "sceUtilityGamedataInstallGetStatus", hle_InstallStatus);
    psp_hle_register(0x402FCF22, "ThreadManForUser", "sceKernelWaitEventFlag", hle_WaitEventFlag);
    psp_hle_register(0x30FD48F0, "ThreadManForUser", "sceKernelPollEventFlag", hle_PollEventFlag);
    psp_hle_register(0x3B183E26, "ThreadManForUser", "sceKernelGetThreadExitStatus", hle_GetThreadExitStatus);
    psp_hle_register(0xA11C7026, "sceMpeg", "sceMpegAvcDecodeMode", hle_AvcDecodeMode);
    psp_hle_register(0x211A057C, "sceMpeg", "sceMpegAvcQueryYCbCrSize", hle_AvcQueryYCbCrSize);
    psp_hle_register(0x67179B1B, "sceMpeg", "sceMpegAvcInitYCbCr", ok);
    psp_hle_register(0xF0EB1125, "sceMpeg", "sceMpegAvcDecodeYCbCr", hle_AvcDecodeYCbCr);
    psp_hle_register(0xF2930C9C, "sceMpeg", "sceMpegAvcDecodeStopYCbCr", hle_AvcDecodeStopYCbCr);
    psp_hle_register(0xF5E7EA31, "sceMpeg", "sceMpegAvcConvertToYuv420", hle_AvcConvertToYuv420);
    psp_hle_register(0x31BD0272, "sceMpeg", "sceMpegAvcCsc", hle_AvcCsc);
    psp_hle_register(0x67F0ED84, "sceJpeg", "sceJpegCsc", hle_JpegCsc);
    /* Downloaded content, which nothing here provides. */
    psp_hle_register(0xA1336091, "scePspNpDrm_user", "sceNpDrmSetLicenseeKey", ok);
    psp_hle_register(0x08D98894, "scePspNpDrm_user", "sceNpDrmEdataSetupKey", fail);
    psp_hle_register(0x219EF5CC, "scePspNpDrm_user", "sceNpDrmEdataGetDataSize", fail);
    /* The PSP's own network. The game does without it: see session.h. */
    psp_hle_register(0xD7763699, "sceWlanDrv", "sceWlanGetSwitchState", ok);
    psp_hle_register(0x0BF0A3AE, "sceNet", "sceNetGetLocalEtherAddr", fail);
    psp_hle_register(0x6F92741B, "sceNetAdhoc", "sceNetAdhocPdpCreate", fail);
    psp_hle_register(0x7F27BB5E, "sceNetAdhoc", "sceNetAdhocPdpDelete", fail);
    psp_hle_register(0xABED3790, "sceNetAdhoc", "sceNetAdhocPdpSend", fail);
    psp_hle_register(0xC7C1FC57, "sceNetAdhoc", "sceNetAdhocGetPdpStat", fail);
    psp_hle_register(0xDFE53E03, "sceNetAdhoc", "sceNetAdhocPdpRecv", fail);
    psp_hle_register(0x5E7F79C9, "sceNetAdhocctl", "sceNetAdhocctlJoin", fail);
    psp_hle_register(0xEC0635C1, "sceNetAdhocctl", "sceNetAdhocctlCreate", fail);
}
