/* See port.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "port.h"
#include "sjis_table.h"

#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#endif
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <copyfile.h>
#include <mach-o/dyld.h>
#include <pthread/qos.h>
#include <sys/clonefile.h>
#endif
#ifdef __linux__
#include <sys/random.h>
#include <sys/resource.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

/* ---- strings ------------------------------------------------------------------- */

typedef struct made { struct made *before; char s[]; } made;
static _Thread_local made *g_made;

void *pool_in(void) { return g_made; }

void pool_out(void *pool) {
    while (g_made && g_made != pool) { made *m = g_made; g_made = m->before; free(m); }
}

static char *room(size_t bytes) {
    made *m = malloc(sizeof *m + bytes + 1);
    if (!m) abort();
    m->before = g_made;
    g_made = m;
    m->s[bytes] = 0;
    return m->s;
}

char *str(const char *format, ...) {
    va_list a, b;
    va_start(a, format);
    va_copy(b, a);
    const int n = vsnprintf(NULL, 0, format, a);
    char *s = room(n > 0 ? (size_t)n : 0);
    if (n > 0) vsnprintf(s, (size_t)n + 1, format, b);
    va_end(a);
    va_end(b);
    return s;
}

char *str_part(const char *s, size_t bytes) { char *o = room(bytes); memcpy(o, s, bytes); return o; }

char *str_trim(const char *s) {
    for (;; s++) {
        if (!strncmp(s, "\xE3\x80\x80", 3)) s += 2;             /* the wide space */
        else if (!*s || !strchr(" \t\r\n\v\f", *s)) break;
    }
    size_t n = strlen(s);
    for (;;) {
        if (n && strchr(" \t\r\n\v\f", s[n - 1])) n--;
        else if (n >= 3 && !memcmp(s + n - 3, "\xE3\x80\x80", 3)) n -= 3;
        else break;
    }
    return str_part(s, n);
}

char *str_lower(const char *s) {
    char *o = str_part(s, strlen(s));
    for (char *p = o; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    return o;
}

char *str_cut(const char **s, const char *ends) {
    if (!*s) return NULL;
    const size_t n = strcspn(*s, ends);
    char *o = str_part(*s, n);
    *s = (*s)[n] ? *s + n + 1 : NULL;
    return o;
}

uint32_t str_letter(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    if (!*p) return 0;
    const int more = *p < 0x80 ? 0 : *p >= 0xF0 ? 3 : *p >= 0xE0 ? 2 : *p >= 0xC0 ? 1 : -1;
    uint32_t c = more == 0 ? *p : more == 1 ? *p & 31u : more == 2 ? *p & 15u : *p & 7u;
    int i = 1;
    for (; i <= more && (p[i] & 0xC0) == 0x80; i++) c = c << 6 | (p[i] & 63u);
    *s += i;
    return more < 0 || i <= more ? 0xFFFD : c;
}

int str_put(uint32_t c, char out[5]) {
    int n = 0;
    if (c < 0x80) out[n++] = (char)c;
    else if (c < 0x800) { out[n++] = (char)(0xC0 | c >> 6); out[n++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { out[n++] = (char)(0xE0 | c >> 12); out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    else { out[n++] = (char)(0xF0 | c >> 18); out[n++] = (char)(0x80 | (c >> 12 & 63)); out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    out[n] = 0;
    return n;
}

/* SJIS_ROWS: for each first byte from 0x81 on, the letters of second bytes 0x40 to 0xFC. */
uint32_t sjis_letter(int code) {
    if (code < 0x80) return (uint32_t)code;
    if (code >= 0xA1 && code <= 0xDF) return 0xFF61u + (uint32_t)(code - 0xA1);
    const int lead = code >> 8, trail = code & 255;
    if (lead < 0x81 || lead > 0xFC || trail < 0x40 || trail > 0xFC) return 0;
    return SJIS_ROWS[lead - 0x81][trail - 0x40];
}

static uint16_t *g_back;        /* by letter */
static pthread_once_t g_back_once = PTHREAD_ONCE_INIT;
static void turn_table(void) {
    uint16_t *t = calloc(0x10000, sizeof *t);
    if (!t) abort();
    for (int c = 0; c < 0x80; c++) t[c] = (uint16_t)c;
    for (int c = 0xA1; c <= 0xDF; c++) t[0xFF61 + c - 0xA1] = (uint16_t)c;
    for (int lead = 0xFC; lead >= 0x81; lead--) for (int trail = 0xFC; trail >= 0x40; trail--) {
        const uint16_t u = SJIS_ROWS[lead - 0x81][trail - 0x40];
        if (u) t[u] = (uint16_t)(lead << 8 | trail);
    }
    /* Of the codes of a letter that has several, the one that is written. */
    for (size_t i = 0; i < sizeof SJIS_WRITTEN / sizeof *SJIS_WRITTEN; i++) t[SJIS_WRITTEN[i][0]] = SJIS_WRITTEN[i][1];
    g_back = t;
}

int sjis_of(uint32_t c) {
    pthread_once(&g_back_once, turn_table);
    return !c ? 0 : c < 0x10000 && g_back[c] ? g_back[c] : -1;
}

char *str_from_sjis(const char *s, size_t bytes) {
    char *o = room(bytes * 3 + 1);
    size_t n = 0;
    for (size_t i = 0; i < bytes && s[i]; i++) {
        int c = (uint8_t)s[i];
        if (((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) && i + 1 < bytes) c = c << 8 | (uint8_t)s[++i];
        const uint32_t u = sjis_letter(c);
        char b[5];
        const int k = str_put(u ? u : 0xFFFD, b);
        memcpy(o + n, b, (size_t)k);
        n += (size_t)k;
    }
    o[n] = 0;
    return o;
}

char *str_to_sjis(const char *s) {
    char *o = room(strlen(s) * 2);
    size_t n = 0;
    for (uint32_t c; (c = str_letter(&s)); ) {
        const int code = sjis_of(c == 0x301C ? 0xFF5E : c == 0x2212 ? 0xFF0D : c);
        if (code > 255) o[n++] = (char)(code >> 8);
        o[n++] = code < 0 ? '?' : (char)code;
    }
    o[n] = 0;
    return o;
}

/* ---- time ------------------------------------------------------------------------ */

double now_seconds(void) {
    static double tick;
    if (!tick) tick = 1.0 / (double)SDL_GetPerformanceFrequency();
    return (double)SDL_GetPerformanceCounter() * tick;
}

void sleep_seconds(double s) { if (s > 0) SDL_DelayPrecise((Uint64)(s * 1e9)); }

/* ---- threads --------------------------------------------------------------------- */

struct tally { pthread_mutex_t lock; pthread_cond_t none; int left; };
typedef struct job { struct job *next; void (*run)(void *); void *arg; tally *of; } job;
struct crew { pthread_mutex_t lock; pthread_cond_t some; job *first, **last; char name[16]; };

int processors(void) { const int n = SDL_GetNumLogicalCPUCores(); return n > 0 ? n : 1; }

tally *tally_new(void) {
    tally *t = calloc(1, sizeof *t);
    if (!t) abort();
    pthread_mutex_init(&t->lock, NULL);
    pthread_cond_init(&t->none, NULL);
    return t;
}

static void *crew_main(void *arg) {
    crew *c = arg;
#ifdef __APPLE__
    pthread_setname_np(c->name);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
    for (;;) {
        pthread_mutex_lock(&c->lock);
        while (!c->first) pthread_cond_wait(&c->some, &c->lock);
        job *j = c->first;
        if (!(c->first = j->next)) c->last = &c->first;
        pthread_mutex_unlock(&c->lock);
        void *pool = pool_in();
        j->run(j->arg);
        pool_out(pool);
        if (j->of) {
            pthread_mutex_lock(&j->of->lock);
            if (!--j->of->left) pthread_cond_broadcast(&j->of->none);
            pthread_mutex_unlock(&j->of->lock);
        }
        free(j);
    }
    return NULL;
}

crew *crew_new(const char *name, int threads) {
    crew *c = calloc(1, sizeof *c);
    if (!c) abort();
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->some, NULL);
    c->last = &c->first;
    snprintf(c->name, sizeof c->name, "%s", name);
    if (!threads) threads = processors();
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 4u << 20);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    for (int i = 0, made_any = 0; i < threads; i++) {
        pthread_t t;
        if (pthread_create(&t, &a, crew_main, c) == 0) made_any = 1;
        else if (!made_any) abort();
    }
    pthread_attr_destroy(&a);
    return c;
}

void crew_do(crew *c, tally *t, void (*run)(void *), void *arg) {
    job *j = malloc(sizeof *j);
    if (!j) abort();
    *j = (job){ NULL, run, arg, t };
    if (t) { pthread_mutex_lock(&t->lock); t->left++; pthread_mutex_unlock(&t->lock); }
    pthread_mutex_lock(&c->lock);
    *c->last = j;
    c->last = &j->next;
    pthread_cond_signal(&c->some);
    pthread_mutex_unlock(&c->lock);
}

int tally_wait(tally *t, double seconds) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    if (seconds > 0) {
        const long long ns = until.tv_nsec + (long long)(seconds * 1e9);
        until.tv_sec += (time_t)(ns / 1000000000);
        until.tv_nsec = (long)(ns % 1000000000);
    }
    int late = 0;
    pthread_mutex_lock(&t->lock);
    while (t->left && !late) late = seconds < 0 ? pthread_cond_wait(&t->none, &t->lock) : seconds == 0 ? 1 : pthread_cond_timedwait(&t->none, &t->lock, &until);
    const int left = t->left;
    pthread_mutex_unlock(&t->lock);
    return left ? -1 : 0;
}

/* The one who asks does its part too, so that it is never waiting for threads that wait for it. */
typedef struct { void (*run)(void *, int); void *arg; int n; SDL_AtomicInt next, done, users; } shared;
static crew *g_shares;
static void make_shares(void) { g_shares = crew_new("share", 0); }

static void share_left(shared *s) { if (SDL_AddAtomicInt(&s->users, -1) == 1) free(s); }

static void share_run(void *arg) {
    shared *s = arg;
    for (int i; (i = SDL_AddAtomicInt(&s->next, 1)) < s->n; ) { s->run(s->arg, i); SDL_AddAtomicInt(&s->done, 1); }
    share_left(s);
}

void share_out(int n, void (*run)(void *, int), void *arg) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, make_shares);
    const int helpers = SDL_min(n, processors()) - 1;
    if (helpers < 1) { for (int i = 0; i < n; i++) run(arg, i); return; }
    shared *s = calloc(1, sizeof *s);
    if (!s) abort();
    s->run = run; s->arg = arg; s->n = n;
    SDL_SetAtomicInt(&s->users, helpers + 2);
    for (int i = 0; i < helpers; i++) crew_do(g_shares, NULL, share_run, s);
    share_run(s);
    for (int spins = 0; SDL_GetAtomicInt(&s->done) < n; spins++) if (spins < 100) SDL_CPUPauseInstruction(); else SDL_DelayNS(50000);
    share_left(s);
}

void thread_urgent(const char *name) {
#ifdef __APPLE__
    pthread_setname_np(name);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#else
    (void)name;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
#endif
}

/* Apple's systems let what sleeps wake up to 6 ms late, to save power, and a frame then misses its picture. Not so for
 * a thread that says what it needs: here up to 5 ms of every 16. */
void thread_punctual(void) {
#ifdef __APPLE__
    static _Thread_local int done;
    if (done) return;
    done = 1;
    mach_timebase_info_data_t base;
    mach_timebase_info(&base);
    const double ms = 1e6 * base.denom / base.numer;
    thread_time_constraint_policy_data_t p = { (uint32_t)(16.6 * ms), (uint32_t)(5 * ms), (uint32_t)(10 * ms), 1 };
    const mach_port_t me = mach_thread_self();
    thread_policy_set(me, THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    mach_port_deallocate(mach_task_self(), me);
#endif
}

/* ---- files ------------------------------------------------------------------------- */

int make_dir(const char *path) {
    char partial[2048];
    if (!path || !*path) return -1;
    snprintf(partial, sizeof partial, "%s", path);
    for (char *p = partial + 1; *p; p++) {
        if (*p != '/' && *p != '\\') continue;
        if (p[-1] == ':') continue;
        const char c = *p;
        *p = '\0';
#ifdef _WIN32
        mkdir(partial);
#else
        mkdir(partial, 0755);
#endif
        *p = c;
    }
#ifdef _WIN32
    return mkdir(partial);
#else
    return mkdir(partial, 0755);
#endif
}

int replace_file(const char *from, const char *to) {
#ifdef _WIN32
    if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
    DeleteFileA(to);
    return MoveFileA(from, to) ? 0 : -1;
#else
    return rename(from, to);
#endif
}

int copy_file(const char *from, const char *to) {
#ifdef __APPLE__
    unlink(to);
    if (clonefile(from, to, 0) == 0) return 0;
    return copyfile(from, to, NULL, COPYFILE_DATA);
#else
    static const size_t PART = 1 << 20;
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    char *part = malloc(PART);
    int bad = !in || !out || !part;
    for (size_t n; !bad && (n = fread(part, 1, PART, in)); ) bad = fwrite(part, 1, n, out) != n;
    if (in) { bad |= ferror(in); fclose(in); }
    if (out && fclose(out)) bad = 1;
    free(part);
    return bad ? -1 : 0;
#endif
}

int link_file(const char *from, const char *to) {
    char full[4096];
    if (full_path(from, full, sizeof full)) return -1;
#ifdef _WIN32
    /* A symbolic link needs rights that players do not have. */
    const DWORD is = GetFileAttributesA(full);
    if (is != INVALID_FILE_ATTRIBUTES && !(is & FILE_ATTRIBUTE_DIRECTORY) && CreateHardLinkA(to, full, NULL)) return 0;
    if (is != INVALID_FILE_ATTRIBUTES && is & FILE_ATTRIBUTE_DIRECTORY) {
        int bad = make_dir(to), count = 0;
        char **all = SDL_GlobDirectory(full, NULL, 0, &count);
        for (int i = 0; all && i < count; i++) {
            char a[8192], b[8192];
            SDL_PathInfo what;
            snprintf(a, sizeof a, "%s/%s", full, all[i]);
            snprintf(b, sizeof b, "%s/%s", to, all[i]);
            if (!SDL_GetPathInfo(a, &what)) bad = 1;
            else if (what.type == SDL_PATHTYPE_DIRECTORY) make_dir(b);
            else if (!CreateHardLinkA(b, a, NULL)) bad |= copy_file(a, b) != 0;
        }
        SDL_free(all);
        return bad ? -1 : 0;
    }
    return copy_file(full, to);
#else
    if (symlink(full, to) == 0) return 0;
    return copy_file(full, to);         /* Android's shared storage has no links */
#endif
}

int full_path(const char *path, char *out, size_t size) {
#ifdef _WIN32
    char *p = _fullpath(NULL, path, 0);
    if (p && GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) { free(p); p = NULL; }
    for (char *s = p; s && *s; s++) if (*s == '\\') *s = '/';
#else
    char *p = realpath(path, NULL);
#endif
    if (!p) return -1;
    const int n = snprintf(out, size, "%s", p);
    free(p);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

char *read_file(const char *path, size_t *bytes) {
    size_t n = 0;
    char *d = SDL_LoadFile(path, &n), *o = d ? malloc(n + 1) : NULL;
    if (o) { memcpy(o, d, n); o[n] = 0; if (bytes) *bytes = n; }
    SDL_free(d);
    return o;
}

const char *port_resources(void) {
    static char dir[2048];
    if (!*dir) {
#ifdef __ANDROID__      /* where Start.java unpacked them */
        const char *base = SDL_GetAndroidInternalStoragePath();
#else
        const char *base = SDL_GetBasePath();
#endif
        const char *set = SDL_getenv("MEGPOID_RESOURCES");
        snprintf(dir, sizeof dir, "%s", set ? set : base ? base : "./");
        for (char *s = dir; *s; s++) if (*s == '\\') *s = '/';
        size_t n = strlen(dir);
        if (n > 1 && dir[n - 1] == '/') dir[n - 1] = 0;
    }
    return dir;
}

const char *port_data_dir(void) {
    static char dir[2048];
    if (SDL_getenv("MEGPOID_HOME")) return SDL_getenv("MEGPOID_HOME");      /* for tests */
    if (!*dir) {
#ifdef __ANDROID__
        const char *p = SDL_GetAndroidExternalStoragePath();
        snprintf(dir, sizeof dir, "%s", p ? p : SDL_GetAndroidInternalStoragePath());
#else
#ifdef PORT_IOS                 /* the folder of the app that Files shows */
        const char *own = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
        char *p = own ? SDL_strdup(own) : NULL;
#else
        char *p = SDL_GetPrefPath(NULL, "Megpoid the Music#");
#endif
        snprintf(dir, sizeof dir, "%s", p ? p : "./data");
        SDL_free(p);
        for (char *s = dir; *s; s++) if (*s == '\\') *s = '/';
        const size_t n = strlen(dir);
        if (n > 1 && dir[n - 1] == '/') dir[n - 1] = 0;
#endif
    }
    return dir;
}

int port_program(char *out, size_t size) {
#if defined(_WIN32)
    wchar_t wide[1024];
    const DWORD n = GetModuleFileNameW(NULL, wide, 1024);
    return n > 0 && n < 1024 && WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)size, NULL, NULL) > 0;
#elif defined(__APPLE__)
    uint32_t n = (uint32_t)size;
    return _NSGetExecutablePath(out, &n) == 0;
#else
    const ssize_t n = readlink("/proc/self/exe", out, size - 1);
    if (n > 0) out[n] = 0;
    return n > 0;
#endif
}

void random_bytes(void *to, size_t n) {
#if defined(_WIN32)
    if (BCryptGenRandom(NULL, to, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) abort();
#elif defined(__APPLE__) || defined(__ANDROID__)
    arc4random_buf(to, n);
#else
    for (uint8_t *p = to; n; ) { const ssize_t k = getrandom(p, n, 0); if (k < 0) abort(); p += k; n -= (size_t)k; }
#endif
}

#ifdef _WIN32
char *strcasestr(const char *s, const char *what) {
    const size_t n = strlen(what);
    for (; *s; s++) if (!_strnicmp(s, what, n)) return (char *)s;
    return NULL;
}
int setenv(const char *name, const char *value, int over) { return !over && getenv(name) ? 0 : _putenv_s(name, value); }
struct tm *gmtime_r(const long long *t, struct tm *out) { return _gmtime64_s(out, t) ? NULL : out; }
void *memmem(const void *in, size_t n, const void *what, size_t k) {
    const char *p = in;
    for (; n >= k; p++, n--) if (!memcmp(p, what, k)) return (void *)p;
    return NULL;
}
int asprintf(char **out, const char *format, ...) {
    va_list a, b;
    va_start(a, format);
    va_copy(b, a);
    const int n = vsnprintf(NULL, 0, format, a);
    *out = n >= 0 ? malloc((size_t)n + 1) : NULL;
    const int k = *out ? vsnprintf(*out, (size_t)n + 1, format, b) : -1;
    va_end(a);
    va_end(b);
    return k;
}
struct tm *localtime_r(const long long *t, struct tm *out) { return _localtime64_s(out, t) ? NULL : out; }
#endif
