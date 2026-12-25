/* Not Windows, not even there: the calls psprecomp's movie player (src/hle/mpeg.c) finds FFmpeg with. FFmpeg is
 * linked into the program, so what is asked for by name is looked up in a list here. */
#ifndef MEGPOID_COMPAT_WINDOWS_H
#define MEGPOID_COMPAT_WINDOWS_H

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
#include <string.h>

typedef const char *HMODULE;
typedef void (*FARPROC)(void);

static inline HMODULE LoadLibraryA(const char *dll) { return dll; }
static inline HMODULE GetModuleHandleA(const char *dll) { return dll; }
static inline FARPROC GetProcAddress(HMODULE h, const char *name) {
#define MEGPOID_FF(f) { #f, (FARPROC)f },
    static const struct { const char *name; FARPROC f; } ALL[] = {
        MEGPOID_FF(av_channel_layout_default)
        MEGPOID_FF(av_find_best_stream)
        MEGPOID_FF(av_frame_alloc)
        MEGPOID_FF(av_frame_free)
        MEGPOID_FF(av_packet_alloc)
        MEGPOID_FF(av_packet_free)
        MEGPOID_FF(av_packet_unref)
        MEGPOID_FF(av_parser_close)
        MEGPOID_FF(av_parser_init)
        MEGPOID_FF(av_parser_parse2)
        MEGPOID_FF(av_read_frame)
        MEGPOID_FF(av_seek_frame)
        MEGPOID_FF(avcodec_alloc_context3)
        MEGPOID_FF(avcodec_find_decoder)
        MEGPOID_FF(avcodec_flush_buffers)
        MEGPOID_FF(avcodec_free_context)
        MEGPOID_FF(avcodec_open2)
        MEGPOID_FF(avcodec_parameters_to_context)
        MEGPOID_FF(avcodec_receive_frame)
        MEGPOID_FF(avcodec_send_packet)
        MEGPOID_FF(avformat_close_input)
        MEGPOID_FF(avformat_find_stream_info)
        MEGPOID_FF(avformat_open_input)
        MEGPOID_FF(swr_alloc_set_opts2)
        MEGPOID_FF(swr_convert)
        MEGPOID_FF(swr_free)
        MEGPOID_FF(swr_init)
    };
    (void)h;
    for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) if (!strcmp(ALL[i].name, name)) return ALL[i].f;
    return NULL;
}

/* A path from the system's own encoding to UTF-8 by way of UTF-16. Here it is UTF-8 already, so its
 * bytes are carried through as they are. */
#define CP_ACP 0
#define CP_UTF8 65001
static inline int MultiByteToWideChar(int page, int flags, const char *in, int n, wchar_t *out, int room) {
    (void)page; (void)flags; (void)n;
    for (int i = 0; i < room; i++) if (!(out[i] = (unsigned char)in[i])) return i + 1;
    return 0;
}
static inline int WideCharToMultiByte(int page, int flags, const wchar_t *in, int n, char *out, int room,
                                      const char *unknown, int *used) {
    (void)page; (void)flags; (void)n; (void)unknown; (void)used;
    for (int i = 0; i < room; i++) if (!(out[i] = (char)in[i])) return i + 1;
    return 0;
}

#endif
