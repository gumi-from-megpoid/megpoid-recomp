/* For tests on a real 3DS: a program that stays in the network and does what tests/3ds_hw.py asks: files in, files out,
 * and starting a test build, which starts this again when it is done. Only within /3ds/, and only for the first computer
 * that speaks to it. START leaves it. */
#include "chain.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#define PORT 17492
static char g_buffer[64 * 1024];

static int all(int s, void *p, u32 n, int out) {
    char *b = p;
    while (n) {
        const int k = out ? send(s, b, n, 0) : recv(s, b, n, 0);
        if (k <= 0) { if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { svcSleepThread(1000000); if (!aptMainLoop()) return 0; continue; } return 0; }
        b += k;
        n -= (u32)k;
    }
    return 1;
}
static int word(int s, u32 v) { return all(s, &v, 4, 1); }
static int fine(const char *p) { return !strncmp(p, "/3ds/", 5) && !strstr(p, ".."); }
static int readable(const char *p) { return fine(p) || (!strncmp(p, "/luma/dumps/", 12) && !strstr(p, "..")); }     /* what Luma3DS notes of a program that failed */

/* A request: 4 letters, the length of a path, the path, the length of what follows. The answer: 0 or an error, a length, that many bytes. */
static int serve(int s) {
    struct { char what[4]; u32 path; } q;
    static char path[600], to[620];
    u32 n;
    if (!all(s, &q, 8, 0) || q.path >= 512) return 0;
    if (!all(s, path, q.path, 0) || !all(s, &n, 4, 0)) return 0;
    path[q.path] = 0;
    printf("%.4s %s %lu\n", q.what, path, n);
    if (!memcmp(q.what, "PING", 4)) {
        bool is_new = false;
        APT_CheckNew3DS(&is_new);
        u8 model = 0;
        cfguInit(); CFGU_GetSystemModel(&model); cfguExit();
        char say[80];
        const int k = snprintf(say, sizeof say, "%s model %u", is_new ? "new" : "old", model);
        word(s, 0); word(s, (u32)k); all(s, say, (u32)k, 1);
        return 0;
    }
    if (!(!memcmp(q.what, "GET ", 4) || !memcmp(q.what, "LIST", 4) ? readable(path) : fine(path))) { word(s, 1); word(s, 0); return 0; }
    snprintf(to, sizeof to, "sdmc:%s", path);
    if (!memcmp(q.what, "PUT ", 4)) {
        for (char *p = to + 11; (p = strchr(p, '/')); p++) { *p = 0; mkdir(to, 0777); *p = '/'; }
        FILE *f = fopen(to, "wb");
        int bad = !f;
        while (n) {
            const u32 k = n < sizeof g_buffer ? n : sizeof g_buffer;
            if (!all(s, g_buffer, k, 0)) { if (f) fclose(f); return 0; }
            if (f && fwrite(g_buffer, 1, k, f) != k) bad = 1;
            n -= k;
        }
        if (f && fclose(f)) bad = 1;
        word(s, (u32)bad); word(s, 0);
    } else if (!memcmp(q.what, "GET ", 4)) {
        FILE *f = fopen(to, "rb");
        if (!f) { word(s, 1); word(s, 0); return 0; }
        fseek(f, 0, SEEK_END); n = (u32)ftell(f); rewind(f);
        word(s, 0); word(s, n);
        while (n) { const u32 k = (u32)fread(g_buffer, 1, n < sizeof g_buffer ? n : sizeof g_buffer, f); if (!k || !all(s, g_buffer, k, 1)) break; n -= k; }
        fclose(f);
    } else if (!memcmp(q.what, "LIST", 4)) {
        DIR *d = opendir(to);
        u32 at = 0;
        for (struct dirent *e; d && (e = readdir(d)); ) if (at + 300 < sizeof g_buffer) at += (u32)sprintf(g_buffer + at, "%s%s\n", e->d_name, e->d_type == DT_DIR ? "/" : "");
        if (d) closedir(d);
        word(s, d ? 0 : 1); word(s, at); all(s, g_buffer, at, 1);
    } else if (!memcmp(q.what, "DEL ", 4)) {        /* only what a test may have made */
        word(s, strstr(path, "/test/") ? (u32)(remove(to) != 0) : 1); word(s, 0);
    } else if (!memcmp(q.what, "RUN ", 4)) {
        const Result r = chain_to(path, "link");
        word(s, (u32)r); word(s, 0);
        return R_SUCCEEDED(r);
    } else { word(s, 1); word(s, 0); }
    return 0;
}

/* A console forgets what it has not sent yet when a socket is closed: so the computer hangs up first, or two seconds pass. */
static void heard(int s) {
    char c[64];
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    for (int i = 0; i < 400; i++) {
        const int k = recv(s, c, sizeof c, 0);
        if (k == 0 || (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) return;
        svcSleepThread(5000000);
    }
}

int main(void) {
    gfxInitDefault();
    consoleInit(GFX_TOP, NULL);
    printf("Megpoid the Music#: link for tests\n\nLeave this open. START ends it.\n\n");
    u32 *room = memalign(0x1000, 0x100000);
    int listener = -1, run = 0;
    u32 friend = 0;
    if (!room || R_FAILED(socInit(room, 0x100000))) printf("no network\n");
    else {
        listener = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = gethostid() };
        if (bind(listener, (struct sockaddr *)&a, sizeof a) || listen(listener, 4)) printf("cannot listen: %d\n", errno);
        fcntl(listener, F_SETFL, fcntl(listener, F_GETFL, 0) | O_NONBLOCK);
        printf("%s port %d\n\n", inet_ntoa(a.sin_addr), PORT);
    }
    aptSetSleepAllowed(false);
    while (aptMainLoop() && !run) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        struct sockaddr_in from;
        socklen_t n = sizeof from;
        const int s = listener >= 0 ? accept(listener, (struct sockaddr *)&from, &n) : -1;
        if (s >= 0) {
            if (!friend) friend = from.sin_addr.s_addr;
            if (friend == from.sin_addr.s_addr) { run = serve(s); heard(s); }
            close(s);
        } else gspWaitForVBlank();
    }
    if (listener >= 0) close(listener);
    socExit();
    gfxExit();
    return 0;
}
