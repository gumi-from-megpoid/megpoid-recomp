
#include "menu.h"
#include "bench.h"
#include "discord.h"
#include "caption.h"
#include "look.h"
#include "lyric.h"
#include "mods.h"
#include "name.h"
#include "pace.h"
#include "render.h"
#include "scores.h"
#include "settings.h"
#include "text.h"
#include "updater.h"
#include "window.h"
#include "version.h"
#include "../port/port.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* The parts of the page, in units (look.h) from the left and top of its middle 960 by 544. */
enum { TABS_Y = 60, TAB_W = 148, TAB_H = 28, TAB_GAP = 8, TABS_X = 94, PANEL_X = 60, PANEL_Y = 100, PANEL_W = 840, PANEL_H = 434,
       ROWS_Y = PANEL_Y + 10, ROW_H = 32, SHOWN = 12, NAME_X = PANEL_X + 18, NAME_W = 330, VALUE_X = NAME_X + NAME_W + 20, VALUE_W = 432, FOOT_Y = ROWS_Y + SHOWN * ROW_H + 6 };
enum { TAB_GRAPHICS, TAB_AUDIO, TAB_CONTROLS, TAB_GENERAL, TAB_MODS, TABS };

static const char *say(both b) { return look_say(b); }

typedef struct {
    setting which;
    both name;
    both choice[11];
} option;

static const both OFF = { "Off", "オフ" }, ON = { "On", "オン" }, UNSAVED = { "Unsaved progress will be lost", "セーブしていない内容は失われます" };

static const option GRAPHICS[] = {
    { SET_RESOLUTION, { "Resolution", "解像度" },
      { { "Window size", "ウィンドウに合わせる" }, { "1x  480 × 272", "1倍  480 × 272" }, { "2x  960 × 544", "2倍  960 × 544" }, { "3x  1440 × 816", "3倍  1440 × 816" },
        { "4x  1920 × 1088", "4倍  1920 × 1088" }, { "5x  2400 × 1360", "5倍  2400 × 1360" }, { "6x  2880 × 1632", "6倍  2880 × 1632" },
        { "7x  3360 × 1904", "7倍  3360 × 1904" }, { "8x  3840 × 2176", "8倍  3840 × 2176" } } },
    { SET_SUPERSAMPLE, { "Supersampling", "スーパーサンプリング" }, { OFF, { "2x", "2倍" } } },
    { SET_MSAA, { "Anti-aliasing (MSAA)", "アンチエイリアス (MSAA)" }, { OFF, { "2x", "2x" }, { "4x", "4x" }, { "8x", "8x" } } },
    { SET_FILTER, { "Texture filtering", "テクスチャフィルター" }, { { "Original", "オリジナル" }, { "Trilinear", "トライリニア" }, { "Anisotropic 16x", "異方性 16x" } } },
    { SET_FPS, { "Frame rate", "フレームレート" },
      { { "30  Original", "30  オリジナル" }, { "60", "60" }, { "90", "90" }, { "120", "120" }, { "144", "144" }, { "165", "165" }, { "240", "240" }, { "Match display", "ディスプレイに合わせる" } } },
    { SET_SMOOTH, { "Frame interpolation", "フレーム補間" }, { OFF, ON } },
    { SET_VSYNC, { "V-Sync", "垂直同期" }, { OFF, ON } },
    { SET_GRAPHICS, { "Text and buttons", "文字とボタン" }, { { "Original", "オリジナル" }, { "High definition", "高解像度" } } },
    { SET_ASPECT, { "Aspect ratio", "画面比率" }, { { "PSP (30:17)", "PSP (30:17)" }, { "Stretch to window", "ウィンドウ全体" }, { "4:3", "4:3" } } },
    { SET_FT_SHADER, { "Future Tone shader", "Future Toneシェーダー" }, { OFF, ON } },
#ifndef PORT_PHONE
    { SET_FULLSCREEN, { "Full screen (F11)", "フルスクリーン (F11)" }, { OFF, ON } },
#endif
    { SET_SHOW_FPS, { "Show FPS", "FPS表示" }, { OFF, ON } },
};
static const option AUDIO[] = {
    { SET_VOL_BGM, { "BGM volume", "BGM音量" },
      { { "0%", "0%" }, { "10%", "10%" }, { "20%", "20%" }, { "30%", "30%" }, { "40%", "40%" }, { "50%", "50%" },
        { "60%", "60%" }, { "70%", "70%" }, { "80%", "80%" }, { "90%", "90%" }, { "100%", "100%" } } },
    { SET_VOL_SE, { "Menu SE volume", "SE音量" },
      { { "0%", "0%" }, { "10%", "10%" }, { "20%", "20%" }, { "30%", "30%" }, { "40%", "40%" }, { "50%", "50%" },
        { "60%", "60%" }, { "70%", "70%" }, { "80%", "80%" }, { "90%", "90%" }, { "100%", "100%" } } },
    { SET_VOL_GAME_SE, { "Rhythm SE volume", "ゲームSE音量" },
      { { "0%", "0%" }, { "10%", "10%" }, { "20%", "20%" }, { "30%", "30%" }, { "40%", "40%" }, { "50%", "50%" },
        { "60%", "60%" }, { "70%", "70%" }, { "80%", "80%" }, { "90%", "90%" }, { "100%", "100%" } } },
    { SET_DIVA_SOUND, { "Note hit sound", "ノーツ音" }, { { "Original", "オリジナル" }, { "Project DIVA", "Project DIVA" } } },
    { SET_SONG_FIX, { "Song timings", "曲のタイミング" }, { { "Original", "オリジナル" }, { "Fixed", "修正済み" } } },
};
static const option GENERAL[] = {
#ifdef PORT_PHONE
    { SET_LANGUAGE, { "Language", "言語 / Language" }, { { "日本語", "日本語" }, { "English", "English" } } },
#else
    { SET_LANGUAGE, { "Language (F2)", "言語 / Language (F2)" }, { { "日本語", "日本語" }, { "English", "English" } } },
#endif
    { SET_LYRICS, { "Song lyrics", "歌詞" }, { { "Japanese", "日本語" }, { "Romaji", "ローマ字" }, { "English", "英語" } } },
    { SET_SUBTITLES, { "Subtitles", "字幕" }, { OFF, ON } },
    { SET_ICONS, { "Button icons", "ボタン表示" },
      { { "Automatic", "自動" }, { "PlayStation", "PlayStation" }, { "Xbox", "Xbox" }, { "Nintendo", "Nintendo" }, { "Keyboard", "キーボード" } } },
#ifdef PORT_PHONE
    { SET_TOUCH, { "On-screen buttons", "画面のボタン" }, { { "Automatic", "自動" }, { "Always", "常に表示" }, OFF } },
    { SET_TOUCH_SIZE, { "Button size", "ボタンの大きさ" }, { { "Small", "小" }, { "Medium", "中" }, { "Large", "大" } } },
    { SET_TOUCH_ALPHA, { "Button opacity", "ボタンの濃さ" }, { { "Low", "薄い" }, { "Medium", "ふつう" }, { "High", "濃い" } } },
#else
    { SET_DISCORD, { "Discord status", "Discordステータス" }, { OFF, ON } },
#endif
    { SET_SCORES, { "Upload high scores (public)", "ハイスコアの送信（公開）" }, { OFF, ON } },
    { SET_UNLOCK, { "Unlock everything", "すべて解放" }, { OFF, ON } },
};
static const option DUMP = { SET_DUMP, { "Dump textures", "テクスチャを保存" }, { OFF, ON } };
enum { OPTIONS_G = sizeof GRAPHICS / sizeof *GRAPHICS, OPTIONS_A = sizeof AUDIO / sizeof *AUDIO, OPTIONS_N = sizeof GENERAL / sizeof *GENERAL };
enum {
    ACT_NAME = OPTIONS_N, ACT_SERVER, ACT_UPDATE,
#if defined(MEGPOID_PLAYER) && !defined(PORT_PHONE)
    ACT_SETUP,
#endif
    ACT_QUIT, GENERAL_ROWS
};

static const both BUTTON[IN_COUNT] = { { "Up", "上" }, { "Down", "下" }, { "Left", "左" }, { "Right", "右" }, { "Circle: confirm", "○ 決定" }, { "Cross: back", "× 戻る" },
    { "Square", "□" }, { "Triangle", "△" }, { "L", "L" }, { "R", "R" }, { "Start: pause", "START ポーズ" }, { "Select", "SELECT" } };

static atomic_int g_open, g_dirty = 1;
static int g_naming, g_serving;
static int g_tab, g_row, g_column, g_scroll, g_quit;
static look_page g_page;
static char g_notice[256];
static double g_notice_until;
static pthread_mutex_t g_notice_lock = PTHREAD_MUTEX_INITIALIZER;       /* the game's thread has notices too */

int menu_is_open(void) { return atomic_load(&g_open); }
int menu_quit(void) { return g_quit; }

void menu_open(void) { atomic_store(&g_dirty, 1); atomic_store(&g_open, 1); }

static void leave(void) {
    atomic_store(&g_open, 0);
    g_dirty = 1;
    input_capture_stop();
}

void menu_notice(const char *english, const char *japanese) {
    pthread_mutex_lock(&g_notice_lock);
    snprintf(g_notice, sizeof g_notice, "%s", text_english() ? english : japanese);
    g_notice_until = now_seconds() + 3;
    pthread_mutex_unlock(&g_notice_lock);
}

static int rows(void) {
    switch (g_tab) {
    case TAB_GRAPHICS: return OPTIONS_G + 1;
    case TAB_AUDIO: return OPTIONS_A;
    case TAB_CONTROLS: return IN_COUNT + 1;
    case TAB_GENERAL: return GENERAL_ROWS;
    default: return mods_count() + 2;
    }
}

static const option *option_at(int row) {
    if (g_tab == TAB_GRAPHICS && row) return &GRAPHICS[row - 1];
    if (g_tab == TAB_AUDIO && row < OPTIONS_A) return &AUDIO[row];
    if (g_tab == TAB_GENERAL && row < OPTIONS_N) return &GENERAL[row];
    if (g_tab == TAB_MODS && row == mods_count()) return &DUMP;
    return NULL;
}

/* ---- using it ---------------------------------------------------------------- */

static void go_tab(int tab) {
    g_tab = (tab + TABS) % TABS;
    g_row = g_column = g_scroll = 0;
}

static void change(int by, int around) {
    const option *o = option_at(g_row);
    if (o) {
        const int n = SETTINGS[o->which].count;
        int v = settings_get(o->which) + by;
        while (o->which == SET_FPS && v > 0 && v < n && !pace_offered(v)) v += by;
        settings_set(o->which, around ? (v + n) % n : v < 0 ? 0 : v >= n ? n - 1 : v);
    } else if (g_tab == TAB_CONTROLS) g_column = by > 0;
    else if (g_tab == TAB_MODS && g_row < mods_count()) mods_enable(g_row, !mods_info(g_row)->on);
}

static void choose(void) {
    if (option_at(g_row)) { change(1, 1); return; }
    if (g_tab == TAB_CONTROLS) {
        if (g_row < IN_COUNT) input_capture((input_button)g_row, g_column); else input_reset();
    } else if (g_tab == TAB_GENERAL) {
        if (g_row == ACT_NAME) { name_ask(); g_naming = 1; }
        else if (g_row == ACT_SERVER) { scores_ask_server(); g_serving = 1; }
        else if (g_row == ACT_UPDATE) updater_check_now();
#if defined(MEGPOID_PLAYER) && !defined(PORT_PHONE)
        else if (g_row == ACT_SETUP) g_quit = MENU_SETUP;
#endif
        else g_quit = 1;
    } else if (g_tab == TAB_GRAPHICS) {
        if (bench_start()) leave();
    } else if (g_row < mods_count()) mods_enable(g_row, !mods_info(g_row)->on);
    else window_open_folder(mods_folder());
}

void menu_step(uint32_t held) {
    static uint32_t was = ~0u;
    static double next;
    static int capturing;
    const double now = now_seconds();
    if (!g_open || held == ~0u) { was = ~0u; return; }
    if (input_capturing() || capturing) {          /* what is pressed is the binding's, until it is let go of */
        if (capturing && !input_capturing()) g_dirty = 1;
        capturing = input_capturing() || held;
        was = held;
        return;
    }
    uint32_t press = held & ~was;
    if (press) next = now + 0.38;
    else if (held && now >= next) { press = held & (input_bit(IN_UP) | input_bit(IN_DOWN) | input_bit(IN_LEFT) | input_bit(IN_RIGHT)); next = now + 0.08; }
    was = held;
    if (!press) return;
    g_dirty = 1;
    const int n = rows();
    if (press & input_bit(IN_UP)) g_row = (g_row + n - 1) % n;
    if (press & input_bit(IN_DOWN)) g_row = (g_row + 1) % n;
    if (press & input_bit(IN_L)) go_tab(g_tab - 1);
    if (press & input_bit(IN_R)) go_tab(g_tab + 1);
    if (press & input_bit(IN_LEFT)) change(-1, 0);
    if (press & input_bit(IN_RIGHT)) change(1, 0);
    if (press & input_bit(IN_CIRCLE)) choose();
    else if (press & input_bit(IN_CROSS)) leave();
    if (g_open && input_capturing()) capturing = 1;
    if (!g_open) was = ~0u;
}

void menu_wheel(float up) {
    if (!g_open || input_capturing() || !up) return;
    const int n = rows();
    g_row = up > 0 ? (g_row > 0 ? g_row - 1 : 0) : g_row < n - 1 ? g_row + 1 : n - 1;
    g_dirty = 1;
}

static int over(double u, double v, double x, double y, double w, double h) { return u >= x && v >= y && u < x + w && v < y + h; }

void menu_mouse(float x, float y, int pressed) {
    if (!g_open || input_capturing() || !g_page.unit) return;
    const double u = (x - g_page.x) / g_page.unit - (g_page.w - 960) / 2, v = (y - g_page.y) / g_page.unit - (g_page.h - 544) / 2;
    /* The hint that says Back is a button, too: a finger has no other. */
    if (pressed && (y - g_page.y) / g_page.unit < LOOK_BAR_H && (x - g_page.x) / g_page.unit > g_page.w - 100) { leave(); input_let_go(); return; }
    for (int i = 0; pressed && i < TABS; i++) if (over(u, v, TABS_X + i * (TAB_W + TAB_GAP), TABS_Y - 6, TAB_W, TAB_H + 12)) { go_tab(i); g_dirty = 1; return; }
    const int row = (int)floor((v - ROWS_Y) / ROW_H) + g_scroll, column = u >= VALUE_X + VALUE_W / 2;
    if (!over(u, v, PANEL_X, ROWS_Y, PANEL_W, SHOWN * ROW_H) || row >= rows()) return;
    if (row != g_row || (g_tab == TAB_CONTROLS && column != g_column)) { g_row = row; if (g_tab == TAB_CONTROLS) g_column = column; g_dirty = 1; }
    if (!pressed) return;
    if (option_at(row)) { if (u >= VALUE_X) change(column ? 1 : -1, 1); } else choose();
    g_dirty = 1;
}

/* ---- drawing it ---------------------------------------------------------------- */

static void draw_row(CGContextRef c, int row, CGFloat y) {
    const int here = row == g_row;
    const CGFloat top = y + 3, h = ROW_H - 7, base = y + 22, middle = VALUE_X + VALUE_W / 2.0;
    const option *o = option_at(row);
    const char *name = "", *value = "";
    if (o) {
        const int v = settings_get(o->which), n = SETTINGS[o->which].count;
        name = say(o->name);
        value = say(o->choice[v]);
        if (here) { look_arrow(c, VALUE_X + 18, y + ROW_H / 2.0, 0, v > 0 ? WHITE : LOOK_SHADE); look_arrow(c, VALUE_X + VALUE_W - 18, y + ROW_H / 2.0, 1, v < n - 1 ? WHITE : LOOK_SHADE); }
    } else if (g_tab == TAB_CONTROLS && row < IN_COUNT) {
        look_name(c, say(BUTTON[row]), NAME_X, top, NAME_W, h, here);
        for (int pad = 0; pad < 2; pad++) {
            const CGFloat w = VALUE_W / 2.0 - 5, x = VALUE_X + pad * (w + 10), cx = x + w / 2;
            const int chosen = here && g_column == pad;
            if (chosen) box(c, x, top, w, h, 6, input_capturing() ? LOOK_BLACK : LOOK_GREEN);
            look_value(c, x, top, w, h);
            if (chosen && input_capturing()) { put(c, say((both){ "Press a button…", "ボタンを押す…" }), cx, base, 15, ART_BOLD, LOOK_YELLOW, AT_MIDDLE, w - 12); continue; }
            const input_sign s = input_binding((input_button)row, pad);
            const input_kind_t kind = pad ? input_pad_kind() : KIND_KEYBOARD;
            const CGFloat half = s.symbol == SIGN_TEXT && (strlen(s.text) > 2 || row >= IN_L) ? 23 : 11.5;
            /* Round for the four buttons of a face, like a tab for the rest. */
            art_button(c, &s, kind, half > 12 && pad ? IN_START : (input_button)row, cx - half, top + 1, cx + half, top + h - 1);
        }
        return;
    } else if (g_tab == TAB_CONTROLS) name = say((both){ "Reset all buttons", "ボタン設定を初期化" });
    else if (g_tab == TAB_GENERAL && row == ACT_NAME) {
        char own[NAME_SIZE];
        name_chosen(own);
        name = say((both){ "Player name", "プレイヤー名" });
        value = *own ? str("%s", own) : say((both){ "Nickname in the game", "ゲーム内のニックネーム" });
    } else if (g_tab == TAB_GENERAL && row == ACT_SERVER) {
        char url[SCORES_URL];
        scores_server(url);
        name = say((both){ "Ranking server", "ランキングサーバー" });
        value = *url ? str("%s", strstr(url, "://") + 3) : say((both){ "Not set", "未設定" });
    } else if (g_tab == TAB_GENERAL && row == ACT_UPDATE) {
        char tag[64];
        name = say((both){ "Check for updates", "アップデートを確認" });
        value = updater_available(tag, sizeof tag) ? str(text_english() ? "New: %s" : "最新：%s", tag) : str("v%s", MEGPOID_VERSION);
    }
#if defined(MEGPOID_PLAYER) && !defined(PORT_PHONE)
    else if (g_tab == TAB_GENERAL && row == ACT_SETUP) { name = say((both){ "Setup and consoles", "セットアップ・ゲーム機版" }); value = say(UNSAVED); }
#endif
    else if (g_tab == TAB_GENERAL) { name = say((both){ "Quit the game", "ゲームを終了" }); value = say(UNSAVED); }
    else if (g_tab == TAB_GRAPHICS) { name = say((both){ "Auto-detect settings", "最適な設定を探す" }); value = say((both){ "Start", "開始" }); }
    else if (row < mods_count()) { name = mods_info(row)->name; value = say(mods_info(row)->on ? ON : OFF); }
    else name = say((both){ "Open the mods folder", "MODフォルダを開く" });
    look_name(c, name, NAME_X, top, NAME_W, h, here);
    if (!*value) return;
    look_value(c, VALUE_X, top, VALUE_W, h);
    put(c, value, middle, base, 17, ART_BOLD, WHITE, AT_MIDDLE, VALUE_W - 70);
}

/* What there is to know of the chosen row, at the foot of the page. */
static const char *state(void) {
    const option *o = option_at(g_row);
    if (o && o->which == SET_RESOLUTION) return window_renderer();
    if (o && o->which == SET_DISCORD) return discord_status(text_english());
    if (o && o->which == SET_FPS) return str("%.0f Hz", window_refresh());
    if (o && o->which == SET_LYRICS) {
        int english, all;
        lyric_count(&english, &all);
        return str(text_english() ? "English lyrics: %d/%d" : "英語の歌詞：%d/%d", english, all);
    }
    if (g_tab == TAB_MODS) {
        const char *again = mods_need_restart() ? say((both){ "Restart to apply", "再起動後に反映" }) : "";
        if (g_row >= mods_count()) return *again || mods_count() ? again : say((both){ "No mods installed", "MODはありません" });
        const mod_info *m = mods_info(g_row);
        return str("%s%s%s", m->about, *m->about && *again ? "  ·  " : "", again);
    }
    return "";
}

static void draw_page(CGContextRef c, const look_page *p) {
    static const both TAB[TABS] = { { "Graphics", "グラフィック" }, { "Audio", "オーディオ" }, { "Controls", "操作" }, { "General", "一般" }, { "Mods", "MOD" } };
    static const look_hint HINT[] = { { IN_CIRCLE, IN_COUNT, { "OK", "決定" } }, { IN_LEFT, IN_RIGHT, { "Change", "変更" } }, { IN_L, IN_R, { "Section", "項目" } },
                                      { IN_CROSS, IN_COUNT, { "Back", "戻る" } }, { IN_COUNT, IN_COUNT, { "", "" } } };
    look_bar(c, p->w, say((both){ "Settings", "システム設定" }), HINT);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, (p->w - 960) / 2, (p->h - 544) / 2);
    look_sign(c, IN_L, TABS_X - 52, TABS_Y, TAB_H);
    look_sign(c, IN_R, TABS_X + TABS * (TAB_W + TAB_GAP), TABS_Y, TAB_H);
    for (int i = 0; i < TABS; i++) look_name(c, say(TAB[i]), TABS_X + i * (TAB_W + TAB_GAP), TABS_Y, TAB_W, TAB_H, i == g_tab);
    look_panel(c, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);

    const int n = rows();
    if (g_row < g_scroll) g_scroll = g_row;
    if (g_row >= g_scroll + SHOWN) g_scroll = g_row - SHOWN + 1;
    for (int i = 0; i < SHOWN && i + g_scroll < n; i++) draw_row(c, i + g_scroll, ROWS_Y + i * ROW_H);
    if (n > SHOWN) {
        const CGFloat all = SHOWN * ROW_H - 8, part = all * SHOWN / n, x = PANEL_X + PANEL_W - 14;
        box(c, x, ROWS_Y + 3, 6, all, 3, LOOK_GREY);
        box(c, x, ROWS_Y + 3 + (all - part) * g_scroll / (n - SHOWN), 6, part, 3, LOOK_PALE);
    }
    look_line(c, PANEL_X + 14, FOOT_Y, PANEL_W - 28);
    put(c, "v" MEGPOID_VERSION, NAME_X, FOOT_Y + 25, 15, ART_BOLD, LOOK_PALE, AT_LEFT, 200);
    if (g_tab != TAB_CONTROLS) put(c, state(), PANEL_X + PANEL_W - 18, FOOT_Y + 25, 15, ART_MEDIUM, WHITE, AT_RIGHT, PANEL_W - 260);
    else for (int pad = 0; pad < 2; pad++)
        put(c, !pad ? say((both){ "Keyboard", "キーボード" }) : *input_pad_name() ? input_pad_name() : say((both){ "Controller", "コントローラー" }),
            VALUE_X + VALUE_W * (pad ? 0.75 : 0.25), FOOT_Y + 25, 14, ART_BOLD, LOOK_PALE, AT_MIDDLE, VALUE_W / 2.0 - 12);
    CGContextRestoreGState(c);
}

/* A short text on a dark plate, at the size of its letters. */
static void plate(int slot, const char *s, int w, int h, int foot, double size) {
    const double k = h / 544.0;
    CTFontRef font = art_font(ART_BOLD, size);
    CGFloat wide;
    CGPathRelease(cg_outline(s, font, &wide));
    cg_font_release(font);
    const int uw = (int)ceil(wide) + 28, uh = (int)(size * 1.87), pw = (int)(uw * k), ph = (int)(uh * k);
    uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
    CGContextRef c = px ? cg_canvas(px, uw, uh, k, 1) : NULL;
    if (c) {
        box(c, 0, 0, uw, uh, uh / 2.0, RGBA(20, 28, 20, 200));
        put(c, s, uw / 2.0, size * 1.3, size, ART_BOLD, WHITE, AT_MIDDLE, 0);
        CGContextRelease(c);
        window_overlay(slot, px, foot ? (w - pw) / 2 : (int)(10 * k), foot ? h - ph - (int)(foot * k) : (int)(10 * k), pw, ph);
    }
    free(px);
}

void menu_draw(int w, int h) {
    if (g_naming && name_asked()) { g_naming = 0; g_dirty = 1; }
    if (g_serving && scores_asked_server()) { g_serving = 0; g_dirty = 1; }
    static int was_w, was_h, noticed, counting;
    static unsigned settings, inputs;
    static double counted;
    static char shown[256];
    const double now = now_seconds();
    const int resized = w != was_w || h != was_h;
    was_w = w;
    was_h = h;
    if (settings != settings_changes() || inputs != input_changes()) { settings = settings_changes(); inputs = input_changes(); g_dirty = 1; }
    void *pool = pool_in();
    pthread_mutex_lock(&g_notice_lock);
    const int note = now < g_notice_until, fresh = strcmp(shown, g_notice) != 0;
    snprintf(shown, sizeof shown, "%s", g_notice);
    pthread_mutex_unlock(&g_notice_lock);
    if (note && (!noticed || resized || fresh)) { plate(OVERLAY_NOTE, shown, w, h, 18, 15); }
    if (!note && noticed) window_overlay(OVERLAY_NOTE, NULL, 0, 0, 0, 0);
    noticed = note;

    static const char *captioned;
    const char *caption = caption_now();
    if (caption && (caption != captioned || resized)) plate(OVERLAY_CAPTION, caption, w, h, 62, 24);
    if (!caption && captioned) window_overlay(OVERLAY_CAPTION, NULL, 0, 0, 0, 0);
    captioned = caption;

    const int count = settings_get(SET_SHOW_FPS);
    if (count && (!counting || resized || now - counted >= 0.5)) {
        float drawn = 0, made = 0;
        render_rate(&drawn, &made);
        plate(OVERLAY_FPS, str("%.0f fps  (%.0f)", drawn, made), w, h, 0, 15);
        counted = now;
    }
    if (!count && counting) window_overlay(OVERLAY_FPS, NULL, 0, 0, 0, 0);
    counting = count;

    if (!g_dirty && !(g_open && resized)) { pool_out(pool); return; }
    g_dirty = 0;
    if (!g_open) { window_overlay(OVERLAY_MENU, NULL, 0, 0, 0, 0); pool_out(pool); return; }
    look_canvas k;
    g_page = look_whole(w, h);
    if (look_begin(&k, g_page.unit, g_page.w, g_page.h)) { draw_page(k.c, &g_page); look_end(&k, OVERLAY_MENU, g_page.x, g_page.y); }
    pool_out(pool);
}
