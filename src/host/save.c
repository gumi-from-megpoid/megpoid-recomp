#include "save.h"
#include "../port/port.h"
#include "dialog.h"
#include "menu.h"
#include "text.h"
#include "welcome.h"

#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define SAVE "ms0:/PSP/SAVEDATA/ULJM06226DATA00/MIGU.BIN"

static int g_asked;             /* on that page, so there is somebody to tell. The game runs one thread at a time. */

/* When the game was saved, for the player to know it by. 0 if it never was. */
static int saved_at(char *out, size_t size) {
    char path[1024];
    struct stat st;
    struct tm t;
    psp_io_host_path(SAVE, path, sizeof path);
    if (stat(path, &st) != 0 || !localtime_r(&st.st_mtime, &t)) return 0;
    if (text_english()) { strftime(out, size, "%d %B %Y, %H:%M", &t); if (*out == '0') memmove(out, out + 1, strlen(out)); }
    else snprintf(out, size, "%d年%d月%d日 %d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
    while (*out == ' ') memmove(out, out + 1, strlen(out));
    return 1;
}

int save_there(void) { char when[80]; return saved_at(when, sizeof when); }

static int ask(const char *title, const char *yes, const char *text, const char *when) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, text, when);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", yes);
    snprintf(d.choice[1], sizeof d.choice[1], "%s", text_english() ? "Cancel" : "キャンセル");
    g_asked = dialog_ask(&d) == 0;
    return !g_asked;            /* 1: the game is not to go on */
}

int save_on_save(void) {
    const int en = text_english();
    char when[80];
    if (!saved_at(when, sizeof when)) return ask(en ? "Save" : "セーブ", en ? "Save" : "セーブする", en ? "Save your game?" : "ゲームをセーブしますか？", "");
    return ask(en ? "Save" : "セーブ", en ? "Save" : "セーブする",
               en ? "Save your game?\nThis overwrites the save from %s." : "ゲームをセーブしますか？\n%sのデータに上書きします。", when);
}

int save_on_load(void) {
    const int en = text_english();
    char when[80];
    if (!saved_at(when, sizeof when)) {
        dialog_tell(en ? "Load" : "ロード", en ? "No save data." : "セーブデータがありません。");
        return 1;
    }
    return ask(en ? "Load" : "ロード", en ? "Load" : "ロードする",
               en ? "Load the save from %s?\nUnsaved progress will be lost." : "%sのデータをロードしますか？\nセーブしていない内容は失われます。", when);
}

static void on_event(int event) {
    const int en = text_english(), asked = g_asked;
    g_asked = 0;
    switch (event) {
    case PSP_SAVEDATA_SAVED:
        if (asked) dialog_tell(en ? "Save" : "セーブ", en ? "Game saved." : "セーブしました。");
        else menu_notice("Saved", "セーブしました");
        break;
    case PSP_SAVEDATA_LOADED:
        if (asked) dialog_tell(en ? "Load" : "ロード", en ? "Game loaded." : "ロードしました。");
        break;
    case PSP_SAVEDATA_NO_DATA: break;           /* the first start */
    case PSP_SAVEDATA_UNREADABLE:
        dialog_tell(en ? "Load" : "ロード", en ? "Could not read the save data." : "セーブデータを読み込めませんでした。");
        break;
    case PSP_SAVEDATA_FAILED:
        dialog_tell(en ? "Save" : "セーブ", en ? "Could not save. Check the free disk space." : "セーブできませんでした。ディスクの空き容量を確認してください。");
        break;
    }
}

#define GAME_PTR 0x08C916A0u
#define SAVE_FLAG 0x1150u
#define SAVE_STATE 0x1AE0u

void save_autosave(void) {
    const uint32_t game = psp_read32(GAME_PTR);
    if (!game || !psp_mem_ptr(game, 0x1B00)) return;
    /* Do not interrupt an in-flight save/load operation. */
    const uint32_t state = psp_read32(game + SAVE_STATE);
    if (state == 2) return;
    g_asked = 0;
    psp_write32(game + SAVE_FLAG, 1);
    psp_write32(game + SAVE_STATE, 2);
}

void save_start(void) { psp_savedata_set_event_handler(on_event); }
