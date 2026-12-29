/* Linux: the libcurl that is there, whichever it is. Without one there is no online ranking, and the game runs. */
#include "http.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

/* Of curl/curl.h, whose numbers never change. */
enum { OPT_WRITEDATA = 10001, OPT_URL = 10002, OPT_WRITEFUNCTION = 20011, OPT_COPYPOSTFIELDS = 10165, OPT_USERAGENT = 10018, OPT_HTTPHEADER = 10023,
       OPT_CUSTOMREQUEST = 10036, OPT_FOLLOWLOCATION = 52, OPT_NOSIGNAL = 99, OPT_CONNECTTIMEOUT = 78, OPT_TIMEOUT = 13, INFO_RESPONSE_CODE = 0x200002, GLOBAL_ALL = 3 };

static struct {
    int there;
    int (*global)(long);
    void *(*init)(void);
    int (*setopt)(void *, int, ...);
    int (*perform)(void *);
    int (*getinfo)(void *, int, ...);
    void (*cleanup)(void *);
    void *(*append)(void *, const char *);
    void (*drop)(void *);
    const char *(*error)(int);
} g_curl;

static void look(void) {
    static const char *const NAME[] = { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so" };
    void *l = NULL;
    for (size_t i = 0; !l && i < sizeof NAME / sizeof *NAME; i++) l = dlopen(NAME[i], RTLD_NOW | RTLD_LOCAL);
    if (!l) { fprintf(stderr, "http: no libcurl here, so no online ranking\n"); return; }
#define GET(field, name) (*(void **)&g_curl.field = dlsym(l, name))
    g_curl.there = GET(global, "curl_global_init") && GET(init, "curl_easy_init") && GET(setopt, "curl_easy_setopt") && GET(perform, "curl_easy_perform")
        && GET(getinfo, "curl_easy_getinfo") && GET(cleanup, "curl_easy_cleanup") && GET(append, "curl_slist_append") && GET(drop, "curl_slist_free_all")
        && GET(error, "curl_easy_strerror") && g_curl.global(GLOBAL_ALL) == 0;
}

typedef struct { char *to; size_t n, size; } room;
static size_t take(char *d, size_t one, size_t n, void *arg) {
    room *r = arg;
    const size_t all = one * n, fits = r->size - 1 - r->n, k = all < fits ? all : fits;
    memcpy(r->to + r->n, d, k);
    r->to[r->n += k] = 0;
    return all;
}

int http_ask(const char *method, const char *url, const char *bearer, const char *body, char *answer, size_t size) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, look);
    *answer = 0;
    void *c = g_curl.there ? g_curl.init() : NULL, *heads = NULL;
    if (!c) return 0;
    room r = { answer, 0, size };
    long status = 0;
    char line[256];
    if (bearer) { snprintf(line, sizeof line, "Authorization: Bearer %s", bearer); heads = g_curl.append(heads, line); }
    if (body) heads = g_curl.append(heads, "Content-Type: text/plain; charset=utf-8");
    g_curl.setopt(c, OPT_URL, url);
    if (body) g_curl.setopt(c, OPT_COPYPOSTFIELDS, body);
    g_curl.setopt(c, OPT_CUSTOMREQUEST, method);
    g_curl.setopt(c, OPT_USERAGENT, "Megpoid-the-Music/updater");
    if (heads) g_curl.setopt(c, OPT_HTTPHEADER, heads);
    g_curl.setopt(c, OPT_NOSIGNAL, 1L);
    g_curl.setopt(c, OPT_CONNECTTIMEOUT, 15L);
    g_curl.setopt(c, OPT_TIMEOUT, 30L);
    g_curl.setopt(c, OPT_WRITEFUNCTION, take);
    g_curl.setopt(c, OPT_WRITEDATA, &r);
    const int bad = g_curl.perform(c);
    if (bad) fprintf(stderr, "http: %s\n", g_curl.error(bad)); else g_curl.getinfo(c, INFO_RESPONSE_CODE, &status);
    if (heads) g_curl.drop(heads);
    g_curl.cleanup(c);
    return (int)status;
}

typedef struct { FILE *f; uint64_t got; void (*progress)(uint64_t, uint64_t); } dl_state;
static size_t dl_write(char *d, size_t one, size_t n, void *arg) {
    dl_state *st = arg;
    const size_t w = fwrite(d, one, n, st->f);
    st->got += (uint64_t)(w * one);
    if (st->progress) st->progress(st->got, 0);
    return w;
}

int http_download(const char *url, const char *dest_path, void (*progress)(uint64_t got, uint64_t total)) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, look);
    if (!g_curl.there) return -1;
    FILE *f = fopen(dest_path, "wb");
    if (!f) return -1;
    void *c = g_curl.init();
    if (!c) { fclose(f); remove(dest_path); return -1; }
    dl_state st = { f, 0, progress };
    long status = 0;
    g_curl.setopt(c, OPT_URL, url);
    g_curl.setopt(c, OPT_USERAGENT, "Megpoid-the-Music/updater");
    g_curl.setopt(c, OPT_FOLLOWLOCATION, 1L);
    g_curl.setopt(c, OPT_NOSIGNAL, 1L);
    g_curl.setopt(c, OPT_CONNECTTIMEOUT, 15L);
    g_curl.setopt(c, OPT_TIMEOUT, 120L);
    g_curl.setopt(c, OPT_WRITEFUNCTION, dl_write);
    g_curl.setopt(c, OPT_WRITEDATA, &st);
    const int bad = g_curl.perform(c);
    if (!bad) g_curl.getinfo(c, INFO_RESPONSE_CODE, &status);
    g_curl.cleanup(c);
    const int ok = !bad && status >= 200 && status < 300 && fclose(f) == 0;
    if (bad || status < 200 || status >= 300) fclose(f);
    if (!ok) remove(dest_path);
    return ok ? 0 : -1;
}
