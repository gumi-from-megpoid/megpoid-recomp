/* Makes the disc's sound and movie what a console can play (console/rt/atrac.c and movie.c say how):
 *   convert <the disc's USRDIR> <folder for STATIC.ZIP and STATIC.IDX>
 * A computer's program; with pictures.c it is the one kit/consoles.py uses (console/tools/files.c). */
#include "../../src/host/archive.h"
#include "../../src/port/port.h"
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#define SAMPLES 2048
#define TAG 0x4D47
#define REELS 6
#define SHARE 60          /* the work of a block of sound, where a picture of the movie is 1000 */
#define PART 500          /* pictures of the movie to each of the six encoders; it has 2,993 */

typedef struct { uint8_t *d; size_t n, room; } bytes;
static void add(bytes *b, const void *p, size_t n) {
    if (b->n + n > b->room) { b->room = (b->n + n) * 2; if (!(b->d = realloc(b->d, b->room))) abort(); }
    memcpy(b->d + b->n, p, n);
    b->n += n;
}
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

/* ---- ADPCM: at each sample the best of what a few candidates come to after some more of them (an M-algorithm) */
static const int STEP[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int TURN[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
#define KEEP 8
typedef struct { int v, k, from, n; uint64_t cost; } path;
/* How far it is, as kit/make.py tells it: the movie is most of the work. */
static atomic_int g_done;
static int g_all;
static void done(int n) {
    const int was = atomic_fetch_add(&g_done, n), now = was + n;
    if (g_all && was * 200LL / g_all != now * 200LL / g_all) { printf("= %.3f\n", now >= g_all ? 1 : (double)now / g_all); fflush(stdout); }
}
static int clip(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

static void encode(const int16_t *in, uint8_t *head, uint8_t *body, int *index) {
    static _Thread_local path t[SAMPLES + 1][KEEP];
    int have = 0;
    for (int k = *index - 4; k <= *index + 4 && have < KEEP; k += 2) if (k >= 0 && k <= 88) t[0][have++] = (path){ in[0], k, 0, 0, 0 };
    int count[SAMPLES + 1] = { have };
    for (int i = 0; i < SAMPLES; i++) {
        path *o = t[i + 1];
        int m = 0;
        for (int j = 0; j < count[i]; j++) {
            const path *a = &t[i][j];
            const int d = in[i * 2] - a->v, step = STEP[a->k], q = abs(d) * 4 / step;
            for (int e = q - 1; e <= q + 1; e++) {
                const int n = e < 0 ? 0 : e > 7 ? 7 : e;
                if (n != e && e != q) continue;
                const int w = ((2 * n + 1) * step) >> 3, v = clip(a->v + (d < 0 ? -w : w)), k0 = a->k + TURN[n], k = k0 < 0 ? 0 : k0 > 88 ? 88 : k0;
                const int64_t err = in[i * 2] - v;
                path c = { v, k, j, n | (d < 0) << 3, a->cost + (uint64_t)(err * err) };
                int at = m, same = 0;
                for (int x = 0; x < m; x++) if (o[x].v == v && o[x].k == k) { same = 1; if (o[x].cost > c.cost) o[x] = c; }
                if (same) continue;
                if (m == KEEP) { at = 0; for (int x = 1; x < m; x++) if (o[x].cost > o[at].cost) at = x; if (o[at].cost <= c.cost) continue; }
                else m++;
                o[at] = c;
            }
        }
        count[i + 1] = m;
    }
    int best = 0;
    for (int j = 1; j < count[SAMPLES]; j++) if (t[SAMPLES][j].cost < t[SAMPLES][best].cost) best = j;
    *index = t[SAMPLES][best].k;
    memset(body, 0, SAMPLES / 2);
    for (int i = SAMPLES; i > 0; i--) { const path *p = &t[i][best]; body[(i - 1) / 2] |= (uint8_t)(p->n << ((i - 1) & 1) * 4); best = p->from; }
    head[0] = (uint8_t)in[0]; head[1] = (uint8_t)(in[0] >> 8); head[2] = (uint8_t)t[0][best].k; head[3] = 0;
}

typedef struct { AVCodecContext *c; AVPacket *p; AVFrame *f; int ch, index[2], fill; int16_t pcm[SAMPLES * 2]; } sound;
static int sound_open(sound *s, int id, int channels, int rate, int align, const uint8_t *extra, int extras) {
    memset(s, 0, sizeof *s);
    const AVCodec *k = avcodec_find_decoder(id);
    if (!k) return 0;
    s->c = avcodec_alloc_context3(k); s->p = av_packet_alloc(); s->f = av_frame_alloc();
    s->ch = channels;
    s->c->sample_rate = rate;
    s->c->block_align = align;
    av_channel_layout_default(&s->c->ch_layout, channels);
    if (extras) { s->c->extradata = av_mallocz((size_t)extras + AV_INPUT_BUFFER_PADDING_SIZE); memcpy(s->c->extradata, extra, (size_t)extras); s->c->extradata_size = extras; }
    return avcodec_open2(s->c, k, NULL) >= 0;
}
static void sound_close(sound *s) { avcodec_free_context(&s->c); av_packet_free(&s->p); av_frame_free(&s->f); }
static void sound_out(sound *s, bytes *out) {
    uint8_t f[2 * (4 + SAMPLES / 2)];
    for (int c = 0; c < s->ch; c++) encode(s->pcm + c, f + 4 * c, f + 4 * s->ch + c * (SAMPLES / 2), &s->index[c]);
    add(out, f, (size_t)s->ch * (4 + SAMPLES / 2));
    s->fill = 0;
}
/* A frame that cannot be decoded is silence, so that those after it stay in their places. */
static void sound_frame(sound *s, const uint8_t *d, int n, int samples, bytes *out) {
    uint8_t *copy = av_mallocz((size_t)n + AV_INPUT_BUFFER_PADDING_SIZE);
    memcpy(copy, d, (size_t)n);
    s->p->data = copy;
    s->p->size = n;
    const int ok = avcodec_send_packet(s->c, s->p) >= 0 && avcodec_receive_frame(s->c, s->f) >= 0;
    for (int i = 0; i < samples; i++) {
        for (int c = 0; c < s->ch; c++) s->pcm[s->fill * 2 + c] = ok && i < s->f->nb_samples && c < s->f->ch_layout.nb_channels ? (int16_t)clip((int)lrintf(((const float *)s->f->data[c])[i] * 32767.0f)) : 0;
        if (++s->fill == SAMPLES) { sound_out(s, out); done(SHARE); }
    }
    s->p->data = NULL;
    s->p->size = 0;
    av_free(copy);
}

static int song(const uint8_t *b, size_t size, bytes *out) {
    const uint8_t *fmt = NULL;
    uint32_t fmt_n = 0, at = 0, data = 0;
    if (size < 12 || memcmp(b, "RIFF", 4)) return 0;
    for (size_t p = 12; p + 8 <= size; ) {
        const uint32_t n = rd32(b + p + 4);
        if (!memcmp(b + p, "fmt ", 4)) { fmt = b + p + 8; fmt_n = n; }
        if (!memcmp(b + p, "data", 4)) { at = (uint32_t)p + 8; data = n; break; }
        p += 8 + n + (n & 1);
    }
    if (!fmt || !data) return 0;
    if (data > size - at) data = (uint32_t)size - at;
    const int tag = fmt[0] | fmt[1] << 8, ch = fmt[2], align = fmt[12] | fmt[13] << 8, plus = tag == 0xFFFE;
    if ((!plus && tag != 0x270) || ch < 1 || ch > 2 || !align) return 0;
    sound s;
    if (!sound_open(&s, plus ? AV_CODEC_ID_ATRAC3P : AV_CODEC_ID_ATRAC3, ch, (int)rd32(fmt + 4), align, fmt + 18, plus ? 0 : (int)fmt_n - 18)) return 0;
    add(out, b, at);
    for (uint32_t p = 0; p + (uint32_t)align <= data; p += (uint32_t)align) sound_frame(&s, b + at + p, align, plus ? 2048 : 1024, out);
    if (s.fill) { memset(s.pcm + s.fill * 2, 0, (size_t)(SAMPLES - s.fill) * 4); sound_out(&s, out); }
    sound_close(&s);
    uint8_t *f = out->d + (fmt - b);
    const uint32_t frame = (uint32_t)ch * (4 + SAMPLES / 2);
    f[0] = TAG & 0xFF; f[1] = TAG >> 8; f[12] = (uint8_t)frame; f[13] = (uint8_t)(frame >> 8);
    wr32(f + 8, rd32(f + 4) * frame / SAMPLES);
    wr32(out->d + at - 4, (uint32_t)out->n - at);
    wr32(out->d + 4, (uint32_t)out->n - 8);
    return 1;
}

/* ---- the movie: its sound is found as psprecomp's mpeg.c does */
static void movie_part(const uint8_t *b, size_t size, int stream, bytes *es) {
    for (size_t at = 0; at + 2048 <= size; at += 2048) {
        const uint8_t *p = b + at;
        if (rd32(p) != 0xBA010000u) continue;
        for (uint32_t i = 14 + (p[13] & 7); i + 6 <= 2048 && !p[i] && !p[i + 1] && p[i + 2] == 1; ) {
            const uint32_t end = i + 6 + ((uint32_t)p[i + 4] << 8 | p[i + 5]);
            if (end > 2048) break;
            if (p[i + 3] == stream) { const uint32_t head = stream == 0xBD ? 4 : 0, from = i + 9 + p[i + 8] + head; if (from < end && (!head || !p[from - 4])) add(es, p + from, end - from); }
            i = end;
        }
    }
}
static void unit(bytes *out, char kind, const uint8_t *d, uint32_t n) { uint8_t h[8] = { (uint8_t)kind }; wr32(h + 4, n); add(out, h, 8); add(out, d, n); }
/* The encoder keeps one processor busy for minutes, so parts of the movie are made side by side. Each goes through all of
 * the movie, which is little work beside its own part. */
typedef struct { const bytes *es; int part, ok; bytes out; } reel;
static int picture_to(reel *r, AVCodecContext *enc, struct SwsContext *sws, AVFrame *in, AVFrame *rgb, AVPacket *p) {
    if (av_frame_make_writable(rgb) < 0 || sws_scale_frame(sws, rgb, in) < 0) return 0;
    rgb->pts++;
    done(1000);
    rgb->quality = enc->global_quality;
    if (avcodec_send_frame(enc, rgb) < 0) return 0;
    while (avcodec_receive_packet(enc, p) >= 0) { add(&r->out, p->data, (size_t)p->size); av_packet_unref(p); }
    return 1;
}
static void *reel_make(void *arg) {
    reel *r = arg;
    const AVCodec *from = avcodec_find_decoder(AV_CODEC_ID_H264), *to = avcodec_find_encoder(AV_CODEC_ID_CINEPAK);
    AVCodecParserContext *parser = av_parser_init(AV_CODEC_ID_H264);
    AVCodecContext *dec = from ? avcodec_alloc_context3(from) : NULL, *enc = to ? avcodec_alloc_context3(to) : NULL;
    struct SwsContext *sws = sws_alloc_context();
    AVFrame *in = av_frame_alloc(), *rgb = av_frame_alloc();
    AVPacket *p = av_packet_alloc(), *made = av_packet_alloc();
    if (!parser || !dec || !enc || !sws || !in || !rgb || !p || !made) goto end;
    enc->width = 480; enc->height = 272;
    enc->pix_fmt = AV_PIX_FMT_RGB24;
    enc->time_base = (AVRational){ 1001, 30000 };
    enc->gop_size = 60;
    enc->flags |= AV_CODEC_FLAG_QSCALE;
    enc->global_quality = 8 * FF_QP2LAMBDA;
    av_opt_set_int(enc->priv_data, "max_strips", 2, 0);
    av_opt_set_int(enc->priv_data, "min_strips", 2, 0);
    sws->flags = SWS_ACCURATE_RND;
    rgb->format = AV_PIX_FMT_RGB24; rgb->width = 480; rgb->height = 272; rgb->pts = -1;
    dec->thread_count = 1;
    if (avcodec_open2(dec, from, NULL) < 0 || avcodec_open2(enc, to, NULL) < 0 || av_frame_get_buffer(rgb, 0) < 0) goto end;
    int at = 0;
    const uint8_t *d = r->es->d;
    for (size_t left = r->es->n, over = 0; !over && at < (r->part + 1) * PART; ) {
        uint8_t *q = NULL;
        int n = 0;
        const int took = av_parser_parse2(parser, dec, &q, &n, left ? d : NULL, left > 1 << 20 ? 1 << 20 : (int)left, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        d += took;
        left -= (size_t)took;
        if (!n && left) continue;
        over = !n;                          /* what the decoder still holds comes now */
        p->data = n ? q : NULL;
        p->size = n;
        avcodec_send_packet(dec, n ? p : NULL);
        while (avcodec_receive_frame(dec, in) >= 0) {
            if (at >= r->part * PART && at < (r->part + 1) * PART && !picture_to(r, enc, sws, in, rgb, made)) goto end;
            at++;
        }
    }
    if (r->part == REELS - 1 && at > REELS * PART) fprintf(stderr, "convert: the movie is longer than expected\n");
    r->ok = 1;
end:
    if (p) { p->data = NULL; p->size = 0; }
    av_packet_free(&p); av_packet_free(&made); av_frame_free(&in); av_frame_free(&rgb);
    sws_free_context(&sws); avcodec_free_context(&dec); avcodec_free_context(&enc); av_parser_close(parser);
    return NULL;
}
static int pictures_of(const uint8_t *b, size_t size, bytes *v) {
    bytes es = { 0 };
    movie_part(b, size, 0xE0, &es);
    add(&es, (const uint8_t[AV_INPUT_BUFFER_PADDING_SIZE]){ 0 }, AV_INPUT_BUFFER_PADDING_SIZE);
    es.n -= AV_INPUT_BUFFER_PADDING_SIZE;
    reel r[REELS] = { 0 };
    pthread_t th[REELS];
    int ok = 1;
    for (int i = 0; i < REELS; i++) { r[i].es = &es; r[i].part = i; pthread_create(&th[i], NULL, reel_make, &r[i]); }
    for (int i = 0; i < REELS; i++) { pthread_join(th[i], NULL); ok &= r[i].ok; if (r[i].out.n) add(v, r[i].out.d, r[i].out.n); free(r[i].out.d); }
    free(es.d);
    return ok;
}

static int movie(const uint8_t *b, size_t size, bytes *out) {
    bytes v = { 0 }, es = { 0 }, pcm = { 0 };
    if (!pictures_of(b, size, &v)) return 0;
    movie_part(b, size, 0xBD, &es);
    sound s;
    int open = 0;
    for (size_t i = 0; i + 8 < es.n; ) {
        if (es.d[i] != 0x0F || es.d[i + 1] != 0xD0) { i++; continue; }
        const int k = (((es.d[i + 2] & 3) << 8) | es.d[i + 3]) * 8 + 8;
        if (i + 8 + (size_t)k > es.n) break;
        if (!open && !(open = sound_open(&s, AV_CODEC_ID_ATRAC3P, 2, 44100, k, NULL, 0))) return 0;
        sound_frame(&s, es.d + i + 8, k, 2048, &pcm);
        i += 8 + (size_t)k;
    }
    if (open) sound_close(&s);
    add(out, b, 2048);
    size_t a = 0, pictures = 0;
    for (size_t i = 0; i + 10 <= v.n; pictures++) {
        const uint32_t k = (uint32_t)v.d[i + 1] << 16 | (uint32_t)v.d[i + 2] << 8 | v.d[i + 3];
        if (k < 10 || i + k > v.n || k > 0x8000) return 0;       /* the last: UNIT_MOST in console/rt/movie.c */
        /* a quarter of a second of sound goes ahead of its pictures */
        while (a + 2056 <= pcm.n && (double)a / 2056 * 2048 / 44100 <= (double)pictures * 1001 / 30000 + 0.25) { unit(out, 'A', pcm.d + a, 2056); a += 2056; }
        unit(out, 'V', v.d + i, k);
        i += k;
    }
    while (a + 2056 <= pcm.n) { unit(out, 'A', pcm.d + a, 2056); a += 2056; }
    static const uint8_t none[2048];
    add(out, none, 2048 - out->n % 2048);
    out->d[8] = 0; out->d[9] = 0; out->d[10] = 8; out->d[11] = 0;
    const uint32_t rest = (uint32_t)out->n - 2048;
    for (int k = 0; k < 4; k++) out->d[12 + k] = (uint8_t)(rest >> (24 - 8 * k));
    printf("the movie: %zu pictures, %zu blocks of sound, %zu bytes\n", pictures, pcm.n / 2056, out->n);
    free(v.d); free(es.d); free(pcm.d);
    return pictures > 0;
}

/* ---- all of it */
typedef struct { char name[256]; uint8_t *in; size_t n; bytes out; int ok; } item;
static item g[512];
static int g_n, g_next;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int ends(const char *s, const char *e) { const size_t a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }
static void *work(void *x) {
    (void)x;
    for (;;) {
        pthread_mutex_lock(&g_lock);
        const int i = g_next++;
        pthread_mutex_unlock(&g_lock);
        if (i >= g_n) return NULL;
        item *t = &g[i];
        if (ends(t->name, ".AT3")) t->ok = song(t->in, t->n, &t->out);
        else if (ends(t->name, ".PMF")) t->ok = movie(t->in, t->n, &t->out);
        else { add(&t->out, t->in, t->n); t->ok = 1; }
        if (!t->ok) fprintf(stderr, "convert: %s could not be converted\n", t->name);
    }
}

int convert_main(int argc, char **argv) {
    char path[1200];
    if (argc != 3) { fprintf(stderr, "convert <USRDIR> <out>\n"); return 2; }
    mkdir(argv[2], 0755);
    archive *a = archive_open(argv[1], "STATIC");
    snprintf(path, sizeof path, "%s/STATIC.ZIP", argv[1]);
    FILE *f = fopen(path, "rb");
    if (!a || !f) { fprintf(stderr, "convert: no STATIC.ZIP and .IDX in %s\n", argv[1]); return 1; }
    uint8_t h[30];
    while (fread(h, 1, 30, f) == 30 && !memcmp(h, "PK\3\4", 4) && g_n < 512) {
        item *t = &g[g_n];
        const uint32_t n = h[26] | (uint32_t)h[27] << 8;
        if (n > 255 || fread(t->name, 1, n, f) != n) return 1;
        fseeko(f, (h[28] | h[29] << 8) + (off_t)rd32(h + 18), SEEK_CUR);
        if ((t->in = archive_get(a, t->name, &t->n))) g_n++;
        else fprintf(stderr, "convert: %s is not in the index\n", t->name);
    }
    fclose(f);
    archive_close(a);
    for (int i = 0; i < g_n; i++) if (ends(g[i].name, ".AT3")) g_all += (int)(g[i].n / 750 * SHARE);        /* as many blocks, about */
    g_all += 3000 * 1000 + 2156 * SHARE;
    pthread_t th[6];
    for (int i = 0; i < 6; i++) pthread_create(&th[i], NULL, work, NULL);
    for (int i = 0; i < 6; i++) pthread_join(th[i], NULL);

    /* a new pair: the index with nothing behind it, to which every file is added */
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/new", argv[2]);
    mkdir(dir, 0755);
    static const char *const EMPTY[] = { "STATIC.IDX", "STATIC.ZIP" };
    for (int i = 0; i < 2; i++) {
        size_t n = 0;
        snprintf(path, sizeof path, "%s/%s", argv[1], EMPTY[i]);
        uint8_t *d = i ? NULL : (uint8_t *)read_file(path, &n);
        snprintf(path, sizeof path, "%s/%s", dir, EMPTY[i]);
        if ((!i && !d) || !(f = fopen(path, "wb"))) return 1;
        const int short_of = fwrite(d ? d : (const uint8_t *)"", 1, n, f) != n;
        if (fclose(f) || short_of) return 1;
        free(d);
    }
    if (!(a = archive_open(dir, "STATIC"))) return 1;
    int bad = 0;
    for (int i = 0; i < g_n; i++) bad |= !g[i].ok || !archive_put(a, g[i].name, g[i].out.d, g[i].out.n);
    bad |= archive_save(a, argv[2]);
    /* the movie is on the disc as a file too, and there the game plays it from */
    snprintf(path, sizeof path, "%s/OPENING.PMF", argv[2]);
    f = NULL;
    for (int i = 0; i < g_n && !f; i++) if (ends(g[i].name, "OPENING.PMF") && (f = fopen(path, "wb"))) { bad |= fwrite(g[i].out.d, 1, g[i].out.n, f) != g[i].out.n; bad |= fclose(f); }
    if (!f) { fprintf(stderr, "convert: no OPENING.PMF\n"); bad = 1; }
    archive_close(a);
    snprintf(path, sizeof path, "%s/STATIC.IDX", dir); unlink(path);
    snprintf(path, sizeof path, "%s/STATIC.ZIP", dir); unlink(path);
    rmdir(dir);
    printf("%d files%s\n", g_n, bad ? ", not all good" : "");
    return bad;
}
