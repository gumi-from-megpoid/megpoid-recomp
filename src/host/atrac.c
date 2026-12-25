/* sceAtrac3plus: the game's songs, decoded by FFmpeg.
 *
 * The game streams: it fills its buffer, asks how much room there is and what offset of the file
 * belongs there, reads and reports. Everything reported is copied here at once, into a copy of the
 * whole file, so its buffer only ever carries the next read and what has been read stays for loops
 * and seeks. `have` marks the bytes of the copy that have arrived. */
#include "firmware.h"
#include "audio_file.h"
#include "song.h"
#include "state.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <libavcodec/avcodec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IDS 6
#define RATE 44100.0
#define ERR_NO_ID        0x80630003u
#define ERR_BAD_ID       0x80630005u
#define ERR_FORMAT       0x80630006u
#define ERR_BAD_SAMPLE   0x80630015u
#define ERR_ADD_TOO_MUCH 0x80630018u
#define ERR_NO_2ND_BUF   0x80630022u
#define ERR_NO_DATA      0x80630023u
#define ERR_ALL_DECODED  0x80630024u
#define ALL_LOADED       0xFFFFFFFFu
#define MAX_FRAME 4096

typedef struct {
    int used;
    AVCodecContext *av;
    AVPacket *packet;
    AVFrame *frame;
    uint8_t *file, *have;
    uint32_t file_size, data_at, frame_bytes, frame_samples;
    uint32_t delay;                       /* samples the encoder puts before the first real one */
    uint32_t total;                       /* samples there are to hear */
    int64_t loop_start, loop_end;         /* -1 for none */
    int32_t loops;                        /* left to do, negative for ever */
    uint32_t buffer, buffer_size;         /* the game's */
    uint32_t at;                          /* the next sample to give */
    int64_t next_frame;                   /* what the decoder is ready for, -1 after a jump */
    int16_t pcm[MAX_FRAME * 2];           /* the frame decoded last */
    int64_t pcm_frame;
    audio_sound *sound;                   /* a mod's song */
} song;

static song g_song[IDS];

static song *song_arg(void) {
    const uint32_t id = psp_arg(0);
    if (id < IDS && g_song[id].used) return &g_song[id];
    psp_ret(ERR_BAD_ID);
    return NULL;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

static void close_song(song *s) {
    avcodec_free_context(&s->av);
    av_packet_free(&s->packet);
    av_frame_free(&s->frame);
    free(s->file);
    free(s->have);
    audio_sound_close(s->sound);
    memset(s, 0, sizeof *s);
}

/* ---- where the data is --------------------------------------------------- */

static uint32_t frame_at(const song *s, int64_t n) { return s->data_at + (uint32_t)n * s->frame_bytes; }
static int64_t frame_of(const song *s, uint32_t sample) { return (sample + s->delay) / s->frame_samples; }

/* The first byte from `from` on that has (`state` 1) or has not (0) arrived. */
static uint32_t seek_state(const song *s, uint32_t from, int state) {
    const uint8_t *p = from < s->file_size ? memchr(s->have + from, state, s->file_size - from) : NULL;
    return p ? (uint32_t)(p - s->have) : s->file_size;
}

/* What to read next: the first gap from where playing is, or else from the start. */
static uint32_t next_gap(const song *s, uint32_t from, uint32_t *size) {
    uint32_t gap = seek_state(s, from, 0);
    if (gap == s->file_size) gap = seek_state(s, 0, 0);
    *size = seek_state(s, gap, 1) - gap;
    if (*size > s->buffer_size) *size = s->buffer_size;
    return gap;
}

static uint32_t play_offset(const song *s, uint32_t sample) {
    const int64_t n = frame_of(s, sample);
    return frame_at(s, n > 0 ? n - 1 : 0);      /* one before, which the decoder overlaps with */
}

static void arrive(song *s, uint32_t at, uint32_t n) {
    const void *from = n ? psp_mem_ptr(s->buffer, n) : NULL;
    if (!from) return;
    memcpy(s->file + at, from, n);
    memset(s->have + at, 1, n);
}

static uint32_t remaining_frames(const song *s) {
    if (seek_state(s, 0, 0) == s->file_size) return ALL_LOADED;
    const uint32_t from = frame_at(s, frame_of(s, s->at));
    return (seek_state(s, from, 0) - from) / s->frame_bytes;
}

/* ---- opening ------------------------------------------------------------- */

static uint32_t open_song(song *s, uint32_t buffer, uint32_t size) {
    const uint8_t *b = size >= 12 ? (const uint8_t *)psp_mem_ptr(buffer, size) : NULL;
    if (!b || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return ERR_FORMAT;
    const uint8_t *fmt = NULL;
    uint32_t fmt_size = 0, data_size = 0, loop_base = 0;
    s->loop_start = s->loop_end = -1;
    for (uint32_t p = 12; p + 8 <= size && !s->data_at;) {
        const uint8_t *c = b + p + 8;
        const uint32_t n = rd32(b + p + 4), room = size - p - 8;
        if (!memcmp(b + p, "data", 4)) { s->data_at = p + 8; data_size = n; break; }
        if (n > room) break;
        if (!memcmp(b + p, "fmt ", 4) && n >= 16) { fmt = c; fmt_size = n; }
        if (!memcmp(b + p, "fact", 4) && n >= 8) {
            s->total = rd32(c);
            s->delay = rd32(c + 4);
            loop_base = n >= 12 ? rd32(c + 8) : s->delay;
        }
        if (!memcmp(b + p, "smpl", 4) && n >= 60 && rd32(c + 28)) {
            s->loop_start = rd32(c + 44);
            s->loop_end = rd32(c + 48);
        }
        if (!memcmp(b + p, SONG_SOUND, 4) && n == sizeof(song_sound)) {
            song_sound w;
            memcpy(&w, c, sizeof w);
            w.path[sizeof w.path - 1] = 0;
            audio_sound_close(s->sound);
            s->sound = audio_file_start(w.path, w.start, w.seconds);
        }
        p += 8 + n + (n & 1);
    }
    if (!fmt || !s->data_at || !data_size) return ERR_FORMAT;

    const uint32_t tag = rd16(fmt);
    const int plus = tag == 0xFFFE;
    if (!plus && tag != 0x0270) return ERR_FORMAT;
    s->frame_bytes = rd16(fmt + 12);
    s->frame_samples = plus ? 2048 : 1024;
    if (!s->frame_bytes) return ERR_FORMAT;
    /* The decoder's own delay, on top of the encoder's that the file states. */
    s->delay += plus ? 368 : 69;
    const uint32_t in_file = data_size / s->frame_bytes * s->frame_samples;
    if (!s->total) s->total = in_file > s->delay ? in_file - s->delay : 0;
    if (s->loop_start >= 0) {
        s->loop_start = s->loop_start > loop_base ? s->loop_start - loop_base : 0;
        s->loop_end = s->loop_end > loop_base ? s->loop_end - loop_base : 0;
        if (s->loop_end >= s->total) s->loop_end = (int64_t)s->total - 1;
        if (s->loop_end <= s->loop_start) s->loop_start = s->loop_end = -1;
    }

    const AVCodec *codec = avcodec_find_decoder(plus ? AV_CODEC_ID_ATRAC3P : AV_CODEC_ID_ATRAC3);
    s->av = codec ? avcodec_alloc_context3(codec) : NULL;
    s->packet = av_packet_alloc();
    s->frame = av_frame_alloc();
    if (!s->av || !s->packet || !s->frame) return ERR_FORMAT;
    s->av->sample_rate = (int)rd32(fmt + 4);
    s->av->block_align = (int)s->frame_bytes;
    av_channel_layout_default(&s->av->ch_layout, (int)rd16(fmt + 2));
    if (!plus && fmt_size >= 18 && rd16(fmt + 16) <= fmt_size - 18) {
        s->av->extradata_size = (int)rd16(fmt + 16);
        s->av->extradata = av_mallocz((size_t)s->av->extradata_size + AV_INPUT_BUFFER_PADDING_SIZE);
        if (s->av->extradata) memcpy(s->av->extradata, fmt + 18, (size_t)s->av->extradata_size);
    }
    if (avcodec_open2(s->av, codec, NULL) < 0) return ERR_FORMAT;

    s->file_size = s->data_at + data_size / s->frame_bytes * s->frame_bytes;
    s->file = calloc(1, s->file_size + AV_INPUT_BUFFER_PADDING_SIZE);
    s->have = calloc(1, s->file_size);
    if (!s->file || !s->have) return ERR_FORMAT;
    s->buffer = buffer;
    s->buffer_size = size;
    s->next_frame = s->pcm_frame = -1;
    arrive(s, 0, size < s->file_size ? size : s->file_size);
    return 0;
}

/* (buffer, size) */
static void hle_SetDataAndGetID(void) {
    for (uint32_t i = 0; i < IDS; i++) {
        if (g_song[i].used) continue;
        const uint32_t rc = open_song(&g_song[i], psp_arg(0), psp_arg(1));
        if (rc) {
            fprintf(stderr, "atrac: cannot open the song (0x%08X)\n", rc);
            close_song(&g_song[i]);
            psp_ret(rc);
            return;
        }
        g_song[i].used = 1;
        state_music_open((int)i, g_song[i].total / RATE);
        psp_ret(i);
        return;
    }
    psp_ret(ERR_NO_ID);
}

static void hle_ReleaseID(void) {
    song *s = song_arg();
    if (!s) return;
    state_music_close((int)(s - g_song));
    close_song(s);
    psp_ret(0);
}

/* ---- decoding ------------------------------------------------------------ */

static int16_t to_pcm(float v) {
    v *= 32768.0f;
    return (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
}

/* A frame that cannot be decoded is silence: the song goes on. */
static void decode_frame(song *s, int64_t n) {
    memset(s->pcm, 0, sizeof s->pcm);
    s->pcm_frame = n;
    if (s->sound) {
        audio_sound_copy(s->sound, n * s->frame_samples - s->delay, s->frame_samples, s->pcm);     /* before the first sample there is silence */
        return;
    }
    s->packet->data = s->file + frame_at(s, n);
    s->packet->size = (int)s->frame_bytes;
    const int sent = avcodec_send_packet(s->av, s->packet);
    s->packet->data = NULL;
    s->packet->size = 0;
    if (sent < 0 || avcodec_receive_frame(s->av, s->frame) < 0) return;
    if (s->frame->format == AV_SAMPLE_FMT_FLTP) {
        const float *l = (const float *)s->frame->extended_data[0];
        const float *r = (const float *)s->frame->extended_data[s->frame->ch_layout.nb_channels > 1];
        for (int i = 0; i < s->frame->nb_samples && i < MAX_FRAME; i++) {
            s->pcm[i * 2] = to_pcm(l[i]);
            s->pcm[i * 2 + 1] = to_pcm(r[i]);
        }
    }
    av_frame_unref(s->frame);
}

static int frame_ready(const song *s, int64_t n) {
    const uint32_t at = frame_at(s, n);
    return at + s->frame_bytes <= s->file_size && seek_state(s, at, 0) >= at + s->frame_bytes;
}

/* What the next call gives. Meanwhile the game's other threads go on, among them the one that draws. */
static song *wait_for_sound(song *s) {
    audio_sound *const sound = s->sound;
    const int64_t upto = (int64_t)s->at + 2 * s->frame_samples;
    while (!audio_sound_ready(sound, upto)) {
        if (psp_threadman_intr_disabled()) { sleep_seconds(0.0005); continue; }
        psp_threadman_sleep_us(1000);
        if (!s->used || s->sound != sound) { psp_ret(ERR_BAD_ID); return NULL; }
    }
    return s;
}

/* (id, out, samples given, ended, frames remaining) */
static void hle_DecodeData(void) {
    song *s = song_arg();
    if (!s || (s->sound && !(s = wait_for_sound(s)))) return;
    const uint32_t out = psp_arg(1), given = psp_arg(2), ended = psp_arg(3), left = psp_arg(4);
    const int looping = s->loop_start >= 0 && s->loops != 0;
    const uint32_t stop = looping ? (uint32_t)s->loop_end + 1 : s->total;
    if (given) psp_write32(given, 0);
    if (s->at >= stop) {
        if (ended) psp_write32(ended, 1);
        psp_ret(ERR_ALL_DECODED);
        return;
    }
    const int64_t n = frame_of(s, s->at);
    if (n != s->pcm_frame) {
        if (!frame_ready(s, n)) {
            if (left) psp_write32(left, 0);
            psp_ret(frame_at(s, n) >= s->file_size ? ERR_ALL_DECODED : ERR_NO_DATA);
            return;
        }
        if (n != s->next_frame) {
            avcodec_flush_buffers(s->av);
            if (n > 0 && frame_ready(s, n - 1)) decode_frame(s, n - 1);
        }
        decode_frame(s, n);
        s->next_frame = n + 1;
    }
    const uint32_t skip = (s->at + s->delay) % s->frame_samples;
    uint32_t count = s->frame_samples - skip;
    if (count > stop - s->at) count = stop - s->at;
    psp_mem_write_block(out, s->pcm + skip * 2, count * 4);
    s->at += count;
    int done = 0;
    if (s->at >= stop) {
        if (looping) {
            s->at = (uint32_t)s->loop_start;
            if (s->loops > 0) s->loops--;
        } else {
            done = 1;
        }
    }
    state_music_at((int)(s - g_song), s->at / RATE);
    if (given) psp_write32(given, count);
    if (ended) psp_write32(ended, (uint32_t)done);
    if (left) psp_write32(left, remaining_frames(s));
    psp_ret(0);
}

/* (id, frames out) */
static void hle_GetRemainFrame(void) {
    song *s = song_arg();
    if (!s) return;
    psp_write32(psp_arg(1), remaining_frames(s));
    psp_ret(0);
}

/* ---- streaming ----------------------------------------------------------- */

/* (id, address to write to, bytes there is room for, offset in the file) */
static void hle_GetStreamDataInfo(void) {
    song *s = song_arg();
    if (!s) return;
    uint32_t size;
    const uint32_t gap = next_gap(s, play_offset(s, s->at), &size);
    psp_write32(psp_arg(1), s->buffer);
    psp_write32(psp_arg(2), size);
    psp_write32(psp_arg(3), size ? gap : 0);
    psp_ret(0);
}

/* (id, bytes) */
static void hle_AddStreamData(void) {
    song *s = song_arg();
    if (!s) return;
    uint32_t size;
    const uint32_t gap = next_gap(s, play_offset(s, s->at), &size);
    if (psp_arg(1) > size) { psp_ret(ERR_ADD_TOO_MUCH); return; }
    arrive(s, gap, psp_arg(1));
    psp_ret(0);
}

/* (id, sample, info): for each of two buffers, where to write, how much fits, the least that will
 * do and the offset in the file. */
static void hle_GetBufferInfoForResetting(void) {
    song *s = song_arg();
    if (!s) return;
    const uint32_t sample = psp_arg(1), info = psp_arg(2);
    if (sample > s->total) { psp_ret(ERR_BAD_SAMPLE); return; }
    const uint32_t from = play_offset(s, sample);
    uint32_t size;
    const uint32_t gap = next_gap(s, from, &size);
    const uint32_t ready = seek_state(s, from, 0) - from;
    const uint32_t least = !size || ready >= s->frame_bytes * 3 ? 0
                         : size < s->frame_bytes * 3 ? size : s->frame_bytes * 3;
    const uint32_t v[8] = { s->buffer, size, least, size ? gap : 0, s->buffer, 0, 0, 0 };
    for (uint32_t i = 0; i < 8; i++) psp_write32(info + i * 4, v[i]);
    psp_ret(0);
}

/* (id, sample, bytes written to the first buffer, and to the second) */
static void hle_ResetPlayPosition(void) {
    song *s = song_arg();
    if (!s) return;
    const uint32_t sample = psp_arg(1), wrote = psp_arg(2);
    if (sample > s->total) { psp_ret(ERR_BAD_SAMPLE); return; }
    uint32_t size;
    const uint32_t gap = next_gap(s, play_offset(s, sample), &size);
    if ((int32_t)wrote > 0) {
        if (wrote > size) { psp_ret(ERR_ADD_TOO_MUCH); return; }
        arrive(s, gap, wrote);
    }
    s->at = sample;
    s->next_frame = s->pcm_frame = -1;
    psp_ret(0);
}

/* The second buffer holds what follows a loop that ends early; the copy here makes it unneeded. */
static void hle_GetSecondBufferInfo(void) {
    if (!song_arg()) return;
    psp_write32(psp_arg(1), 0);
    psp_write32(psp_arg(2), 0);
    psp_ret(ERR_NO_2ND_BUF);
}
static void hle_SetSecondBuffer(void) { if (song_arg()) psp_ret(0); }

/* ---- facts --------------------------------------------------------------- */

static void hle_SetLoopNum(void) {
    song *s = song_arg();
    if (!s) return;
    s->loops = (int32_t)psp_arg(1);
    psp_ret(0);
}

/* (id, last sample, loop's first, loop's last) */
static void hle_GetSoundSample(void) {
    song *s = song_arg();
    if (!s) return;
    psp_write32(psp_arg(1), s->total - 1);
    psp_write32(psp_arg(2), (uint32_t)s->loop_start);
    psp_write32(psp_arg(3), (uint32_t)s->loop_end);
    psp_ret(0);
}

static void hle_GetInternalErrorInfo(void) {
    if (!song_arg()) return;
    psp_write32(psp_arg(1), 0);
    psp_ret(0);
}

void atrac_register(void) {
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID", hle_SetDataAndGetID);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID", hle_ReleaseID);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData", hle_DecodeData);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame", hle_GetRemainFrame);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo", hle_GetStreamDataInfo);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData", hle_AddStreamData);
    psp_hle_register(0x2DD3E298, "sceAtrac3plus", "sceAtracGetBufferInfoForResetting", hle_GetBufferInfoForResetting);
    psp_hle_register(0x644E5607, "sceAtrac3plus", "sceAtracResetPlayPosition", hle_ResetPlayPosition);
    psp_hle_register(0x83E85EA0, "sceAtrac3plus", "sceAtracGetSecondBufferInfo", hle_GetSecondBufferInfo);
    psp_hle_register(0x83BF7AFD, "sceAtrac3plus", "sceAtracSetSecondBuffer", hle_SetSecondBuffer);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum", hle_SetLoopNum);
    psp_hle_register(0xA2BBA8BE, "sceAtrac3plus", "sceAtracGetSoundSample", hle_GetSoundSample);
    psp_hle_register(0xE88F759B, "sceAtrac3plus", "sceAtracGetInternalErrorInfo", hle_GetInternalErrorInfo);
}
