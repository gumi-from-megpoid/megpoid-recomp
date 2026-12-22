#include "audio_file.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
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

int16_t *audio_file_read(const char *path, double start, double seconds, int64_t *samples) {
    source s = { 0 };
    const int64_t want = (int64_t)(seconds * RATE);
    int64_t skip = (int64_t)(start * RATE), have = 0;
    int16_t *out = want > 0 ? calloc((size_t)want, 4) : NULL, *part = NULL;
    int part_room = 0;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    SwrContext *swr = NULL;
    AVChannelLayout stereo;
    av_channel_layout_default(&stereo, 2);
    int ok = out && packet && frame && open_source(&s, path) >= 0 &&
             swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &s.av->ch_layout, s.av->sample_fmt, s.av->sample_rate, 0, NULL) >= 0 && swr_init(swr) >= 0;
    for (int ended = 0; ok && !ended && have < want; ) {
        const int got = av_read_frame(s.in, packet);
        if (got < 0) { ended = 1; avcodec_send_packet(s.av, NULL); }
        else if (packet->stream_index == s.stream) avcodec_send_packet(s.av, packet);
        av_packet_unref(packet);
        while (have < want && avcodec_receive_frame(s.av, frame) >= 0) {
            const int room = swr_get_out_samples(swr, frame->nb_samples);
            if (room > part_room) { free(part); part = malloc((size_t)(part_room = room) * 4); }
            uint8_t *to = (uint8_t *)part;
            const int n = part ? swr_convert(swr, &to, room, (const uint8_t **)frame->extended_data, frame->nb_samples) : 0;
            av_frame_unref(frame);
            if (n <= 0) continue;
            const int64_t from = skip < n ? skip : n;
            skip -= from;
            const int64_t take = n - from < want - have ? n - from : want - have;
            memcpy(out + have * 2, part + from * 2, (size_t)take * 4);
            have += take;
        }
    }
    free(part);
    swr_free(&swr);
    av_frame_free(&frame);
    av_packet_free(&packet);
    close_source(&s);
    if (!ok || !have) { free(out); return NULL; }
    *samples = have;
    return out;
}
