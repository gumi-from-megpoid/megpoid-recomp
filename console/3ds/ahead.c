/* The game's files on the card, read ahead. A song's music comes in pieces while it plays, and each piece would keep the game
 * waiting for the card for up to 7 ms, which is a picture lost. So a thread reads the next one before it is asked for, and the
 * game only copies it. psprecomp's file functions are compiled with these in place of C's own (build.sh). */
#include "ahead.h"
#undef fopen
#undef fclose
#undef fread
#undef fseek
#undef ftell
#include <3ds.h>
#include <stdlib.h>
#include <string.h>

#define FILES 16
#define PIECES 3
#define PIECE (64u * 1024)
typedef struct {
    FILE *f;
    long pos, size, was;            /* where the game is; the file's size; where it left off */
    int streak;                     /* readings one after the other */
    struct { uint8_t *data; long from; uint32_t n; } piece[PIECES];
    LightLock lock, card;           /* of the pieces, held only for a moment; and of the file itself. The second is taken first */
} file;
static file g_file[FILES];
static LightEvent g_work;
static Thread g_thread;
static volatile int g_wanted = -1, g_leave;     /* the file whose next piece is to be read */

static file *of(FILE *f) { for (int i = 0; i < FILES; i++) if (g_file[i].f == f) return &g_file[i]; return NULL; }
static int piece_at(const file *x, long at) { for (int i = 0; i < PIECES; i++) if (x->piece[i].n && at >= x->piece[i].from && at < x->piece[i].from + (long)x->piece[i].n) return i; return -1; }

/* The first place from `at` on that is not there yet, if it is near enough to be wanted soon. */
static long missing(const file *x, long at) {
    const long end = at + (long)(PIECE * (PIECES - 1));
    for (long p = at / PIECE * PIECE; p < end && p < x->size; p += PIECE) if (piece_at(x, p) < 0) return p;
    return -1;
}
static void reader(void *none) {
    (void)none;
    for (;;) {
        LightEvent_Wait(&g_work);
        if (g_leave) return;
        const int k = g_wanted;
        if (k < 0) continue;
        file *x = &g_file[k];
        for (;;) {
            LightLock_Lock(&x->card);
            LightLock_Lock(&x->lock);
            const long at = x->f ? missing(x, x->pos) : -1;
            int into = -1;
            if (at >= 0) for (int i = 0; i < PIECES; i++) {         /* the one that is furthest behind, or was never used */
                const long gone = x->piece[i].n ? x->pos / PIECE * PIECE - x->piece[i].from : 0x7FFFFFFF;
                if (gone > 0 || gone < -(long)(PIECE * PIECES)) { into = i; break; }
            }
            if (into >= 0 && (x->piece[into].data || (x->piece[into].data = malloc(PIECE)))) {
                x->piece[into].n = 0;
                LightLock_Unlock(&x->lock);         /* nobody looks at a piece of no length */
                const uint32_t n = fseek(x->f, at, SEEK_SET) ? 0 : (uint32_t)fread(x->piece[into].data, 1, PIECE, x->f);
                LightLock_Lock(&x->lock);
                x->piece[into].from = at;
                x->piece[into].n = n;
                if (!n) into = -1;
            } else into = -1;
            LightLock_Unlock(&x->lock);
            LightLock_Unlock(&x->card);
            if (into < 0) break;
        }
    }
}

void ahead_start(void) {
    s32 priority = 0x30;
    for (int i = 0; i < FILES; i++) { LightLock_Init(&g_file[i].lock); LightLock_Init(&g_file[i].card); }
    LightEvent_Init(&g_work, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    g_thread = threadCreate(reader, NULL, 8 * 1024, priority - 1, -2, false);      /* it waits for the card nearly all of its time */
}
void ahead_stop(void) {
    if (!g_thread) return;
    g_leave = 1;
    LightEvent_Signal(&g_work);
    threadJoin(g_thread, 2000000000);
    threadFree(g_thread);
    g_thread = NULL;
}

FILE *ahead_open(const char *name, const char *mode) {
    FILE *f = fopen(name, mode);
    if (!f || !g_thread || mode[0] != 'r' || strchr(mode, '+')) return f;
    file *x = of(NULL);
    if (!x) return f;
    LightLock_Lock(&x->card);
    if (fseek(f, 0, SEEK_END) || (x->size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) rewind(f);
    else { x->pos = x->streak = 0; x->was = -1; x->f = f; }
    LightLock_Unlock(&x->card);
    return f;
}
int ahead_close(FILE *f) {
    file *x = of(f);
    if (x) {
        LightLock_Lock(&x->card);
        LightLock_Lock(&x->lock);
        x->f = NULL;
        for (int i = 0; i < PIECES; i++) { free(x->piece[i].data); x->piece[i].data = NULL; x->piece[i].n = 0; }
        LightLock_Unlock(&x->lock);
        LightLock_Unlock(&x->card);
    }
    return fclose(f);
}
static size_t there(file *x, void *to, size_t n) {          /* what of it has been read already */
    size_t done = 0;
    while (done < n) {
        const int k = piece_at(x, x->pos);
        if (k < 0) break;
        const size_t in = (size_t)(x->pos - x->piece[k].from), left = x->piece[k].n - in, take = n - done < left ? n - done : left;
        memcpy((char *)to + done, x->piece[k].data + in, take);
        done += take;
        x->pos += (long)take;
    }
    return done;
}
size_t ahead_read(void *to, size_t one, size_t count, FILE *f) {
    file *x = of(f);
    if (!x) return fread(to, one, count, f);
    size_t n = one * count, done = 0;
    if (x->pos >= x->size) return 0;
    if (n > (size_t)(x->size - x->pos)) n = (size_t)(x->size - x->pos);
    x->streak = x->pos == x->was ? x->streak + 1 : 0;
    LightLock_Lock(&x->lock);
    done += there(x, to, n);
    LightLock_Unlock(&x->lock);
    if (done < n) {                         /* from the card; the thread may just be bringing it */
        LightLock_Lock(&x->card);
        LightLock_Lock(&x->lock);
        done += there(x, (char *)to + done, n - done);
        LightLock_Unlock(&x->lock);
        if (done < n && !fseek(f, x->pos, SEEK_SET)) {
            const size_t got = fread((char *)to + done, 1, n - done, f);
            done += got;
            x->pos += (long)got;
        }
        LightLock_Unlock(&x->card);
    }
    x->was = x->pos;
    LightLock_Lock(&x->lock);
    const int more = x->streak >= 2 && n <= PIECE && missing(x, x->pos) >= 0;
    LightLock_Unlock(&x->lock);
    if (more) { g_wanted = (int)(x - g_file); LightEvent_Signal(&g_work); }
    return one ? done / one : 0;
}
int ahead_seek(FILE *f, long by, int from) {
    file *x = of(f);
    if (!x) return fseek(f, by, from);
    const long to = by + (from == SEEK_CUR ? x->pos : from == SEEK_END ? x->size : 0);
    if (to < 0) return -1;
    x->pos = to;
    return 0;
}
long ahead_tell(FILE *f) { file *x = of(f); return x ? x->pos : ftell(f); }
