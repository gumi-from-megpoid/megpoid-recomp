/* The files of a disc image (ISO 9660), read by a stream of SDL's. */
#include "setup.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR 2048u
#define NOT_AN_IMAGE "This file is not a PSP disc image (ISO).\nこのファイルはPSPのディスクイメージ（ISO）ではありません。"
#define BROKEN "The disc image is damaged or incomplete.\nディスクイメージが壊れているか、不完全です。"
#define NO_ROOM "The files cannot be written. Is there enough free space?\nファイルを書き込めません。空き容量を確認してください。"

typedef struct { char path[256]; uint32_t at, bytes; } entry;
typedef struct { SDL_IOStream *f; int64_t size; entry *all; int count, room; uint64_t total; } image;

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int read_at(image *m, uint64_t at, void *to, size_t n) {
    return SDL_SeekIO(m->f, (Sint64)at, SDL_IO_SEEK_SET) == (Sint64)at && SDL_ReadIO(m->f, to, n) == n ? 0 : -1;
}

/* What the game itself reads, and no more: the system's update and the copy for the memory stick are half the disc. */
static int wanted(const char *path) {
    return !strcmp(path, "UMD_DATA.BIN") || !strcmp(path, "PSP_GAME/PARAM.SFO") || !strcmp(path, "PSP_GAME/ICON0.PNG")
        || !strcmp(path, "PSP_GAME/SYSDIR/EBOOT.BIN") || !strncmp(path, "PSP_GAME/USRDIR/", 16);
}

static const char *walk(image *m, const char *in, uint32_t at, uint32_t bytes, int deep) {
    if (deep > 8 || bytes > 1u << 20) return BROKEN;
    uint8_t *d = malloc(bytes ? bytes : 1);
    const char *bad = !d || read_at(m, (uint64_t)at * SECTOR, d, bytes) ? BROKEN : NULL;
    for (uint32_t i = 0; !bad && i + 33 < bytes; ) {
        const uint32_t n = d[i];
        if (!n) { i = (i / SECTOR + 1) * SECTOR; continue; }        /* no entry goes over the end of a sector */
        const uint32_t len = d[i + 32];
        if (n < 34 || i + n > bytes || 33 + len > n) { bad = BROKEN; break; }
        const uint8_t *e = d + i;
        i += n;
        if (len == 1 && e[33] < 2) continue;                        /* the folder itself, and the one above */
        entry x = { .at = rd32(e + 2), .bytes = rd32(e + 10) };
        char name[224];
        snprintf(name, sizeof name, "%.*s", (int)SDL_min(len, 220), (const char *)e + 33);
        name[strcspn(name, ";")] = 0;
        if (!*name || strpbrk(name, "/\\:") || !strcmp(name, "..") || snprintf(x.path, sizeof x.path, "%s%s", in, name) >= (int)sizeof x.path - 1) { bad = BROKEN; break; }
        if (e[25] & 2) {
            strcat(x.path, "/");
            bad = walk(m, x.path, x.at, x.bytes, deep + 1);
        } else if (wanted(x.path)) {
            if (m->count == m->room) {
                entry *more = realloc(m->all, (size_t)(m->room = m->room ? m->room * 2 : 256) * sizeof *more);
                if (!more) { bad = NO_ROOM; break; }
                m->all = more;
            }
            m->all[m->count++] = x;
            m->total += x.bytes;
        }
    }
    free(d);
    return bad;
}

static int make_folders(const char *to, const char *path) {
    char all[4096];
    const int n = snprintf(all, sizeof all, "%s/%s", to, path);
    if (n < 0 || n >= (int)sizeof all) return -1;
    for (char *s = all + strlen(to) + 1; (s = strchr(s, '/')); *s++ = '/') { *s = 0; make_dir(all); }
    return 0;
}

const char *iso_extract(const char *from, const char *to, setup_step step, void *arg) {
    enum { PART = 1 << 20 };
    image m = { .f = SDL_IOFromFile(from, "rb") };
    uint8_t head[SECTOR], *part = malloc(PART);
    const char *bad = !m.f || !part ? "The file cannot be opened.\nファイルを開けません。" : NULL;
    if (!bad && (read_at(&m, 16 * SECTOR, head, sizeof head) || head[0] != 1 || memcmp(head + 1, "CD001", 5))) bad = NOT_AN_IMAGE;
    if (!bad) bad = walk(&m, "", rd32(head + 156 + 2), rd32(head + 156 + 10), 0);
    int program = 0, disc = 0;
    for (int i = 0; !bad && i < m.count; i++) {
        program |= !strcmp(m.all[i].path, "PSP_GAME/SYSDIR/EBOOT.BIN");
        if (!strcmp(m.all[i].path, "UMD_DATA.BIN")) disc = !read_at(&m, (uint64_t)m.all[i].at * SECTOR, part, 10) && !memcmp(part, "ULJM-06226", 10);
    }
    if (!bad && !program) bad = NOT_AN_IMAGE;
    if (!bad && !disc) bad = "This is another game. The disc needed is Megpoid the Music# (ULJM-06226).\n別のゲームです。「メグッポイド・ザ・ミュージック♯」（ULJM-06226）のディスクが必要です。";
    uint64_t done = 0;
    for (int i = 0; !bad && i < m.count; i++) {
        const entry *e = &m.all[i];
        char out[4096];
        FILE *f = make_folders(to, e->path) || snprintf(out, sizeof out, "%s/%s", to, e->path) >= (int)sizeof out ? NULL : fopen(out, "wb");
        if (!f) { bad = NO_ROOM; break; }
        for (uint32_t at = 0; !bad && at < e->bytes; ) {
            const size_t n = SDL_min(e->bytes - at, PART);
            if (read_at(&m, (uint64_t)e->at * SECTOR + at, part, n)) bad = BROKEN;
            else if (fwrite(part, 1, n, f) != n) bad = NO_ROOM;
            at += (uint32_t)n;
            done += n;
            if (!bad && step && step((double)done / (double)m.total, arg)) bad = "Stopped.\n中止しました。";
        }
        if (fclose(f) && !bad) bad = NO_ROOM;
    }
    if (m.f) SDL_CloseIO(m.f);
    free(part);
    free(m.all);
    return bad;
}
