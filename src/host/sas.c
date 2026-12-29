/* sceSasCore, the PSP's voice mixer: 32 voices of 4-bit ADPCM, 16-bit samples or noise, each with an
 * envelope and two pairs of volumes, one to the output and one to a reverb the voices share.
 *
 * It stands in for psprecomp's sascore.c, which takes the envelope, noise and reverb calls without
 * acting on them. The mixer descends from the first PlayStation's sound chip, whose noise generator,
 * packed envelope and reverb are publicly documented (psx-spx, "SPU"); those descriptions and the
 * register values given there are what this follows. */
#include "psprecomp/hle.h"
#include "diva_note_sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VOICES    32
#define MAX_GRAIN 2048
#define FULL      0x40000000   /* the top of an envelope */
#define UNITY     12           /* the shift of a volume or pitch of 1 */

enum { SRC_NONE, SRC_ADPCM, SRC_PCM, SRC_NOISE };
enum { PH_ATTACK, PH_DECAY, PH_SUSTAIN, PH_RELEASE, PH_OFF };
/* The shapes an envelope phase can take, by the numbers the game gives them. */
enum { LINEAR_UP, LINEAR_DOWN, BENT, CURVE_DOWN, CURVE_UP, DIRECT };

typedef struct {
    int source, on, paused, end, diva;
    uint32_t addr, size, pos, loop_pos;   /* ADPCM in bytes, samples in samples */
    int loop;                             /* ADPCM: whether; samples: from where, or -1 */
    int last;                             /* nothing follows the present block */
    int16_t block[28];
    int at, h1, h2;
    int now, next;                        /* the two samples being drawn between */
    uint32_t pitch, frac;
    int32_t vol[4];                       /* left, right, reverb left, reverb right */
    int phase, mode[4];
    int32_t env, rate[4], sustain;
    int noise_step, noise_shift, noise_timer;
    uint16_t noise;
} voice;

static voice g_v[VOICES];
static uint32_t g_grain = 256, g_voices = VOICES, g_mode;
static uint64_t g_frames, g_nonzero;
static uint64_t g_note_hash;
static uint32_t g_note_bytes;
static int g_diva_enabled;

static uint64_t sas_hash(const void *p, uint32_t n) {
    uint64_t h = 0xCBF29CE484222325u;
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 0x100000001B3u;
    return h;
}

void sas_set_note_sound(uint64_t hash, uint32_t bytes) { g_note_hash = hash; g_note_bytes = bytes; }
void sas_set_diva_sound(int on) { g_diva_enabled = on != 0; }

static int clamp16(int64_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int)v; }

static inline int32_t clamp16_32(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* ---- reverb --------------------------------------------------------------- */

/* The chip's reverb registers, in their order there; offsets are in units of four samples. */
enum { dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2, mLSAME, mRSAME, mLCOMB1, mRCOMB1,
       mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF,
       mLAPF1, mRAPF1, mLAPF2, mRAPF2, REGS };
enum { REV_OFF = -1, REV_ECHO = 6, REV_DELAY = 7, REV_TYPES = 9 };
static const char *const REV_NAME[REV_TYPES] = { "room", "studio-small", "studio-medium", "studio-large", "hall",
                                                 "space", "echo", "delay", "pipe" };
static const uint16_t REV[REV_TYPES][REGS] = {
    { 0x007D,0x005B,0x6D80,0x54B8,0xBED0,0x0000,0x0000,0xBA80, 0x5800,0x5300,0x04D6,0x0333,0x03F0,0x0227,0x0374,0x01EF,
      0x0334,0x01B5,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000, 0x0000,0x0000,0x01B4,0x0136,0x00B8,0x005C },
    { 0x0033,0x0025,0x70F0,0x4FA8,0xBCE0,0x4410,0xC0F0,0x9C00, 0x5280,0x4EC0,0x03E4,0x031B,0x03A4,0x02AF,0x0372,0x0266,
      0x031C,0x025D,0x025C,0x018E,0x022F,0x0135,0x01D2,0x00B7, 0x018F,0x00B5,0x00B4,0x0080,0x004C,0x0026 },
    { 0x00B1,0x007F,0x70F0,0x4FA8,0xBCE0,0x4510,0xBEF0,0xB4C0, 0x5280,0x4EC0,0x0904,0x076B,0x0824,0x065F,0x07A2,0x0616,
      0x076C,0x05ED,0x05EC,0x042E,0x050F,0x0305,0x0462,0x02B7, 0x042F,0x0265,0x0264,0x01B2,0x0100,0x0080 },
    { 0x00E3,0x00A9,0x6F60,0x4FA8,0xBCE0,0x4510,0xBEF0,0xA680, 0x5680,0x52C0,0x0DFB,0x0B58,0x0D09,0x0A3C,0x0BD9,0x0973,
      0x0B59,0x08DA,0x08D9,0x05E9,0x07EC,0x04B0,0x06EF,0x03D2, 0x05EA,0x031D,0x031C,0x0238,0x0154,0x00AA },
    { 0x01A5,0x0139,0x6000,0x5000,0x4C00,0xB800,0xBC00,0xC000, 0x6000,0x5C00,0x15BA,0x11BB,0x14C2,0x10BD,0x11BC,0x0DC1,
      0x11C0,0x0DC3,0x0DC0,0x09C1,0x0BC4,0x07C1,0x0A00,0x06CD, 0x09C2,0x05C1,0x05C0,0x041A,0x0274,0x013A },
    { 0x033D,0x0231,0x7E00,0x5000,0xB400,0xB000,0x4C00,0xB000, 0x6000,0x5400,0x1ED6,0x1A31,0x1D14,0x183B,0x1BC2,0x16B2,
      0x1A32,0x15EF,0x15EE,0x1055,0x1334,0x0F2D,0x11F6,0x0C5D, 0x1056,0x0AE1,0x0AE0,0x07A2,0x0464,0x0232 },
    { 0x0001,0x0001,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,0x8100, 0x0000,0x0000,0x1FFF,0x0FFF,0x1005,0x0005,0x0000,0x0000,
      0x1005,0x0005,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000, 0x0000,0x0000,0x1004,0x1002,0x0004,0x0002 },
    { 0x0001,0x0001,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,0x0000, 0x0000,0x0000,0x1FFF,0x0FFF,0x1005,0x0005,0x0000,0x0000,
      0x1005,0x0005,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000, 0x0000,0x0000,0x1004,0x1002,0x0004,0x0002 },
    { 0x0017,0x0013,0x70F0,0x4FA8,0xBCE0,0x4510,0xBEF0,0x8500, 0x5F80,0x54C0,0x0371,0x02AF,0x02E5,0x01DF,0x02B0,0x01D7,
      0x0358,0x026A,0x01D6,0x011E,0x012D,0x00B1,0x011F,0x0059, 0x01A0,0x00E3,0x0058,0x0040,0x0028,0x0014 },
};
#define LINE 0x10000                       /* samples of delay kept: more than the longest offset, 0x1FFF * 4 */
static int16_t g_line[LINE];
static uint32_t g_line_at;
static int32_t g_reg[REGS];
static int g_type = REV_OFF, g_dry = 1, g_wet, g_delay = 127, g_feedback = 127, g_forced = -1;
static int32_t g_send[2];                  /* how loud the reverb comes back */
static int32_t g_in[2], g_out[2], g_was[2];
static int g_half;

static void reverb_set(void) {
    if (g_type == REV_OFF) return;
    for (int i = 0; i < REGS; i++) {
        const int gain = (i >= vIIR && i <= vAPF2);
        g_reg[i] = gain ? (int16_t)REV[g_type][i] : REV[g_type][i] * 4;
    }
    if (g_type != REV_ECHO && g_type != REV_DELAY) return;
    /* These two alone take a length and a strength. */
    for (int i = 0; i < REGS; i++)
        if (i < vIIR || i > vAPF2) g_reg[i] = g_reg[i] * (g_delay + 1) / 128 / 4 * 4 + (i < vIIR ? 4 : 0);
    if (g_type == REV_ECHO) g_reg[vWALL] = -(g_feedback * 0x7F00 / 127);
}

static void reverb_type(int type) {
    if (g_forced >= 0) type = g_forced;
    if (type < REV_OFF || type >= REV_TYPES || type == g_type) return;
    g_type = type;
    memset(g_line, 0, sizeof g_line);
    g_in[0] = g_in[1] = g_out[0] = g_out[1] = g_was[0] = g_was[1] = 0;
    reverb_set();
}

static int32_t line_get(int32_t offset) { return g_line[(g_line_at + (uint32_t)offset) % LINE]; }
static void line_put(int32_t offset, int64_t v) { g_line[(g_line_at + (uint32_t)offset) % LINE] = (int16_t)clamp16(v); }

static void reflect(int32_t in, int to, int from) {
    const int64_t before = line_get(g_reg[to] - 1);
    const int64_t v = in + ((int64_t)line_get(g_reg[from]) * g_reg[vWALL] >> 15) - before;
    line_put(g_reg[to], (v * g_reg[vIIR] >> 15) + before);
}

static int32_t all_pass(int64_t v, int at, int gain, int back) {
    const int64_t held = line_get(g_reg[at] - g_reg[back]);
    v = clamp16(v - (held * g_reg[gain] >> 15));
    line_put(g_reg[at], v);
    return clamp16((v * g_reg[gain] >> 15) + held);
}

/* One step at half the output's rate, which is what the chip runs its reverb at. */
static void reverb_step(int32_t left, int32_t right) {
    left = clamp16(left); right = clamp16(right);
    reflect(left, mLSAME, dLSAME);
    reflect(right, mRSAME, dRSAME);
    reflect(left, mLDIFF, dRDIFF);
    reflect(right, mRDIFF, dLDIFF);
    for (int c = 0; c < 2; c++) {
        int64_t v = ((int64_t)g_reg[vCOMB1] * line_get(g_reg[mLCOMB1 + c]) + (int64_t)g_reg[vCOMB2] * line_get(g_reg[mLCOMB2 + c])
                   + (int64_t)g_reg[vCOMB3] * line_get(g_reg[mLCOMB3 + c]) + (int64_t)g_reg[vCOMB4] * line_get(g_reg[mLCOMB4 + c])) >> 15;
        v = all_pass(v, mLAPF1 + c, vAPF1, dAPF1);
        g_was[c] = g_out[c];
        g_out[c] = all_pass(v, mLAPF2 + c, vAPF2, dAPF2);
    }
    g_line_at = (g_line_at + 1) % LINE;
}

/* The voices' sends in, the reverb out, a sample of each at the full rate. */
static void reverb(int32_t *left, int32_t *right) {
    if (g_type == REV_OFF) { *left = *right = 0; return; }
    if (g_half) {
        reverb_step((g_in[0] + *left) / 2, (g_in[1] + *right) / 2);
        *left = (g_was[0] + g_out[0]) / 2;
        *right = (g_was[1] + g_out[1]) / 2;
    } else {
        g_in[0] = *left;
        g_in[1] = *right;
        *left = g_out[0];
        *right = g_out[1];
    }
    g_half = !g_half;
}

/* ---- voices ---------------------------------------------------------------- */

#ifdef SAS_TEST
int sas_plain;                                /* tests/sas_test.c: as it was */
#else
enum { sas_plain = 0 };
#endif

/* The game plays a sound on two voices at once: what was made of a block for one serves the other, within a mix. */
#define SHARED 64
static struct { const uint8_t *from; int16_t before[2], block[28]; } g_shared[SHARED];
static void shared_forget(void) { for (int i = 0; i < SHARED; i++) g_shared[i].from = NULL; }

static int adpcm_block(voice *v) {
    static const int F0[5] = { 0, 60, 115, 98, 122 }, F1[5] = { 0, 0, -52, -55, -60 };
    const uint32_t src_size = v->diva ? DIVA_NOTE_SOUND_BYTES : v->size;
    if (v->last || v->pos + 16 > src_size) return 0;
    const uint8_t *b = v->diva ? (DIVA_NOTE_SOUND + v->pos) : psp_mem_ptr(v->addr + v->pos, 16);
    if (!b || b[1] == 7) return 0;            /* 7 closes the data and holds none */
    const int shift = b[0] & 15, filter = b[0] >> 4 > 4 ? 0 : b[0] >> 4;
    if (b[1] & 4) v->loop_pos = v->pos;
    __typeof__(g_shared[0]) *k = &g_shared[(uintptr_t)b / 16 % SHARED];
    if (sas_plain) {                          /* the plain way, to test the other */
        for (int i = 0; i < 28; i++) {
            const int nibble = b[2 + i / 2] >> (i & 1 ? 4 : 0) & 15;
            const int s = clamp16(((int16_t)(nibble << 12) >> shift) + ((F0[filter] * v->h1 + F1[filter] * v->h2) >> 6));
            v->h2 = v->h1;
            v->block[i] = (int16_t)(v->h1 = s);
        }
        goto made;
    }
    if (k->from != b || k->before[0] != v->h1 || k->before[1] != v->h2) {
        const int f0 = F0[filter], f1 = F1[filter];
        int h1 = v->h1, h2 = v->h2;
        k->from = b;
        k->before[0] = (int16_t)h1;
        k->before[1] = (int16_t)h2;
        for (int i = 0; i < 14; i++) {
            const int two = b[2 + i], a = clamp16_32(((int16_t)(two << 12) >> shift) + ((f0 * h1 + f1 * h2) >> 6));
            h2 = clamp16_32(((int16_t)((two & 0xF0) << 8) >> shift) + ((f0 * a + f1 * h1) >> 6));
            k->block[i * 2] = (int16_t)a;
            k->block[i * 2 + 1] = (int16_t)h2;
            h1 = h2;
            h2 = a;
        }
    }
    memcpy(v->block, k->block, sizeof v->block);
    v->h1 = v->block[27];
    v->h2 = v->block[26];
made:
    v->pos += 16;
    if (b[1] & 1) {
        if ((b[1] & 2) && v->loop) v->pos = v->loop_pos;
        else v->last = 1;
    }
    return 1;
}

/* The voice's next sample; 0 when there is none. */
static int fetch(voice *v, int *out) {
    if (v->source == SRC_ADPCM) {
        if (v->at >= 28) {
            if (!adpcm_block(v)) return 0;
            v->at = 0;
        }
        *out = v->block[v->at++];
        return 1;
    }
    if (v->pos >= v->size) {
        if (v->loop < 0 || (uint32_t)v->loop >= v->size) return 0;
        v->pos = (uint32_t)v->loop;
    }
    *out = (int16_t)psp_read16(v->addr + v->pos++ * 2);
    return 1;
}

static int noise_next(voice *v) {
    const uint16_t n = v->noise;
    v->noise_timer -= v->noise_step;
    if (v->noise_timer < 0) {
        v->noise = (uint16_t)(n << 1 | ((n >> 15 ^ n >> 12 ^ n >> 11 ^ n >> 10 ^ 1) & 1));
        for (int i = 0; i < 2 && v->noise_timer < 0; i++) v->noise_timer += 0x20000 >> v->noise_shift;
    }
    return (int16_t)v->noise;
}

static void envelope(voice *v) {
    if (v->phase == PH_OFF) return;
    const int64_t rate = v->rate[v->phase];
    int64_t e = v->env;
    switch (v->mode[v->phase]) {
    case LINEAR_UP:   e += rate; break;
    case LINEAR_DOWN: e -= rate; break;
    case BENT:        e += e < FULL / 4 * 3 ? rate : rate / 4; break;
    case CURVE_DOWN:  e -= (e * rate >> 32) + (rate != 0); break;
    case CURVE_UP:    e += ((FULL - e) * rate >> 32) + (rate != 0); break;
    case DIRECT:      e = rate; break;
    }
    if (e < 0) e = 0;
    if (e > FULL) e = FULL;
    if (v->phase == PH_ATTACK && (e >= FULL || v->mode[PH_ATTACK] == DIRECT)) v->phase = PH_DECAY;
    else if (v->phase == PH_DECAY && (e <= v->sustain || v->mode[PH_DECAY] == DIRECT)) {
        v->phase = PH_SUSTAIN;
        if (v->mode[PH_DECAY] != DIRECT) e = v->sustain;
    } else if (v->phase == PH_RELEASE && e <= 0) { v->phase = PH_OFF; v->on = 0; }
    v->env = (int32_t)e;
}

static void mix_voice(voice *v, int32_t (*mix)[4], uint32_t frames) {
    for (uint32_t i = 0; i < frames && v->on; i++) {
        int s;
        if (v->source == SRC_NOISE) s = noise_next(v);
        else {
            s = v->now + ((v->next - v->now) * (int)v->frac >> UNITY);
            for (v->frac += v->pitch; v->frac >= 1u << UNITY; v->frac -= 1u << UNITY) {
                v->now = v->next;
                if (v->end) { v->on = 0; v->phase = PH_OFF; v->env = 0; break; }
                if (!fetch(v, &v->next)) { v->next = 0; v->end = 1; }
            }
        }
        envelope(v);
        s = (int)((int64_t)s * (v->env >> 15) >> 15);
        for (int c = 0; c < 4; c++) mix[i][c] += s * v->vol[c] >> UNITY;
    }
}

/* The same, to the bit, for what plays samples: most of a song's time in here goes there. The numbers fit 32 bits: a sample 16, the
 * envelope 15 and one. `sends`: whether the last two volumes are heard at all. */
static void mix_fast(voice *v, int32_t (*mix)[4], uint32_t frames, int sends) {
    const int32_t l = v->vol[0], r = v->vol[1], sl = v->vol[2], sr = v->vol[3];
    const uint32_t pitch = v->pitch;
    uint32_t frac = v->frac;
    int now = v->now, next = v->next, at = v->at;
    const int simple = v->source == SRC_ADPCM;
    sends = sends && (sl || sr);
    for (uint32_t i = 0; i < frames; i++) {
        /* at its own pitch and at a loudness that stays, as nearly all of the game's sounds are: to the end of the block at once */
        while (simple && pitch == 1u << UNITY && !frac && !v->end && at < 28 && i < frames && v->phase == PH_SUSTAIN
               && (v->rate[PH_SUSTAIN] ? v->env == FULL && v->mode[PH_SUSTAIN] == LINEAR_UP && v->rate[PH_SUSTAIN] > 0 : v->mode[PH_SUSTAIN] != DIRECT)) {
            const uint32_t n = frames - i < (uint32_t)(28 - at) ? frames - i : (uint32_t)(28 - at);
            const int32_t loud = v->env >> 15;
            const int16_t *b = v->block + at;
            int32_t (*m)[4] = mix + i;
            if (l == r && !sends) for (uint32_t j = 0; j < n; j++) {
                const int32_t x = (now * loud >> 15) * l >> UNITY;
                now = next; next = b[j];
                m[j][0] += x; m[j][1] += x;
            } else for (uint32_t j = 0; j < n; j++) {
                const int32_t x = now * loud >> 15;
                now = next; next = b[j];
                m[j][0] += x * l >> UNITY; m[j][1] += x * r >> UNITY;
                if (sends) { m[j][2] += x * sl >> UNITY; m[j][3] += x * sr >> UNITY; }
            }
            i += n;
            at += (int)n;
        }
        if (i == frames) break;
        int s = now + ((next - now) * (int)frac >> UNITY);
        for (frac += pitch; frac >= 1u << UNITY; frac -= 1u << UNITY) {
            now = next;
            if (v->end) { v->on = 0; v->phase = PH_OFF; v->env = 0; goto over; }
            if (simple && at < 28) { next = v->block[at++]; continue; }
            v->at = at;
            if (!fetch(v, &next)) { next = 0; v->end = 1; }
            at = v->at;
        }
        const int phase = v->phase, mode = v->mode[phase & 3];
        const int32_t rate = v->rate[phase & 3];
        if (phase == PH_SUSTAIN && !rate && mode != DIRECT) ;       /* it stays */
        else if (phase == PH_SUSTAIN && mode == LINEAR_DOWN && rate > 0) v->env = v->env > rate ? v->env - rate : 0;
        else envelope(v);
        s = s * (v->env >> 15) >> 15;
        mix[i][0] += s * l >> UNITY;
        mix[i][1] += s * r >> UNITY;
        if (sends) { mix[i][2] += s * sl >> UNITY; mix[i][3] += s * sr >> UNITY; }
        if (!v->on) break;
    }
over:
    v->frac = frac; v->now = now; v->next = next; v->at = at;
}

/* What `held` brings is added at its own volumes; NULL for none. */
static void render(uint32_t to, const int32_t *held) {
    static int32_t mix[MAX_GRAIN][4];
    const int raw = g_mode == 1;              /* sends kept apart, for a game to work on */
    int16_t *out = psp_mem_ptr(to, g_grain * (raw ? 8 : 4));
    memset(mix, 0, g_grain * sizeof mix[0]);
    shared_forget();
    for (uint32_t i = 0; i < g_voices; i++)
        if (g_v[i].on && !g_v[i].paused) { if (sas_plain || g_v[i].source == SRC_NOISE) mix_voice(&g_v[i], mix, g_grain); else mix_fast(&g_v[i], mix, g_grain, raw || g_type != REV_OFF); }
    g_frames++;
    if (!out) return;
    const int32_t hl = held ? held[0] : 0, hr = held ? held[1] : 0;
    if (!sas_plain && !raw && g_type == REV_OFF && hl >= 0 && hl <= 0x7FFF && hr >= 0 && hr <= 0x7FFF) {        /* no reverb, so nothing wet */
        for (uint32_t i = 0; i < g_grain; i++) {
            const int32_t a = clamp16_32((g_dry ? mix[i][0] : 0) + (out[i * 2] * hl >> UNITY)), b = clamp16_32((g_dry ? mix[i][1] : 0) + (out[i * 2 + 1] * hr >> UNITY));
            out[i * 2] = (int16_t)a;
            out[i * 2 + 1] = (int16_t)b;
            g_nonzero += (a | b) != 0;
        }
        return;
    }
    for (uint32_t i = 0; i < g_grain; i++) {
        if (raw) { for (int c = 0; c < 4; c++) out[i * 4 + c] = (int16_t)clamp16(mix[i][c]); continue; }
        int32_t wet[2] = { mix[i][2], mix[i][3] };
        reverb(&wet[0], &wet[1]);
        for (int c = 0; c < 2; c++) {
            int64_t v = g_dry ? mix[i][c] : 0;
            if (g_wet) v += (int64_t)wet[c] * g_send[c] >> UNITY;
            if (held) v += out[i * 2 + c] * (int64_t)held[c] >> UNITY;
            out[i * 2 + c] = (int16_t)clamp16(v);
        }
        g_nonzero += out[i * 2] || out[i * 2 + 1];
    }
}

/* ---- the calls -------------------------------------------------------------- */

#define ERR_VOICE 0x80420010u
static voice *asked(void) {
    const uint32_t i = psp_arg(1);
    psp_ret(i < VOICES ? 0 : ERR_VOICE);
    return i < VOICES ? &g_v[i] : NULL;
}

static void force(int type) {
    g_forced = type;
    if (type < 0) return;
    reverb_type(type);
    g_dry = g_wet = 1;
    g_send[0] = g_send[1] = 0xC00;            /* the level the game has for it, and never uses */
}

void psp_sas_reset(void) {
    memset(g_v, 0, sizeof g_v);
    for (int i = 0; i < VOICES; i++) {
        g_v[i].pitch = 1 << UNITY;
        g_v[i].phase = PH_OFF;
        g_v[i].noise = 1;
    }
    g_grain = 256; g_voices = VOICES; g_mode = 0;
    g_frames = g_nonzero = 0;
    g_type = REV_OFF; g_dry = 1; g_wet = 0; g_send[0] = g_send[1] = 0; g_delay = g_feedback = 127;
    const char *want = getenv("MEGPOID_REVERB");
    for (int i = 0; want && i < REV_TYPES; i++) if (!strcmp(want, REV_NAME[i])) force(i);
    if (want && *want && g_forced < 0) fprintf(stderr, "sound: no reverb is called \"%s\"\n", want);
}
void psp_sas_init(void) { psp_sas_reset(); }
uint64_t psp_sas_frames(void) { return g_frames; }
uint64_t psp_sas_nonzero(void) { return g_nonzero; }

/* (core, grain, voices, output mode, rate) */
static void hle_Init(void) {
    psp_sas_reset();
    if (psp_arg(1) && psp_arg(1) <= MAX_GRAIN) g_grain = psp_arg(1);
    if (psp_arg(2) && psp_arg(2) <= VOICES) g_voices = psp_arg(2);
    g_mode = psp_arg(3);
    psp_ret(0);
}
static void hle_Core(void) { render(psp_arg(1), NULL); psp_ret(0); }
/* (core, buffer, left, right): the voices on top of what the buffer holds, that at the given volumes. */
static void hle_CoreWithMix(void) {
    const int32_t held[2] = { (int32_t)psp_arg(2), (int32_t)psp_arg(3) };
    render(psp_arg(1), held);
    psp_ret(0);
}

static void source(voice *v, int kind, uint32_t addr, uint32_t size, int loop) {
    v->source = kind; v->addr = addr; v->size = size; v->loop = loop;
    v->pos = v->loop_pos = 0;
    v->diva = 0;
    if (kind == SRC_ADPCM && g_diva_enabled && g_note_bytes && size + 64 >= g_note_bytes && size <= g_note_bytes + 64) {
        const uint8_t *p = psp_mem_ptr(addr, g_note_bytes);
        if (p && sas_hash(p, g_note_bytes) == g_note_hash) v->diva = 1;
    }
}
static void hle_SetVoice(void) { voice *v = asked(); if (v) source(v, SRC_ADPCM, psp_arg(2), psp_arg(3), (int)psp_arg(4)); }
static void hle_SetVoicePCM(void) { voice *v = asked(); if (v) source(v, SRC_PCM, psp_arg(2), psp_arg(3), (int)psp_arg(4)); }
/* (core, voice, frequency 0..63) */
static void hle_SetNoise(void) {
    voice *v = asked();
    if (!v) return;
    v->source = SRC_NOISE;
    v->noise_shift = psp_arg(2) >> 2 & 15;
    v->noise_step = 4 + (psp_arg(2) & 3);
    v->noise_timer = 0;
}
static void hle_SetPitch(void) { voice *v = asked(); if (v) v->pitch = psp_arg(2) & 0x7FFF; }
static void hle_SetVolume(void) { voice *v = asked(); if (v) for (int c = 0; c < 4; c++) v->vol[c] = (int32_t)psp_arg(2 + c); }

/* (core, voice, which, attack, decay, sustain, release), the same for rates and shapes */
static void hle_SetADSR(void) {
    voice *v = asked();
    if (v) for (int i = 0; i < 4; i++) if (psp_arg(2) >> i & 1) v->rate[i] = (int32_t)psp_arg(3 + i);
}
static void hle_SetADSRmode(void) {
    voice *v = asked();
    if (v) for (int i = 0; i < 4; i++) if (psp_arg(2) >> i & 1) v->mode[i] = (int)psp_arg(3 + i);
}
static void hle_SetSL(void) { voice *v = asked(); if (v) v->sustain = (int32_t)psp_arg(2); }

/* The chip's 7-bit rate, a step of 7 to 4 at a power of two, as an amount per sample. */
static int32_t packed_rate(uint32_t n) {
    n &= 0x7F;
    if (n == 0x7F) return 0;
    const int32_t r = (int32_t)((7u - (n & 3)) << 26 >> (n >> 2));
    return r ? r : 1;
}
/* (core, voice, attack|decay|sustain level, sustain|release): the chip's own two registers */
static void hle_SetSimpleADSR(void) {
    static const int SUSTAIN[4] = { LINEAR_UP, LINEAR_DOWN, BENT, CURVE_DOWN };
    voice *v = asked();
    if (!v) return;
    const uint32_t a = psp_arg(2), b = psp_arg(3), out = b & 0x1F;
    v->rate[PH_ATTACK] = packed_rate(a >> 8);
    v->mode[PH_ATTACK] = a & 0x8000 ? BENT : LINEAR_UP;
    v->rate[PH_DECAY] = (a >> 4 & 15) ? (int32_t)(0x80000000u >> (a >> 4 & 15)) : 0x7FFFFFFF;
    v->mode[PH_DECAY] = CURVE_DOWN;
    v->sustain = (int32_t)(((a & 15) + 1) << 26);
    v->rate[PH_SUSTAIN] = packed_rate(b >> 6);
    v->mode[PH_SUSTAIN] = SUSTAIN[b >> 14 & 3];
    v->mode[PH_RELEASE] = b & 0x20 ? CURVE_DOWN : LINEAR_DOWN;
    if (out == 31) v->rate[PH_RELEASE] = 0;
    else if (b & 0x20) v->rate[PH_RELEASE] = out ? (int32_t)(0x80000000u >> out) : 0x7FFFFFFF;
    else v->rate[PH_RELEASE] = 0x20000000 >> out ? 0x20000000 >> out : 1;
}

static void hle_SetKeyOn(void) {
    voice *v = asked();
    if (!v) return;
    v->on = 1; v->paused = v->end = v->last = 0;
    v->pos = v->loop_pos = v->frac = 0;
    v->at = 28;
    v->h1 = v->h2 = 0;
    v->env = 0;
    v->phase = PH_ATTACK;
    v->now = v->next = 0;
    if (v->source == SRC_NOISE) return;
    if (v->source == SRC_NONE || !fetch(v, &v->now)) { v->on = 0; v->phase = PH_OFF; return; }
    if (!fetch(v, &v->next)) { v->next = 0; v->end = 1; }
}
static void hle_SetKeyOff(void) { voice *v = asked(); if (v && v->on) v->phase = PH_RELEASE; }
static void hle_SetPause(void) {
    for (int i = 0; i < VOICES; i++) if (psp_arg(1) >> i & 1) g_v[i].paused = psp_arg(2) != 0;
    psp_ret(0);
}
static void flags(int ended) {
    uint32_t f = 0;
    for (int i = 0; i < VOICES; i++) f |= (uint32_t)(ended ? !g_v[i].on : g_v[i].paused) << i;
    psp_ret(f);
}
static void hle_GetEndFlag(void) { flags(1); }
static void hle_GetPauseFlag(void) { flags(0); }
static void hle_GetEnvelopeHeight(void) { voice *v = asked(); if (v) psp_ret((uint32_t)v->env); }
static void hle_GetAllEnvelopeHeights(void) {
    for (uint32_t i = 0; i < VOICES; i++) psp_write32(psp_arg(1) + i * 4, (uint32_t)g_v[i].env);
    psp_ret(0);
}

static void hle_SetGrain(void) { if (psp_arg(1) && psp_arg(1) <= MAX_GRAIN) g_grain = psp_arg(1); psp_ret(0); }
static void hle_GetGrain(void) { psp_ret(g_grain); }
static void hle_SetOutputmode(void) { g_mode = psp_arg(1); psp_ret(0); }
static void hle_GetOutputmode(void) { psp_ret(g_mode); }

static void hle_RevType(void) { reverb_type((int)psp_arg(1)); psp_ret(0); }
static void hle_RevParam(void) { g_delay = psp_arg(1) & 127; g_feedback = psp_arg(2) & 127; reverb_set(); psp_ret(0); }
static void hle_RevEVOL(void) { g_send[0] = (int32_t)psp_arg(1); g_send[1] = (int32_t)psp_arg(2); psp_ret(0); }
static void hle_RevVON(void) { g_dry = psp_arg(1) & 1; g_wet = psp_arg(2) & 1; psp_ret(0); }

void psp_sas_register(void) {
    static const struct { uint32_t nid; const char *name; void (*call)(void); } CALL[] = {
        { 0x42778A9F, "__sceSasInit", hle_Init },
        { 0xA3589D81, "__sceSasCore", hle_Core },
        { 0x50A14DFC, "__sceSasCoreWithMix", hle_CoreWithMix },
        { 0x99944089, "__sceSasSetVoice", hle_SetVoice },
        { 0xE1CD9561, "__sceSasSetVoicePCM", hle_SetVoicePCM },
        { 0xB7660A23, "__sceSasSetNoise", hle_SetNoise },
        { 0xAD84D37F, "__sceSasSetPitch", hle_SetPitch },
        { 0x440CA7D8, "__sceSasSetVolume", hle_SetVolume },
        { 0x019B25EB, "__sceSasSetADSR", hle_SetADSR },
        { 0x9EC3676A, "__sceSasSetADSRmode", hle_SetADSRmode },
        { 0xCBCD4F79, "__sceSasSetSimpleADSR", hle_SetSimpleADSR },
        { 0x5F9529F6, "__sceSasSetSL", hle_SetSL },
        { 0x76F01ACA, "__sceSasSetKeyOn", hle_SetKeyOn },
        { 0xA0CF2FA4, "__sceSasSetKeyOff", hle_SetKeyOff },
        { 0x787D04D5, "__sceSasSetPause", hle_SetPause },
        { 0x68A46B95, "__sceSasGetEndFlag", hle_GetEndFlag },
        { 0x2C8E6AB3, "__sceSasGetPauseFlag", hle_GetPauseFlag },
        { 0x74AE582A, "__sceSasGetEnvelopeHeight", hle_GetEnvelopeHeight },
        { 0x07F58C24, "__sceSasGetAllEnvelopeHeights", hle_GetAllEnvelopeHeights },
        { 0xD1E0A01E, "__sceSasSetGrain", hle_SetGrain },
        { 0xBD11B7C2, "__sceSasGetGrain", hle_GetGrain },
        { 0xE855BF76, "__sceSasSetOutputmode", hle_SetOutputmode },
        { 0xE175EF66, "__sceSasGetOutputmode", hle_GetOutputmode },
        { 0x33D4AB37, "__sceSasRevType", hle_RevType },
        { 0x267A6DD2, "__sceSasRevParam", hle_RevParam },
        { 0xD5A229C9, "__sceSasRevEVOL", hle_RevEVOL },
        { 0xF983B186, "__sceSasRevVON", hle_RevVON },
    };
    for (size_t i = 0; i < sizeof CALL / sizeof *CALL; i++) psp_hle_register(CALL[i].nid, "sceSasCore", CALL[i].name, CALL[i].call);
}
