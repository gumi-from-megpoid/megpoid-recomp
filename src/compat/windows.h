/* Not Windows: the calls psprecomp's movie player (src/hle/mpeg.c) finds FFmpeg with, over
 * dlopen. "avcodec-62.dll" is asked for by its Windows name and version; the version that counts
 * is that of the headers it is compiled with, which come from the same place as the library. */
#ifndef MEGPOID_COMPAT_WINDOWS_H
#define MEGPOID_COMPAT_WINDOWS_H

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef void *HMODULE;
typedef void *FARPROC;

static inline HMODULE LoadLibraryA(const char *dll) {
    char path[1024];
#ifdef __APPLE__
    snprintf(path, sizeof path, "%s/lib%.*s.dylib", MEGPOID_FFMPEG_LIB_DIR, (int)strcspn(dll, "-"), dll);
#else
    snprintf(path, sizeof path, "%s/lib%.*s.so", MEGPOID_FFMPEG_LIB_DIR, (int)strcspn(dll, "-"), dll);
#endif
    HMODULE h = dlopen(path, RTLD_NOW);
    if (!h) fprintf(stderr, "ffmpeg: %s\n", dlerror());
    return h;
}
static inline HMODULE GetModuleHandleA(const char *dll) { return LoadLibraryA(dll); }
static inline FARPROC GetProcAddress(HMODULE h, const char *name) { return dlsym(h, name); }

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
