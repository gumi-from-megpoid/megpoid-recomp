/* Megpoid the Music# — PlayStation 3 (PSL1GHT) main entry point.
 *
 * - Runs the recompiled game via console/rt + sas.c (with DivaNoteSound.VAG support) + firmware.c.
 * - Video via RSX/GCM (16:9 720p/1080p or 4:3 480p / pillarboxed 4:3, toggled with L2+R2+SELECT).
 * - Audio via cellAudio / PSL1GHT audioInit (44.1 kHz -> 48 kHz stereo resampling).
 * - Saves & settings under /dev_hdd0/game/MEGP06226/USRDIR/ms and settings.ini, with autosave.
 * - Online crossplay via PSL1GHT BSD sockets (console/ps3/net.c) with big-endian wire conversion. */
#include "../rt/gfx.h"
#include "../rt/rt.h"
#include "ps3.h"

#include <io/pad.h>
#include <ppu-lv2.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#define PS3_DATA_DIR  "/dev_hdd0/game/MEGP06226/USRDIR"
#define PS3_DISC_DIR  PS3_DATA_DIR "/disc"
#define PS3_SAVES_DIR PS3_DATA_DIR "/ms"
#define PS3_LANG_FILE PS3_DATA_DIR "/language"
#define PS3_ASP_FILE  PS3_DATA_DIR "/aspect"

int ps3_aspect; /* 0 = 16:9 (PSP 30:17 fit), 1 = 4:3 */

uint64_t plat_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ull + (uint64_t)tv.tv_usec;
}

int timespec_get(struct timespec *t, int base) {
    const uint64_t us = plat_us();
    t->tv_sec = (time_t)(us / 1000000ull);
    t->tv_nsec = (long)(us % 1000000ull) * 1000L;
    return base;
}

void plat_log(const char *s) {
    fprintf(stderr, "[megpoid-ps3] %s\n", s);
}

void plat_watch(uint64_t now) { (void)now; }

void plat_idle(uint64_t us) {
    if (us > 16000) us = 16000;
    sysUsleep((u32)us);
}

static void save_flag(const char *path, const char *val) {
    FILE *f = fopen(path, "wb");
    if (f) { fputs(val, f); fclose(f); }
}

static void load_flags(void) {
    char buf[16] = "";
    FILE *f = fopen(PS3_LANG_FILE, "rb");
    if (f) { fread(buf, 1, sizeof buf - 1, f); fclose(f); }
    rt_english = buf[0] ? (buf[0] == 'e') : 1;

    memset(buf, 0, sizeof buf);
    f = fopen(PS3_ASP_FILE, "rb");
    if (f) { fread(buf, 1, sizeof buf - 1, f); fclose(f); }
    ps3_aspect = !strncmp(buf, "4:3", 3);
}

static void buttons(void) {
    padInfo padinfo;
    padData paddata;
    ioPadGetInfo(&padinfo);
    uint32_t b = 0;
    uint8_t x = 128, y = 128;
    int lang_combo = 0, asp_combo = 0;
    if (padinfo.status[0]) {
        ioPadGetData(0, &paddata);
        if (paddata.BTN_SELECT)   b |= 0x0001;
        if (paddata.BTN_START)    b |= 0x0008;
        if (paddata.BTN_UP)       b |= 0x0010;
        if (paddata.BTN_RIGHT)    b |= 0x0020;
        if (paddata.BTN_DOWN)     b |= 0x0040;
        if (paddata.BTN_LEFT)     b |= 0x0080;
        if (paddata.BTN_L1)       b |= 0x0100;
        if (paddata.BTN_R1)       b |= 0x0200;
        if (paddata.BTN_TRIANGLE) b |= 0x1000;
        if (paddata.BTN_CIRCLE)   b |= 0x2000;
        if (paddata.BTN_CROSS)    b |= 0x4000;
        if (paddata.BTN_SQUARE)   b |= 0x8000;
        x = (uint8_t)paddata.ANA_L_H;
        y = (uint8_t)paddata.ANA_L_V;
        lang_combo = paddata.BTN_L1 && paddata.BTN_R1 && paddata.BTN_SELECT;
        asp_combo  = paddata.BTN_L2 && paddata.BTN_R2 && paddata.BTN_SELECT;
    }
    static int held_lang, held_asp;
    if (lang_combo && !held_lang) {
        rt_english = !rt_english;
        save_flag(PS3_LANG_FILE, rt_english ? "en" : "ja");
        b &= ~0x0301u;
    }
    held_lang = lang_combo;
    if (asp_combo && !held_asp) {
        ps3_aspect = !ps3_aspect;
        ps3_gfx_set_aspect(ps3_aspect);
        save_flag(PS3_ASP_FILE, ps3_aspect ? "4:3" : "wide");
        b &= ~0x0001u;
    }
    held_asp = asp_combo;
    psp_ctrl_set(b, x, y);
}

void ps3_poll_input(void) { buttons(); }

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    mkdir(PS3_DATA_DIR, 0777);
    mkdir(PS3_SAVES_DIR, 0777);
    load_flags();
    ioPadInit(7);
    if (ps3_gfx_init(ps3_aspect) != 0) {
        plat_log("RSX init failed");
        return 1;
    }
    ps3_audio_init();
    ps3_net_init();

    psp_io_set_disc_root(PS3_DISC_DIR);
    psp_audio_set_sink(ps3_audio_submit);
    psp_audio_set_lead(46000u);

    plat_log("starting Megpoid the Music# on PS3");
    rt_start(PS3_SAVES_DIR);

    ps3_net_shutdown();
    ps3_audio_shutdown();
    ps3_gfx_shutdown();
    return 0;
}
