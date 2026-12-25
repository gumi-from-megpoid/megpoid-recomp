#include "audio_file.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100

typedef struct { AVFormatContext *in; AVCodecContext *av; int stream; } source;

static int open_source(source *s, const char *path) {
    const AVCodec *codec = NULL;
    av_log_set_level(AV_LOG_ERROR);
    if (avformat_open_input(&s->in, path, NULL, NULL) < 0 || avformat_find_stream_info(s->in, NULL) < 0) return -1;
    s->stream = av_find_best_stream(s->in, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (s->stream < 0 || !(s->av = avcodec_alloc_context3(codec))) return -1;
    if (avcodec_parameters_to_context(s->av, s->in->streams[s->stream]->codecpar) < 0) return -1;
    return avcodec_open2(s->av, codec, NULL);
}
static void close_source(source *s) { avcodec_free_context(&s->av); avformat_close_input(&s->in); }

double audio_file_length(const char *path) {
    source s = { 0 };
    double seconds = 0;
    if (open_source(&s, path) >= 0 && s.in->duration > 0) seconds = (double)s.in->duration / AV_TIME_BASE;
    close_source(&s);
    return seconds;
}

struct audio_sound {
    int16_t *pcm;
    double start, seconds;
    _Atomic int64_t have;
    atomic_int ended, unwanted, holders;
    char path[1024];
};

static void let_go(audio_sound *s) {
    if (atomic_fetch_sub(&s->holders, 1) != 1) return;
    free(s->pcm);
    free(s);
}

static void read_into(audio_sound *to) {
    source s = { 0 };
    const int64_t want = (int64_t)(to->seconds * RATE);
    int64_t skip = (int64_t)(to->start * RATE), have = 0;
    int16_t *const out = to->pcm, *part = NULL;
    int part_room = 0;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    SwrContext *swr = NULL;
    AVChannelLayout stereo;
    av_channel_layout_default(&stereo, 2);
    int ok = packet && frame && open_source(&s, to->path) >= 0 &&
             swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &s.av->ch_layout, s.av->sample_fmt, s.av->sample_rate, 0, NULL) >= 0 && swr_init(swr) >= 0;
    for (int ended = 0; ok && !ended && have < want && !atomic_load(&to->unwanted); ) {
        const int got = av_read_frame(s.in, packet);
        if (got < 0) { ended = 1; avcodec_send_packet(s.av, NULL); }
        else if (packet->stream_index == s.stream) avcodec_send_packet(s.av, packet);
        av_packet_unref(packet);
        while (have < want && avcodec_receive_frame(s.av, frame) >= 0) {
            const int room = swr_get_out_samples(swr, frame->nb_samples);
            if (room > part_room) { free(part); part = malloc((size_t)(part_room = room) * 4); }
            uint8_t *into = (uint8_t *)part;
            const int n = part ? swr_convert(swr, &into, room, (const uint8_t **)frame->extended_data, frame->nb_samples) : 0;
            av_frame_unref(frame);
            if (n <= 0) continue;
            const int64_t from = skip < n ? skip : n;
            skip -= from;
            const int64_t take = n - from < want - have ? n - from : want - have;
            memcpy(out + have * 2, part + from * 2, (size_t)take * 4);
            have += take;
            atomic_store(&to->have, have);
        }
    }
    free(part);
    swr_free(&swr);
    av_frame_free(&frame);
    av_packet_free(&packet);
    close_source(&s);
    if ((!ok || !have) && !atomic_load(&to->unwanted)) fprintf(stderr, "audio: cannot read %s\n", to->path);
}

static void *read_main(void *arg) {
    audio_sound *s = arg;
    read_into(s);
    atomic_store(&s->ended, 1);
    let_go(s);
    return NULL;
}

audio_sound *audio_file_start(const char *path, double start, double seconds) {
    audio_sound *s = calloc(1, sizeof *s);
    const int64_t want = (int64_t)(seconds * RATE);
    if (!s || want <= 0 || !(s->pcm = calloc((size_t)want, 4))) { free(s); return NULL; }
    s->start = start;
    s->seconds = seconds;
    snprintf(s->path, sizeof s->path, "%s", path);
    atomic_store(&s->holders, 2);
    pthread_t thread;
    if (pthread_create(&thread, NULL, read_main, s)) read_main(s);
    else pthread_detach(thread);
    return s;
}

int audio_sound_ready(const audio_sound *s, int64_t upto) { return atomic_load(&s->ended) || atomic_load(&s->have) >= upto; }

void audio_sound_copy(const audio_sound *s, int64_t from, int64_t n, int16_t *to) {
    const int64_t have = atomic_load(&s->have), first = from < 0 ? -from : 0, last = have - from < n ? have - from : n;
    if (last > first) memcpy(to + first * 2, s->pcm + (from + first) * 2, (size_t)(last - first) * 4);
}

void audio_sound_close(audio_sound *s) {
    if (!s) return;
    atomic_store(&s->unwanted, 1);
    let_go(s);
}
