/* Drives src/host/sas.c through the firmware calls a game makes and measures what comes out. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CORE 0x08900000u
#define OUT  0x08910000u
#define DATA 0x08920000u
#define GRAIN 256

enum { INIT = 0x42778A9F, MIX = 0x50A14DFC, PCM = 0xE1CD9561, NOISE = 0xB7660A23, PITCH = 0xAD84D37F, VOLUME = 0x440CA7D8,
       ADSR = 0xCBCD4F79, ON = 0x76F01ACA, OFF = 0xA0CF2FA4, ENDED = 0x68A46B95, HEIGHT = 0x74AE582A,
       TYPE = 0x33D4AB37, PARAM = 0x267A6DD2, LEVEL = 0xD5A229C9, WET = 0xF983B186 };

char psp_render_gl[256];   /* the library looks for the OpenGL renderer, which this leaves out */

static int g_bad;
static void check(int ok, const char *what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); g_bad += !ok; }

static uint32_t call(uint32_t nid, int a, int b, int c, int d, int e) {
    psp_cpu.r[4] = CORE; psp_cpu.r[5] = (uint32_t)a; psp_cpu.r[6] = (uint32_t)b; psp_cpu.r[7] = (uint32_t)c;
    psp_cpu.r[8] = (uint32_t)d; psp_cpu.r[9] = (uint32_t)e;
    psp_hle_call(nid);
    return psp_cpu.r[2];
}

static int16_t g_l[1 << 18], g_r[1 << 18];
static void run(int samples) {
    for (int at = 0; at < samples; at += GRAIN) {
        call(MIX, (int)OUT, 0, 0, 0, 0);
        const int16_t *p = psp_mem_ptr(OUT, GRAIN * 4);
        for (int i = 0; i < GRAIN; i++) { g_l[at + i] = p[i * 2]; g_r[at + i] = p[i * 2 + 1]; }
    }
}
static double loud(int from, int to) {
    double s = 0;
    for (int i = from; i < to; i++) s += (double)g_l[i] * g_l[i];
    return sqrt(s / (to - from));
}
static void fresh(void) {
    call(INIT, GRAIN, 32, 0, 44100, 0);
    for (int v = 0; v < 32; v++) { call(VOLUME, v, 0x1000, 0x1000, 0x1000, 0x1000); call(ADSR, v, 0xFF, 0, 0, 0); }
}

int main(void) {
    unsetenv("MEGPOID_REVERB");
    if (psp_mem_init() != 0) return 2;
    psp_cpu_reset();
    psp_sas_register();
    int16_t *data = psp_mem_ptr(DATA, 0x10000);

    puts("samples");
    for (int i = 0; i < 4096; i++) data[i] = (int16_t)(8000 * sin(i * 2 * M_PI / 64));
    fresh();
    call(PCM, 0, (int)DATA, 4096, -1, 0);
    call(ON, 0, 0, 0, 0, 0);
    run(8192);
    int off = 0;
    for (int i = 16; i < 4000; i++) if (abs(g_l[i] - data[i]) > 1) off++;
    check(off == 0, "played back as given");
    check(loud(4200, 8192) == 0 && (call(ENDED, 0, 0, 0, 0, 0) & 1), "stops at the end");
    fresh();
    call(PCM, 0, (int)DATA, 4096, 0, 0);
    call(PITCH, 0, 0x2000, 0, 0, 0);
    call(ON, 0, 0, 0, 0, 0);
    run(8192);
    for (int i = 16, n = off = 0; i < 4000; i++) if (abs(g_l[i] - data[(i * 2) % 4096]) > 1) off = ++n;
    check(off == 0, "an octave up, looping");
    call(OFF, 0, 0, 0, 0, 0);
    run(512);
    check(loud(64, 512) == 0, "quiet after key off");

    puts("envelope");
    fresh();
    call(ADSR, 0, 0x2807, 0x1FC0, 0, 0);      /* attack 0x28, decay 0, sustain level 7, hold */
    call(PCM, 0, (int)DATA, 4096, 0, 0);
    call(ON, 0, 0, 0, 0, 0);
    /* 0x28 is steps of 7 at 2^16 to an envelope of 2^30: 2340 samples. */
    int top = 0;
    while (top < 8192 && call(HEIGHT, 0, 0, 0, 0, 0) != 0x20000000u) { run(GRAIN); top += GRAIN; }
    printf("       half level reached after %d samples\n", top);
    check(top >= 2304 && top <= 2560, "attack takes as long as the chip's");
    run(8192);
    check(call(HEIGHT, 0, 0, 0, 0, 0) == 0x20000000u, "sustain level held");

    puts("noise");
    double turns[2];
    for (int k = 0; k < 2; k++) {
        fresh();
        call(NOISE, 0, k ? 63 : 40, 0, 0, 0);
        call(ON, 0, 0, 0, 0, 0);
        run(44032);
        double sum = 0; int t = 0;
        for (int i = 1; i < 44032; i++) { sum += g_l[i]; t += g_l[i] != g_l[i - 1]; }
        turns[k] = t;
        printf("       frequency %d: loudness %.0f, average %.0f, %d changes a second\n", k ? 63 : 40, loud(0, 44032), sum / 44032, t);
        check(loud(0, 44032) > 8000 && fabs(sum / 44032) < 3000, "is noise");
    }
    check(turns[1] > 40000 && turns[0] < turns[1] / 2, "higher frequencies change faster");

    puts("reverb, of a 23 ms burst");
    static const char *const NAME[9] = { "room", "studio small", "studio medium", "studio large", "hall", "space", "echo", "delay", "pipe" };
    for (int type = -1; type < 9; type++) {
        fresh();
        call(TYPE, type, 0, 0, 0, 0);
        call(PARAM, 127, 64, 0, 0, 0);
        call(LEVEL, 0x1000, 0x1000, 0, 0, 0);
        call(WET, 0, 1, 0, 0, 0);
        call(PCM, 0, (int)DATA, 1024, -1, 0);
        call(ON, 0, 0, 0, 0, 0);
        run(1 << 17);
        int last = 0;
        for (int i = 0; i < 1 << 17; i++) if (abs(g_l[i]) > 80) last = i;
        const double early = fmax(loud(0, 1 << 15), loud(1 << 15, 1 << 16)), late = loud(3 << 15, 1 << 17);
        printf("       %-13s loudness %4.0f, heard for %4.0f ms, after 2.2 s %.0f\n", type < 0 ? "off" : NAME[type], early, last / 44.1, late);
        if (type < 0) check(early == 0, "off is silent");
        else check(early > 40 && last > 1100 && late < early / 2, "rings on, then dies away");
    }
    int first[2];
    for (int k = 0; k < 2; k++) {
        fresh();
        call(TYPE, 7, 0, 0, 0, 0);
        call(PARAM, k ? 127 : 63, 0, 0, 0, 0);
        call(LEVEL, 0x1000, 0x1000, 0, 0, 0);
        call(WET, 0, 1, 0, 0, 0);
        call(PCM, 0, (int)DATA, 1024, -1, 0);
        call(ON, 0, 0, 0, 0, 0);
        run(1 << 16);
        for (first[k] = 0; first[k] < 1 << 16 && abs(g_l[first[k]]) < 500; first[k]++) {}
        printf("       delay of %d: heard after %.0f ms\n", k ? 127 : 63, first[k] / 44.1);
    }
    check(first[1] < 1 << 16 && abs(first[1] - 2 * first[0]) < 64, "the delay follows its setting");
    printf("sas: %s\n", g_bad ? "FAILED" : "passed");
    return g_bad != 0;
}
