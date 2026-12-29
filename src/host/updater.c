/* See updater.h. */
#include "updater.h"
#include "bench.h"
#include "dialog.h"
#include "lobby.h"
#include "menu.h"
#include "osk.h"
#include "settings.h"
#include "stage.h"
#include "text.h"
#include "version.h"
#include "welcome.h"
#include "../port/http.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RELEASES_URL "https://api.github.com/repos/gumi-from-megpoid/megpoid-recomp/releases/latest"

enum {
    UP_IDLE = 0,
    UP_CHECKING,
    UP_AVAILABLE,
    UP_UP_TO_DATE,
    UP_FAILED,
    UP_PROMPTED,
    UP_DOWNLOADING,
    UP_DOWNLOADED,
    UP_DOWNLOAD_FAILED,
    UP_SILENCED_ONCE,
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_state = UP_IDLE;
static int g_manual;
static char g_tag[64];
static char g_html_url[512];
static char g_asset_url[1024];
static char g_saved_path[1200];

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

const char *updater_platform_suffix(void) {
#if defined(PORT_IOS)
    return "ios-arm64.ipa";
#elif defined(__ANDROID__)
    return "android-arm64.apk";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "mac-arm64.dmg";
#elif defined(__APPLE__) && defined(__x86_64__)
    return "mac-x64.dmg";
#elif defined(_WIN32) && (defined(_M_ARM64) || defined(__aarch64__))
    return "windows-arm64-setup.exe";
#elif defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "windows-x64-setup.exe";
#elif defined(_WIN32)
    return "windows-x86-setup.exe";
#elif defined(__linux__) && defined(__aarch64__)
    return "linux-arm64.run";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x64.run";
#elif defined(__linux__)
    return "linux-x86.run";
#else
    return "";
#endif
}

int updater_compare_versions(const char *a, const char *b) {
    if (!a) a = "0.0.0";
    if (!b) b = "0.0.0";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    int amaj = 0, amin = 0, apat = 0;
    int bmaj = 0, bmin = 0, bpat = 0;
    sscanf(a, "%d.%d.%d", &amaj, &amin, &apat);
    sscanf(b, "%d.%d.%d", &bmaj, &bmin, &bpat);
    if (amaj != bmaj) return amaj > bmaj ? 1 : -1;
    if (amin != bmin) return amin > bmin ? 1 : -1;
    if (apat != bpat) return apat > bpat ? 1 : -1;
    return 0;
}

/* Extracts the string value of the first JSON key `"key": "value"` starting from `from`. */
static const char *json_string(const char *from, const char *key, char *out, int out_size) {
    char pat[128];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(from, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return NULL;
    p++;
    int i = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            if (i < out_size - 1) out[i++] = *p;
        } else {
            if (i < out_size - 1) out[i++] = *p;
        }
        p++;
    }
    out[i] = 0;
    return *p == '"' ? p + 1 : NULL;
}

int updater_parse_release(const char *json, const char *asset_suffix,
                          char *tag_out, int tag_size,
                          char *html_url_out, int html_size,
                          char *asset_url_out, int asset_size) {
    if (!json || !tag_out || !html_url_out || !asset_url_out) return 0;
    tag_out[0] = html_url_out[0] = asset_url_out[0] = 0;
    if (!json_string(json, "tag_name", tag_out, tag_size)) return 0;
    json_string(json, "html_url", html_url_out, html_size);
    if (asset_suffix && *asset_suffix) {
        const char *scan = json;
        char url[1024];
        while ((scan = json_string(scan, "browser_download_url", url, sizeof url)) != NULL) {
            const size_t ulen = strlen(url), slen = strlen(asset_suffix);
            if (ulen >= slen && strcmp(url + ulen - slen, asset_suffix) == 0) {
                snprintf(asset_url_out, (size_t)asset_size, "%s", url);
                break;
            }
        }
    }
    return 1;
}

static void *check_thread(void *arg) {
    (void)arg;
    char *body = calloc(1, HTTP_MOST);
    if (!body) {
        pthread_mutex_lock(&g_lock);
        g_state = UP_FAILED;
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    const int status = http_ask("GET", RELEASES_URL, NULL, NULL, body, HTTP_MOST);
    char tag[64] = "", html[512] = "", asset[1024] = "";
    const int ok = (status >= 200 && status < 300) &&
                   updater_parse_release(body, updater_platform_suffix(), tag, sizeof tag, html, sizeof html, asset, sizeof asset);
    free(body);

    pthread_mutex_lock(&g_lock);
    if (!ok) {
        g_state = g_manual ? UP_FAILED : UP_IDLE;
    } else if (updater_compare_versions(tag, MEGPOID_VERSION) > 0) {
        snprintf(g_tag, sizeof g_tag, "%s", tag);
        snprintf(g_html_url, sizeof g_html_url, "%s", html);
        snprintf(g_asset_url, sizeof g_asset_url, "%s", asset);
        g_state = UP_AVAILABLE;
    } else {
        g_state = g_manual ? UP_UP_TO_DATE : UP_IDLE;
    }
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void start_check(int manual) {
    pthread_mutex_lock(&g_lock);
    if (g_state == UP_CHECKING || g_state == UP_DOWNLOADING) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_manual = manual;
    g_state = UP_CHECKING;
    pthread_mutex_unlock(&g_lock);
    pthread_t t;
    if (pthread_create(&t, NULL, check_thread, NULL) == 0) pthread_detach(t);
    else {
        pthread_mutex_lock(&g_lock);
        g_state = manual ? UP_FAILED : UP_IDLE;
        pthread_mutex_unlock(&g_lock);
    }
}

void updater_start(void) {
    if (getenv("MEGPOID_HIDDEN") || getenv("MEGPOID_SONG")) return;
    if (settings_get(SET_UPDATE_SILENCE)) return;
    start_check(0);
}

void updater_check_now(void) {
    pthread_mutex_lock(&g_lock);
    const int have = g_tag[0] != 0 && updater_compare_versions(g_tag, MEGPOID_VERSION) > 0;
    if (have && g_state != UP_DOWNLOADING) {
        g_manual = 1;
        g_state = UP_AVAILABLE;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_unlock(&g_lock);
    menu_notice("Checking for updates...", "アップデートを確認しています…");
    start_check(1);
}

int updater_available(char *out, int size) {
    pthread_mutex_lock(&g_lock);
    const int yes = g_tag[0] != 0 && updater_compare_versions(g_tag, MEGPOID_VERSION) > 0;
    if (yes && out && size > 0) snprintf(out, (size_t)size, "%s", g_tag);
    pthread_mutex_unlock(&g_lock);
    return yes;
}

static void *download_thread(void *arg) {
    (void)arg;
    char url[1024], dest[1200], dir[1100];
    pthread_mutex_lock(&g_lock);
    snprintf(url, sizeof url, "%s", g_asset_url);
    pthread_mutex_unlock(&g_lock);

    const char *base = strrchr(url, '/');
    const char *name = base && base[1] ? base + 1 : "update.bin";
    snprintf(dir, sizeof dir, "%s/update", settings_data_dir());
    make_dir(dir);
    snprintf(dest, sizeof dest, "%s/%s", dir, name);

    const int rc = http_download(url, dest, NULL);
    pthread_mutex_lock(&g_lock);
    if (rc == 0) {
        snprintf(g_saved_path, sizeof g_saved_path, "%s", dest);
        g_state = UP_DOWNLOADED;
    } else {
        g_state = UP_DOWNLOAD_FAILED;
    }
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void launch_update(void) {
    char asset[1024], html[512];
    pthread_mutex_lock(&g_lock);
    snprintf(asset, sizeof asset, "%s", g_asset_url);
    snprintf(html, sizeof html, "%s", g_html_url);
    pthread_mutex_unlock(&g_lock);

#if defined(PORT_PHONE)
    SDL_OpenURL(*asset ? asset : html);
    pthread_mutex_lock(&g_lock);
    g_state = UP_SILENCED_ONCE;
    pthread_mutex_unlock(&g_lock);
#else
    if (!*asset) {
        if (*html) SDL_OpenURL(html);
        pthread_mutex_lock(&g_lock);
        g_state = UP_SILENCED_ONCE;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_state = UP_DOWNLOADING;
    pthread_mutex_unlock(&g_lock);
    menu_notice("Downloading update...", "アップデートをダウンロード中…");
    pthread_t t;
    if (pthread_create(&t, NULL, download_thread, NULL) == 0) pthread_detach(t);
    else {
        pthread_mutex_lock(&g_lock);
        g_state = UP_DOWNLOAD_FAILED;
        pthread_mutex_unlock(&g_lock);
    }
#endif
}

static void open_installer(const char *path) {
#if defined(_WIN32)
    SDL_CreateProcess((const char *const[]){ path, NULL }, false);
#elif defined(__APPLE__)
    SDL_CreateProcess((const char *const[]){ "open", path, NULL }, false);
#else
    char url[1300];
    snprintf(url, sizeof url, "file://%s", path);
    SDL_OpenURL(url);
#endif
}

void updater_frame(void) {
    pthread_mutex_lock(&g_lock);
    const int st = g_state;
    const int manual = g_manual;
    char tag[64], html[512], saved[1200];
    snprintf(tag, sizeof tag, "%s", g_tag);
    snprintf(html, sizeof html, "%s", g_html_url);
    snprintf(saved, sizeof saved, "%s", g_saved_path);
    pthread_mutex_unlock(&g_lock);

    if (st == UP_UP_TO_DATE) {
        pthread_mutex_lock(&g_lock);
        g_state = UP_IDLE;
        pthread_mutex_unlock(&g_lock);
        dialog_tell(say("Updates", "アップデート"), say("You are running the latest version.", "最新バージョンを使用しています。"));
        return;
    }
    if (st == UP_FAILED) {
        pthread_mutex_lock(&g_lock);
        g_state = UP_IDLE;
        pthread_mutex_unlock(&g_lock);
        dialog_tell(say("Updates", "アップデート"), say("Could not check for updates.", "アップデートを確認できませんでした。"));
        return;
    }
    if (st == UP_DOWNLOADED) {
        pthread_mutex_lock(&g_lock);
        g_state = UP_SILENCED_ONCE;
        pthread_mutex_unlock(&g_lock);
        open_installer(saved);
        dialog_tell(say("Update downloaded", "ダウンロード完了"),
                    say("The installer has been opened. Close the game to finish updating.",
                        "インストーラーを開きました。ゲームを終了してアップデートを完了してください。"));
        return;
    }
    if (st == UP_DOWNLOAD_FAILED) {
        pthread_mutex_lock(&g_lock);
        g_state = UP_SILENCED_ONCE;
        pthread_mutex_unlock(&g_lock);
        if (*html) SDL_OpenURL(html);
        dialog_tell(say("Update failed", "アップデート失敗"),
                    say("Could not download the update automatically. The release page was opened instead.",
                        "自動ダウンロードに失敗しました。リリースページを開きました。"));
        return;
    }
    if (st == UP_AVAILABLE) {
        if (!manual && (stage_where() != AT_MENU || !stage_settled() || stage_now() != STAGE_IDLE || bench_running() || welcome_busy())) return;
        if (dialog_is_open() || osk_is_open() || lobby_is_open()) return;
        dialog d = { .first = 0 };
        snprintf(d.title, sizeof d.title, "%s", say("Update available", "アップデートがあります"));
        snprintf(d.text, sizeof d.text,
                 say("A new version (%s) is available. You are on v%s.",
                     "新しいバージョン (%s) が利用可能です。現在は v%s です。"), tag, MEGPOID_VERSION);
        snprintf(d.choice[0], sizeof d.choice[0], "%s", say("Update", "アップデート"));
        snprintf(d.choice[1], sizeof d.choice[1], "%s", say("Remind next time", "次回また確認"));
        snprintf(d.choice[2], sizeof d.choice[2], "%s", say("Don't ask again", "今後は表示しない"));
        dialog_open(&d);
        pthread_mutex_lock(&g_lock);
        g_state = UP_PROMPTED;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (st == UP_PROMPTED) {
        const int a = dialog_answer();
        if (a == DIALOG_WAITING) {
            if (!dialog_is_open()) {
                pthread_mutex_lock(&g_lock);
                g_state = UP_SILENCED_ONCE;
                pthread_mutex_unlock(&g_lock);
            }
            return;
        }
        if (a == 0) {
            launch_update();
        } else if (a == 2) {
            settings_set(SET_UPDATE_SILENCE, 1);
            pthread_mutex_lock(&g_lock);
            g_state = UP_SILENCED_ONCE;
            pthread_mutex_unlock(&g_lock);
        } else {
            pthread_mutex_lock(&g_lock);
            g_state = UP_SILENCED_ONCE;
            pthread_mutex_unlock(&g_lock);
        }
    }
}
