#include "discord.h"
#include "discord_id.h"
#include "settings.h"
#include "song.h"
#include "state.h"
#include "text.h"
#include "../port/port.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

/* Discord listens at discord-ipc-0 to -9 in the folder for temporary files, on Windows among the pipes. A message is a kind, a length
 * and JSON: hello with the application's ID, and from then on commands and their answers. */
enum { OP_HELLO, OP_FRAME, OP_CLOSE, OP_PING, OP_PONG };
#define BETWEEN 5                 /* seconds: Discord takes five changes in twenty */
#define RETRY   20

/* The ID is the one built in, unless the player has put another into settings.ini, as discord_client_id. */
static atomic_int g_state;        /* for the settings menu */
enum { NO_ID, OFF, SEARCHING, CONNECTED, REFUSED };
static char g_id[32];
static time_t g_started;

const char *discord_status(int english) {
    static const char *const SAY[][2] = {
        { "このビルドにはDiscordのIDがありません。", "This build has no Discord application ID." },
        { "", "" },
        { "Discordが見つかりません。", "Discord is not running." },
        { "接続中。", "Connected." },
        { "DiscordがIDを拒否しました。", "Discord did not accept the application ID." },
    };
    return SAY[atomic_load(&g_state)][english != 0];
}

#ifdef _WIN32
typedef HANDLE line;
#define NO_LINE INVALID_HANDLE_VALUE
static int put(line s, const void *d, size_t n) { DWORD k; return WriteFile(s, d, (DWORD)n, &k, NULL) ? (int)k : -1; }
static int get(line s, void *d, size_t n) { DWORD k; return ReadFile(s, d, (DWORD)n, &k, NULL) ? (int)k : -1; }
static int waits(line s) { DWORD k; return !PeekNamedPipe(s, NULL, 0, NULL, &k, NULL) || k > 0; }
static void hang_up(line s) { CloseHandle(s); }
static int own_id(void) { return (int)GetCurrentProcessId(); }
static line reach(void) {
    for (int i = 0; i < 10; i++) {
        char name[64];
        snprintf(name, sizeof name, "\\\\.\\pipe\\discord-ipc-%d", i);
        const line s = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (s != NO_LINE) return s;
    }
    return NO_LINE;
}
#else
typedef int line;
#define NO_LINE (-1)
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
static int put(line s, const void *d, size_t n) { ssize_t k; do k = send(s, d, n, MSG_NOSIGNAL); while (k < 0 && errno == EINTR); return (int)k; }
static int get(line s, void *d, size_t n) { ssize_t k; do k = read(s, d, n); while (k < 0 && errno == EINTR); return (int)k; }
static int waits(line s) {
    fd_set in;
    FD_ZERO(&in);
    FD_SET(s, &in);
    return select(s + 1, &in, NULL, NULL, &(struct timeval){ 0 }) > 0;
}
static void hang_up(line s) { close(s); }
static int own_id(void) { return (int)getpid(); }
static line reach(void) {
    const char *set = getenv("MEGPOID_DISCORD_DIR"), *dirs[] = { set, getenv("XDG_RUNTIME_DIR"), getenv("TMPDIR"), "/tmp" };
    for (size_t d = 0; d < sizeof dirs / sizeof *dirs; d++) {
        if (!dirs[d] || (set && d)) continue;
        for (int i = 0; i < 10; i++) {
            struct sockaddr_un a = { .sun_family = AF_UNIX };
            if (snprintf(a.sun_path, sizeof a.sun_path, "%s/discord-ipc-%d", dirs[d], i) >= (int)sizeof a.sun_path) continue;
            const int s = socket(AF_UNIX, SOCK_STREAM, 0);
            if (s < 0) continue;
            const struct timeval wait = { .tv_sec = 5 };
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
#ifdef SO_NOSIGPIPE
            const int one = 1;
            setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
            if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) return s;
            close(s);
        }
    }
    return -1;
}
#endif

static int send_message(line s, uint32_t op, const char *json) {
    uint8_t m[4096];
    const uint32_t n = (uint32_t)strlen(json);
    if (n > sizeof m - 8) return -1;
    for (int i = 0; i < 4; i++) { m[i] = (uint8_t)(op >> i * 8); m[4 + i] = (uint8_t)(n >> i * 8); }
    memcpy(m + 8, json, n);
    for (size_t at = 0; at < n + 8; ) {
        const int k = put(s, m + at, n + 8 - at);
        if (k <= 0) return -1;
        at += (size_t)k;
    }
    return 0;
}

static int read_all(line s, void *to, size_t n) {
    for (size_t at = 0; at < n; ) {
        const int k = get(s, (uint8_t *)to + at, n - at);
        if (k <= 0) return -1;
        at += (size_t)k;
    }
    return 0;
}

/* The kind of the next message, -1 if there is none any more. What is too long is cut. */
static int read_message(line s, char *json, size_t size) {
    uint8_t h[8];
    if (read_all(s, h, 8)) return -1;
    uint32_t n = h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
    const uint32_t take = n < size - 1 ? n : (uint32_t)size - 1;
    if (n > 1 << 20 || read_all(s, json, take)) return -1;
    json[take] = 0;
    for (n -= take; n; ) {
        char rest[512];
        const uint32_t k = n < sizeof rest ? n : (uint32_t)sizeof rest;
        if (read_all(s, rest, k)) return -1;
        n -= k;
    }
    return (int)(h[0] | (uint32_t)h[1] << 8);
}

static void escape(char *to, size_t size, const char *s) {
    size_t n = 0;
    for (; *s && n + 8 < size; s++) {
        if (*s == '"' || *s == '\\') to[n++] = '\\';
        if ((uint8_t)*s < ' ') n += (size_t)snprintf(to + n, size - n, "\\u%04x", (uint8_t)*s); else to[n++] = *s;
    }
    to[n] = 0;
}

static const char *grouped(int v, char out[24]) {
    char digits[16];
    const int n = snprintf(digits, sizeof digits, "%d", v < 0 ? 0 : v);
    int k = 0;
    for (int i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) out[k++] = ','; out[k++] = digits[i]; }
    out[k] = 0;
    return out;
}

/* What Discord is to show, as JSON. `moving` is whether the song is; its clock runs by itself then. */
static void describe(char *out, size_t size, int moving) {
    static const char *const LEVEL[2][4] = { { "EASY", "NORMAL", "CHALLENGE", "EXPERT" }, { "Easy", "Normal", "Challenge", "Expert" } };
    const game_state s = state_read();
    const int english = text_english();
    if (!s.playing) {
        snprintf(out, size, "{\"details\":\"%s\",\"timestamps\":{\"start\":%lld}}", english ? "In the menus" : "メニュー", (long long)g_started);
        return;
    }
    char title[192] = "?", artist[192] = "", t[400], a[400], score[24], times[64] = "";
    if (!song_title(s.song, title, artist, sizeof title)) snprintf(title, sizeof title, "S%03d", s.song);
    if (english) { text_translated(title, sizeof title); text_translated(artist, sizeof artist); }
    escape(t, sizeof t, title);
    escape(a, sizeof a, artist);
    const char *level = LEVEL[english][s.difficulty >= 1 && s.difficulty <= 4 ? s.difficulty - 1 : 0];
    const int at = (int)s.at, all = (int)s.length;
    const long long begun = (long long)time(NULL) - at;
    if (moving) snprintf(times, sizeof times, ",\"timestamps\":{\"start\":%lld,\"end\":%lld}", begun, begun + all);
    /* The numbers in plain words too: the clock is not shown everywhere. */
    snprintf(out, size, "{\"details\":\"%s%s%s (%s)\",\"state\":\"%s %s · %d:%02d / %d:%02d%s\"%s}", t, *a ? " – " : "", a, level, english ? "Score" : "スコア",
             grouped(s.score, score), at / 60, at % 60, all / 60, all % 60, moving ? "" : english ? " · paused" : " · ポーズ", times);
}

/* The start of a song's clock jumps by a second now and then, which is no change worth telling. */
static void without_times(char *json) { char *t = strstr(json, ",\"timestamps\":{\"start\":"); if (t && strstr(json, "\"state\"")) memmove(t, strrchr(json, '}'), 2); }

static void pause_for(int seconds) { sleep_seconds(seconds); }

static void *talk(void *arg) {
    (void)arg;
    for (;;) {
        if (!settings_get(SET_DISCORD)) { atomic_store(&g_state, OFF); pause_for(1); continue; }
        char json[2048], last[2048] = "";
        const line s = reach();
        if (s == NO_LINE) { atomic_store(&g_state, SEARCHING); for (int i = 0; i < RETRY && settings_get(SET_DISCORD); i++) pause_for(1); continue; }
        snprintf(json, sizeof json, "{\"v\":1,\"client_id\":\"%s\"}", g_id);
        int ok = send_message(s, OP_HELLO, json) == 0 && read_message(s, json, sizeof json) == OP_FRAME && strstr(json, "READY");
        atomic_store(&g_state, ok ? CONNECTED : REFUSED);
        double was = -1;
        for (unsigned count = 1; ok; ) {
            /* What Discord has to say meanwhile. */
            for (;;) {
                if (!waits(s)) break;
                const int op = read_message(s, json, sizeof json);
                if (op < 0 || op == OP_CLOSE) { ok = 0; break; }
                if (op == OP_PING && send_message(s, OP_PONG, json)) { ok = 0; break; }
            }
            if (!ok) break;
            char now[1600], full[1600], message[2048];
            const int on = settings_get(SET_DISCORD);
            const double at = state_read().at;
            describe(full, sizeof full, at != was);
            was = at;
            snprintf(now, sizeof now, "%s", on ? full : "null");
            without_times(now);
            if (strcmp(now, last)) {
                snprintf(message, sizeof message, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%d,\"activity\":%s},\"nonce\":\"%u\"}", own_id(), on ? full : "null", count++);
                if (send_message(s, OP_FRAME, message)) break;
                snprintf(last, sizeof last, "%s", now);
            }
            if (!on) break;
            pause_for(BETWEEN);
        }
        hang_up(s);
        if (settings_get(SET_DISCORD)) pause_for(RETRY);
    }
    return NULL;
}

void discord_start(void) {
    const char *set = getenv("MEGPOID_DISCORD_ID");
    settings_text("discord_client_id", g_id, sizeof g_id);
    if (set) snprintf(g_id, sizeof g_id, "%s", set);
    if (!*g_id) snprintf(g_id, sizeof g_id, "%s", MEGPOID_DISCORD_ID);
    if (!*g_id || strspn(g_id, "0123456789") != strlen(g_id)) return;
    g_started = time(NULL);
    atomic_store(&g_state, SEARCHING);
    pthread_t t;
    if (pthread_create(&t, NULL, talk, NULL) == 0) pthread_detach(t);
}
