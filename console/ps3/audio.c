/* PlayStation 3 audio output (PSL1GHT audioInit, 48 kHz stereo float). */
#include "ps3.h"
#include <audio/audio.h>
#include <string.h>

#define RING_FRAMES 16384u
#define EVEN_STEP   15414067u /* 44100 / 48000 in 24-bit fixed point */

static int32_t g_mix[RING_FRAMES * 2];
static uint32_t g_at[16];
static volatile uint32_t g_read_pos;
static uint32_t g_port;
static int g_ok;

int ps3_audio_init(void) {
    if (audioInit() != 0) return -1;
    audioPortParam p;
    memset(&p, 0, sizeof p);
    p.numChannels = AUDIO_PORT_2CH;
    p.numBlocks = AUDIO_BLOCK_8;
    p.attrib = 0;
    p.level = 1.0f;
    if (audioPortOpen(&p, &g_port) != 0) return -1;
    if (audioPortStart(g_port) != 0) return -1;
    g_ok = 1;
    return 0;
}

void ps3_audio_submit(int slot, const int16_t *pcm, uint32_t frames, int stereo, uint32_t vl, uint32_t vr) {
    if (!g_ok || slot < 0 || slot >= 16) return;
    if ((int32_t)(g_at[slot] - g_read_pos) < 0) g_at[slot] = g_read_pos + 256;
    uint32_t at = g_at[slot];
    for (uint32_t i = 0; i < frames; i++, at++) {
        int32_t *m = g_mix + (at % RING_FRAMES) * 2;
        const int32_t l = *pcm++;
        const int32_t r = stereo ? *pcm++ : l;
        m[0] += (l * (int32_t)vl) >> 15;
        m[1] += (r * (int32_t)vr) >> 15;
    }
    g_at[slot] = at;
}

void ps3_audio_shutdown(void) {
    if (g_ok) {
        audioPortStop(g_port);
        audioPortClose(g_port);
        audioQuit();
        g_ok = 0;
    }
}
