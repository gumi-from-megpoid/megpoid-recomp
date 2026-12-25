/* sceAtrac3plus on a console. Its processor has better to do than ATRAC3+, so console/convert.c has made the songs
 * ADPCM beforehand, in the same kind of file, with frames of the same number of samples: the game streams them as ever.
 * A frame: for each channel the first sample and the step's index (4 bytes), then 4 bits a sample, channel after channel. */
#include "rt.h"
#include <psprecomp/hle.h>
#include <stdlib.h>
#include <string.h>

#define IDS 6
#define ADPCM_TAG 0x4D47u
#define SAMPLES 2048
#define RING 48                 /* frames held of a song that is streamed: 2 s */
#define ERR_NO_ID        0x80630003u
#define ERR_BAD_ID       0x80630005u
#define ERR_FORMAT       0x80630006u
#define ERR_BAD_SAMPLE   0x80630015u
#define ERR_ADD_TOO_MUCH 0x80630018u
#define ERR_NO_2ND_BUF   0x80630022u
#define ERR_NO_DATA      0x80630023u
#define ERR_ALL_DECODED  0x80630024u

typedef struct {
    int used, channels, sound;
    uint32_t data_at, frame_bytes, frames, delay, total, at, buffer, buffer_size;
    int64_t loop_start, loop_end;
    int32_t loops;
    uint8_t *ring;              /* NULL: all of the song is in the game's buffer, and stays there */
    uint32_t first, held;       /* the frames in the ring: from file frame `first` on, around the loop if need be */
    uint32_t slot;              /* where `first` is in it */
    uint32_t next, part;        /* the frame, and how much of it, that comes next */
    int64_t pcm_frame;
    int16_t pcm[SAMPLES * 2];
} song;
static song *g_song[IDS];

static song *arg(void) {
    const uint32_t id = psp_arg(0);
    if (id < IDS && g_song[id]) return g_song[id];
    psp_ret(ERR_BAD_ID);
    return NULL;
}
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t frame_of(const song *s, uint32_t sample) { return (sample + s->delay) / SAMPLES; }
static int looping(const song *s) { return s->loop_start >= 0 && s->loops != 0; }
static uint32_t after(const song *s, uint32_t f) {
    return looping(s) && f == frame_of(s, (uint32_t)s->loop_end) ? frame_of(s, (uint32_t)s->loop_start) : f + 1;
}

static void put(song *s, const uint8_t *from, uint32_t n) {
    while (n && s->next < s->frames && s->held < RING) {
        uint8_t *to = s->ring + (s->slot + s->held) % RING * s->frame_bytes;
        const uint32_t k = n < s->frame_bytes - s->part ? n : s->frame_bytes - s->part;
        memcpy(to + s->part, from, k);
        from += k;
        n -= k;
        if ((s->part += k) < s->frame_bytes) return;
        s->part = 0;
        s->held++;
        s->next = after(s, s->next);
    }
}
static uint32_t wanted(const song *s, uint32_t *offset) {       /* bytes to read next, and from where in the file */
    if (!s->ring || s->next >= s->frames) { *offset = 0; return 0; }
    const uint32_t last = looping(s) ? frame_of(s, (uint32_t)s->loop_end) + 1 : s->frames;
    uint32_t n = RING - s->held, most = s->buffer_size / s->frame_bytes;
    if (n > last - s->next && last > s->next) n = last - s->next;
    if (n > most) n = most;
    *offset = s->data_at + s->next * s->frame_bytes + s->part;
    return n ? n * s->frame_bytes - s->part : 0;
}
static uint32_t remaining(const song *s) { return !s->ring || s->next >= s->frames ? ~0u : s->held; }

static uint32_t open_song(song *s, uint32_t buffer, uint32_t size) {
    const uint8_t *b = size >= 12 ? psp_mem_ptr(buffer, size) : NULL, *fmt = NULL;
    uint32_t data = 0, base = 0;
    if (!b || memcmp(b, "RIFF", 4)) return ERR_FORMAT;
    s->loop_start = s->loop_end = -1;
    for (uint32_t p = 12; p + 8 <= size; ) {
        const uint8_t *c = b + p + 8;
        const uint32_t n = rd32(b + p + 4);
        if (!memcmp(b + p, "data", 4)) { s->data_at = p + 8; data = n; break; }
        if (n > size - p - 8) break;
        if (!memcmp(b + p, "fmt ", 4) && n >= 16) fmt = c;
        if (!memcmp(b + p, "fact", 4) && n >= 8) { s->total = rd32(c); s->delay = rd32(c + 4); base = n >= 12 ? rd32(c + 8) : s->delay; }
        if (!memcmp(b + p, "smpl", 4) && n >= 60 && rd32(c + 28)) { s->loop_start = rd32(c + 44); s->loop_end = rd32(c + 48); }
        p += 8 + n + (n & 1);
    }
    if (!fmt || !data) return ERR_FORMAT;
    const uint32_t tag = rd16(fmt);
    s->sound = tag == ADPCM_TAG;                                /* else it was not converted, and is silent */
    s->channels = (int)rd16(fmt + 2);
    s->frame_bytes = rd16(fmt + 12);
    if (!s->frame_bytes) return ERR_FORMAT;
    s->delay += tag == 0x0270 ? 69 : 368;                       /* the decoder's own, which the sound still has */
    s->frames = data / s->frame_bytes;
    if (!s->total) s->total = s->frames * SAMPLES > s->delay ? s->frames * SAMPLES - s->delay : 0;
    if (s->loop_start >= 0) {
        s->loop_start = s->loop_start > base ? s->loop_start - base : 0;
        s->loop_end = s->loop_end > base ? s->loop_end - base : 0;
        if (s->loop_end >= s->total) s->loop_end = (int64_t)s->total - 1;
        if (s->loop_end <= s->loop_start) s->loop_start = s->loop_end = -1;
    }
    s->buffer = buffer;
    s->buffer_size = size;
    s->pcm_frame = -1;
    if (s->data_at + s->frames * s->frame_bytes > size) {
        if (!(s->ring = malloc(RING * s->frame_bytes))) return ERR_NO_ID;
        put(s, b + s->data_at, size - s->data_at);
        if (s->held == RING) s->part = 0;
    }
    return 0;
}
static void close_song(uint32_t i) { free(g_song[i]->ring); free(g_song[i]); g_song[i] = NULL; }

static void hle_SetDataAndGetID(void) {
    for (uint32_t i = 0; i < IDS; i++) {
        if (g_song[i]) continue;
        if (!(g_song[i] = calloc(1, sizeof(song)))) break;
        const uint32_t rc = open_song(g_song[i], psp_arg(0), psp_arg(1));
        if (rc) close_song(i);
        psp_ret(rc ? rc : i);
        return;
    }
    psp_ret(ERR_NO_ID);
}
static void hle_ReleaseID(void) { if (arg()) { close_song(psp_arg(0)); psp_ret(0); } }

static const int16_t STEP[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int8_t TURN[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

void adpcm_decode(int16_t *out, const uint8_t *f, int channels) {
    const uint8_t *body = f + 4 * channels;
    for (int c = 0; c < channels; c++, body += SAMPLES / 2) {
        int v = (int16_t)rd16(f + 4 * c), k = f[4 * c + 2];
        int16_t *o = out + c;
        for (int i = 0; i < SAMPLES; i++) {
            const int n = i & 1 ? body[i >> 1] >> 4 : body[i >> 1] & 15, step = STEP[k];
            const int d = ((2 * (n & 7) + 1) * step) >> 3;
            v += n & 8 ? -d : d;
            if (v != (int16_t)v) v = v < 0 ? -32768 : 32767;
            k += TURN[n & 7];
            if ((unsigned)k > 88) k = k < 0 ? 0 : 88;
            o[i * 2] = (int16_t)v;
        }
    }
    if (channels == 1) for (int i = 0; i < SAMPLES; i++) out[i * 2 + 1] = out[i * 2];
}
static void decode(song *s, const uint8_t *f) {
    if (s->sound && f) adpcm_decode(s->pcm, f, s->channels);
    else memset(s->pcm, 0, sizeof s->pcm);
}

/* (id, out, samples given, ended, frames remaining) */
static void hle_DecodeData(void) {
    song *s = arg();
    if (!s) return;
    const uint32_t out = psp_arg(1), given = psp_arg(2), ended = psp_arg(3), left = psp_arg(4), stop = looping(s) ? (uint32_t)s->loop_end + 1 : s->total;
    if (given) psp_write32(given, 0);
    if (s->at >= stop) { if (ended) psp_write32(ended, 1); psp_ret(ERR_ALL_DECODED); return; }
    const uint32_t n = frame_of(s, s->at);
    if (n != s->pcm_frame) {
        const uint8_t *f = NULL;
        if (!s->ring) f = n < s->frames ? (const uint8_t *)rt_ptr(s->buffer) + s->data_at + n * s->frame_bytes : NULL;
        else {
            while (s->held && s->first != n) { s->first = after(s, s->first); s->slot = (s->slot + 1) % RING; s->held--; }
            if (!s->held) {
                if (left) psp_write32(left, 0);
                psp_ret(n >= s->frames ? ERR_ALL_DECODED : ERR_NO_DATA);
                return;
            }
            f = s->ring + s->slot * s->frame_bytes;
        }
        decode(s, f);
        s->pcm_frame = n;
    }
    const uint32_t skip = (s->at + s->delay) % SAMPLES;
    uint32_t count = SAMPLES - skip;
    if (count > stop - s->at) count = stop - s->at;
    psp_mem_write_block(out, s->pcm + skip * 2, count * 4);
    s->at += count;
    int done = 0;
    if (s->at >= stop) {
        if (looping(s)) { s->at = (uint32_t)s->loop_start; if (s->loops > 0) s->loops--; }
        else done = 1;
    }
    if (given) psp_write32(given, count);
    if (ended) psp_write32(ended, (uint32_t)done);
    if (left) psp_write32(left, remaining(s));
    psp_ret(0);
}
static void hle_GetRemainFrame(void) { song *s = arg(); if (s) { psp_write32(psp_arg(1), remaining(s)); psp_ret(0); } }

static void hle_GetStreamDataInfo(void) {   /* (id, where to write, bytes, offset in the file) */
    song *s = arg();
    if (!s) return;
    uint32_t offset;
    const uint32_t n = wanted(s, &offset);
    psp_write32(psp_arg(1), s->buffer);
    psp_write32(psp_arg(2), n);
    psp_write32(psp_arg(3), offset);
    psp_ret(0);
}
static void hle_AddStreamData(void) {
    song *s = arg();
    if (!s) return;
    uint32_t offset;
    if (psp_arg(1) > wanted(s, &offset)) { psp_ret(ERR_ADD_TOO_MUCH); return; }
    if (s->ring) put(s, rt_ptr(s->buffer), psp_arg(1));
    psp_ret(0);
}
static void jump(song *s, uint32_t sample) {
    if (!s->ring || (s->held && s->first == frame_of(s, sample))) return;
    s->held = s->slot = s->part = 0;
    s->first = s->next = frame_of(s, sample);
}
static void hle_GetBufferInfoForResetting(void) {
    song *s = arg();
    if (!s) return;
    if (psp_arg(1) > s->total) { psp_ret(ERR_BAD_SAMPLE); return; }
    jump(s, psp_arg(1));
    uint32_t offset;
    const uint32_t n = wanted(s, &offset), least = s->held >= 3 ? 0 : n < s->frame_bytes * 3 ? n : s->frame_bytes * 3;
    const uint32_t v[8] = { s->buffer, n, least, offset, s->buffer, 0, 0, 0 };
    psp_mem_write_block(psp_arg(2), v, sizeof v);
    psp_ret(0);
}
static void hle_ResetPlayPosition(void) {   /* (id, sample, bytes written, and to the second buffer) */
    song *s = arg();
    if (!s) return;
    if (psp_arg(1) > s->total) { psp_ret(ERR_BAD_SAMPLE); return; }
    jump(s, psp_arg(1));
    if (s->ring && (int32_t)psp_arg(2) > 0) put(s, rt_ptr(s->buffer), psp_arg(2));
    s->at = psp_arg(1);
    psp_ret(0);
}
static void hle_GetSecondBufferInfo(void) { if (arg()) { psp_write32(psp_arg(1), 0); psp_write32(psp_arg(2), 0); psp_ret(ERR_NO_2ND_BUF); } }
static void hle_SetSecondBuffer(void) { if (arg()) psp_ret(0); }
static void hle_SetLoopNum(void) { song *s = arg(); if (s) { s->loops = (int32_t)psp_arg(1); psp_ret(0); } }
static void hle_GetSoundSample(void) {
    song *s = arg();
    if (!s) return;
    psp_write32(psp_arg(1), s->total - 1);
    psp_write32(psp_arg(2), (uint32_t)s->loop_start);
    psp_write32(psp_arg(3), (uint32_t)s->loop_end);
    psp_ret(0);
}
static void hle_GetInternalErrorInfo(void) { if (arg()) { psp_write32(psp_arg(1), 0); psp_ret(0); } }

void atrac_register(void) {
    static const struct { uint32_t nid; psp_hle_fn fn; } ALL[] = {
        { 0x7A20E7AF, hle_SetDataAndGetID }, { 0x61EB33F5, hle_ReleaseID }, { 0x6A8C3CD5, hle_DecodeData }, { 0x9AE849A7, hle_GetRemainFrame },
        { 0x5D268707, hle_GetStreamDataInfo }, { 0x7DB31251, hle_AddStreamData }, { 0x2DD3E298, hle_GetBufferInfoForResetting },
        { 0x644E5607, hle_ResetPlayPosition }, { 0x83E85EA0, hle_GetSecondBufferInfo }, { 0x83BF7AFD, hle_SetSecondBuffer },
        { 0x868120B5, hle_SetLoopNum }, { 0xA2BBA8BE, hle_GetSoundSample }, { 0xE88F759B, hle_GetInternalErrorInfo } };
    for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) psp_hle_register(ALL[i].nid, NULL, NULL, ALL[i].fn);
}
