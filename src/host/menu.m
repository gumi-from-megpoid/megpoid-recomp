#import <Foundation/Foundation.h>

#include "menu.h"
#include "art_draw.h"
#include "discord.h"
#include "mods.h"
#include "render.h"
#include "settings.h"
#include "state.h"
#include "text.h"
#include "window.h"

#include <QuartzCore/QuartzCore.h>

#define RGBA(r, g, b, a) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))
static const uint32_t PAPER = RGBA(250, 252, 246, 248), INK = RGBA(48, 58, 50, 255), SOFT = RGBA(108, 122, 110, 255), GREEN = RGBA(76, 168, 62, 255),
                      LIME = RGBA(196, 226, 92, 255), PALE_GREEN = RGBA(226, 240, 208, 255), ORANGE = RGBA(242, 124, 30, 255), WHITE = RGBA(255, 255, 255, 255),
                      LINE = RGBA(212, 222, 204, 255);

/* The panel, in units of 1/544 of the window's height. */
enum { PW = 880, PH = 500, TABS_W = 190, ROW_H = 31, TOP = 62, SHOWN = 11, HELP_Y = 414 };
enum { TAB_GRAPHICS, TAB_CONTROLS, TAB_GENERAL, TAB_MODS, TABS };

typedef struct { const char *en, *ja; } both;
static NSString *say(both b) { return @(text_english() ? b.en : b.ja); }

typedef struct {
    setting which;
    both name, help;
    both choice[9];
} option;

static const both OFF = { "Off", "オフ" }, ON = { "On", "オン" };

static const option GRAPHICS[] = {
    { SET_RESOLUTION, { "Resolution", "解像度" },
      { "What the 3D scenes are drawn at. Window size is sharpest for its cost; a fixed one is fitted to the window.",
        "3D描画の解像度。通常は「ウィンドウに合わせる」がおすすめです。" },
      { { "Window size", "ウィンドウに合わせる" }, { "1x  480 × 272", "1倍  480 × 272" }, { "2x  960 × 544", "2倍  960 × 544" }, { "3x  1440 × 816", "3倍  1440 × 816" },
        { "4x  1920 × 1088", "4倍  1920 × 1088" }, { "5x  2400 × 1360", "5倍  2400 × 1360" }, { "6x  2880 × 1632", "6倍  2880 × 1632" },
        { "7x  3360 × 1904", "7倍  3360 × 1904" }, { "8x  3840 × 2176", "8倍  3840 × 2176" } } },
    { SET_SUPERSAMPLE, { "Supersampling", "スーパーサンプリング" },
      { "Draws at twice the resolution each way and scales down. The finest picture, for four times the work.",
        "縦横2倍で描画してから縮小します。最も高画質ですが、負荷は4倍です。" }, { OFF, { "2x", "2倍" } } },
    { SET_MSAA, { "Edge smoothing (MSAA)", "アンチエイリアス (MSAA)" },
      { "Smooths the edges of the 3D models. 4x costs next to nothing on Apple's graphics chips.", "3Dモデルの輪郭のギザギザを滑らかにします。" },
      { OFF, { "2x", "2x" }, { "4x", "4x" }, { "8x", "8x" } } },
    { SET_FILTER, { "3D textures", "3Dテクスチャ" },
      { "How textures of the 3D models are read. Anisotropic also keeps them sharp when seen at an angle.", "3Dモデルのテクスチャの補間方法。異方性は斜めから見ても鮮明です。" },
      { { "As on the PSP", "PSPと同じ" }, { "Trilinear", "トライリニア" }, { "Anisotropic 16x", "異方性 16x" } } },
    { SET_FPS, { "Frame rate", "フレームレート" },
      { "The game itself runs at 60 frames or fewer; the display's rate is for the frames made in between.", "ゲーム本体は最大60fpsです。それ以上は中間フレームで補います。" },
      { { "60", "60" }, { "The display's", "ディスプレイに合わせる" } } },
    { SET_SMOOTH, { "Smooth motion", "なめらかな動き" },
      { "Draws the movement between two frames of the game's. Shows the picture one game frame (1/60 or 1/30 s) later.", "ゲームの2フレームの間の動きを補間します。表示が1フレーム遅れます。" }, { OFF, ON } },
    { SET_VSYNC, { "Vertical sync", "垂直同期" },
      { "Keeps step with the display. Off shows frames as soon as they are ready, for the least delay.", "ディスプレイと同期します。オフにすると遅延が減ります。" }, { OFF, ON } },
    { SET_GRAPHICS, { "Text and buttons", "文字とボタン" },
      { "High definition replaces the game's small letters, icons and labels with newly drawn ones.", "文字、アイコン、ラベルを高解像度で描き直します。" },
      { { "Original", "オリジナル" }, { "High definition", "高解像度" } } },
    { SET_ASPECT, { "Picture shape", "画面の形" }, { "The PSP's screen is 480 by 272. Filling the window stretches it.", "PSPの画面は480×272です。「全体」は引き伸ばします。" },
      { { "PSP (30:17)", "PSP (30:17)" }, { "Fill the window", "ウィンドウ全体" } } },
    { SET_FULLSCREEN, { "Full screen", "フルスクリーン" }, { "F11 switches it at any time.", "F11キーでいつでも切り替えられます。" }, { OFF, ON } },
    { SET_SHOW_FPS, { "Frame counter", "フレームカウンター" }, { "Frames shown each second, and how many of them the game made.", "毎秒の表示フレーム数と、ゲーム本体のフレーム数を表示します。" }, { OFF, ON } },
};
static const option GENERAL[] = {
    { SET_LANGUAGE, { "Language", "言語 / Language" }, { "The language of the game and of this menu. F2 switches it at any time.", "ゲームとこのメニューの言語。F2キーでいつでも切り替えられます。" },
      { { "日本語", "日本語" }, { "English", "English" } } },
    { SET_ICONS, { "Button pictures", "ボタン表示" }, { "Which buttons the game shows. Automatic follows whatever you used last.", "ゲーム内のボタン表示。自動は最後に使った機器に合わせます。" },
      { { "Automatic", "自動" }, { "PlayStation", "PlayStation" }, { "Xbox", "Xbox" }, { "Nintendo", "Nintendo" }, { "Keyboard", "キーボード" } } },
    { SET_DISCORD, { "Discord status", "Discordステータス" }, { "Shows on Discord whether you are in the menus or in a song, with your progress and score.", "メニュー中か演奏中か、曲の進み具合とスコアをDiscordに表示します。" }, { OFF, ON } },
};
static const option DUMP = { SET_DUMP, { "Save the game's textures", "テクスチャを保存" }, { "For making mods: writes each texture the game shows to the folder \"textures\" beside \"mods\", under the name that replaces it.",
    "MOD制作用。表示されたテクスチャを「textures」フォルダに保存します。" }, { OFF, ON } };
enum { OPTIONS_G = sizeof GRAPHICS / sizeof *GRAPHICS, OPTIONS_N = sizeof GENERAL / sizeof *GENERAL };
enum { ACT_CLOSE = OPTIONS_N, ACT_QUIT, GENERAL_ROWS };

static const both BUTTON[IN_COUNT] = { { "Up", "上" }, { "Down", "下" }, { "Left", "左" }, { "Right", "右" }, { "Circle: confirm", "○ 決定" }, { "Cross: back", "× 戻る" },
    { "Square", "□" }, { "Triangle", "△" }, { "L", "L" }, { "R", "R" }, { "Start: pause", "START ポーズ" }, { "Select", "SELECT" }, { "This menu", "このメニュー" } };

static int g_open, g_tab, g_row, g_column, g_scroll, g_quit, g_dirty = 1;
static CGRect g_panel;                       /* in pixels of the window */
static double g_unit = 1;
static char g_notice[256];
static double g_notice_until;

int menu_is_open(void) { return g_open; }
int menu_quit(void) { return g_quit; }

void menu_toggle(void) {
    g_open = !g_open;
    g_dirty = 1;
    input_capture_stop();
}

void menu_notice(const char *english, const char *japanese) {
    snprintf(g_notice, sizeof g_notice, "%s", text_english() ? english : japanese);
    g_notice_until = CACurrentMediaTime() + 3;
}

static int rows(void) {
    switch (g_tab) {
    case TAB_GRAPHICS: return OPTIONS_G;
    case TAB_CONTROLS: return IN_COUNT + 1;
    case TAB_GENERAL: return GENERAL_ROWS;
    default: return mods_count() + 2;
    }
}

static const option *option_at(int row) {
    if (g_tab == TAB_GRAPHICS && row < OPTIONS_G) return &GRAPHICS[row];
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
        const int n = SETTINGS[o->which].count, v = settings_get(o->which) + by;
        settings_set(o->which, around ? (v + n) % n : v < 0 ? 0 : v >= n ? n - 1 : v);
    } else if (g_tab == TAB_CONTROLS) g_column = by > 0;
    else if (g_tab == TAB_MODS && g_row < mods_count()) mods_enable(g_row, !mods_info(g_row)->on);
}

static void choose(void) {
    if (option_at(g_row)) { change(1, 1); return; }
    if (g_tab == TAB_CONTROLS) {
        if (g_row < IN_COUNT) input_capture((input_button)g_row, g_column); else input_reset();
    } else if (g_tab == TAB_GENERAL) {
        if (g_row == ACT_CLOSE) menu_toggle(); else g_quit = 1;
    } else if (g_row < mods_count()) mods_enable(g_row, !mods_info(g_row)->on);
    else window_open_folder(mods_folder());
}

void menu_step(uint32_t held) {
    static uint32_t was = ~0u;
    static double next;
    static int capturing;
    const double now = CACurrentMediaTime();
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
    else if (press & input_bit(IN_CROSS)) menu_toggle();
    if (g_open && input_capturing()) capturing = 1;
    if (!g_open) was = ~0u;
}

void menu_wheel(float up) {
    if (!g_open || input_capturing() || !up) return;
    const int n = rows();
    g_row = up > 0 ? (g_row > 0 ? g_row - 1 : 0) : g_row < n - 1 ? g_row + 1 : n - 1;
    g_dirty = 1;
}

void menu_mouse(float x, float y, int pressed) {
    if (!g_open || input_capturing()) return;
    const double u = (x - g_panel.origin.x) / g_unit, v = (y - g_panel.origin.y) / g_unit;
    if (u < 0 || v < 0 || u >= PW || v >= PH) return;
    if (u < TABS_W) {
        const int tab = (int)((v - 76) / 46);
        if (pressed && v >= 76 && tab < TABS) { go_tab(tab); g_dirty = 1; }
        return;
    }
    const int row = (int)((v - TOP) / ROW_H) + g_scroll;
    if (v < TOP || row - g_scroll >= SHOWN || row >= rows()) return;
    const int column = u >= TABS_W + 485;
    if (row != g_row || (g_tab == TAB_CONTROLS && column != g_column)) { g_row = row; if (g_tab == TAB_CONTROLS) g_column = column; g_dirty = 1; }
    if (!pressed) return;
    if (option_at(row)) { if (u >= TABS_W + 300) change(u < TABS_W + 485 ? -1 : 1, 1); } else choose();
    g_dirty = 1;
}

/* ---- drawing it ---------------------------------------------------------------- */

typedef enum { AT_LEFT, AT_MIDDLE, AT_RIGHT } align;

static CGFloat put(CGContextRef c, NSString *s, CGFloat x, CGFloat base, CGFloat size, art_weight weight, uint32_t colour, align how, CGFloat most) {
    CGFloat w;
    CTFontRef font = art_font(weight, size);
    CGPathRef p = art_outline((__bridge CFStringRef)s, font, &w);
    CFRelease(font);
    const CGFloat k = most > 0 && w > most ? most / w : 1;
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, how == AT_LEFT ? x : how == AT_MIDDLE ? x - w * k / 2 : x - w * k, base);
    CGContextScaleCTM(c, k, 1);
    art_fill(c, p, colour);
    CGContextRestoreGState(c);
    CGPathRelease(p);
    return w * k;
}

/* Breaks a text in lines no wider than `most`. */
static void put_lines(CGContextRef c, NSString *s, CGFloat x, CGFloat base, CGFloat size, uint32_t colour, CGFloat most, int limit) {
    CTFontRef font = art_font(ART_MEDIUM, size);
    CFAttributedStringRef a = CFAttributedStringCreate(NULL, (__bridge CFStringRef)s, (CFDictionaryRef)@{ (id)kCTFontAttributeName: (__bridge id)font });
    CTTypesetterRef t = CTTypesetterCreateWithAttributedString(a);
    for (CFIndex at = 0; at < (CFIndex)s.length && limit--; base += size * 1.4) {
        const CFIndex n = CTTypesetterSuggestLineBreak(t, at, most);
        put(c, [s substringWithRange:NSMakeRange((NSUInteger)at, (NSUInteger)n)], x, base, size, ART_MEDIUM, colour, AT_LEFT, most);
        at += n;
    }
    CFRelease(t);
    CFRelease(a);
    CFRelease(font);
}

static void box(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h, CGFloat r, uint32_t colour) {
    CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), r, r, NULL);
    art_fill(c, p, colour);
    CGPathRelease(p);
}

static void arrow(CGContextRef c, CGFloat x, CGFloat y, int right, uint32_t colour) {
    CGMutablePathRef p = CGPathCreateMutable();
    const CGFloat d = right ? 5 : -5;
    CGPathMoveToPoint(p, NULL, x - d, y - 6);
    CGPathAddLineToPoint(p, NULL, x + d, y);
    CGPathAddLineToPoint(p, NULL, x - d, y + 6);
    CGPathCloseSubpath(p);
    art_fill(c, p, colour);
    CGPathRelease(p);
}

static void draw_row(CGContextRef c, int row, CGFloat y) {
    const int here = row == g_row;
    const CGFloat x = TABS_W + 18, right = PW - 22, base = y + 21, middle = TABS_W + 485;
    if (here) box(c, TABS_W + 8, y + 1, PW - TABS_W - 18, ROW_H - 2, 9, PALE_GREEN);
    const uint32_t ink = here ? RGBA(34, 96, 30, 255) : INK;
    const art_weight weight = here ? ART_BOLD : ART_MEDIUM;
    const option *o = option_at(row);
    if (o) {
        const int v = settings_get(o->which), n = SETTINGS[o->which].count;
        put(c, say(o->name), x, base, 16, weight, ink, AT_LEFT, 280);
        put(c, say(o->choice[v]), middle, base, 16, ART_BOLD, v ? GREEN : SOFT, AT_MIDDLE, 300);
        if (here) { arrow(c, TABS_W + 316, y + ROW_H / 2.0, 0, v > 0 ? ORANGE : LINE); arrow(c, right - 12, y + ROW_H / 2.0, 1, v < n - 1 ? ORANGE : LINE); }
    } else if (g_tab == TAB_CONTROLS && row < IN_COUNT) {
        put(c, say(BUTTON[row]), x, base, 16, weight, ink, AT_LEFT, 220);
        for (int pad = 0; pad < 2; pad++) {
            const CGFloat cx = TABS_W + (pad ? 570 : 370);
            const int chosen = here && g_column == pad;
            if (chosen) box(c, cx - 92, y + 2.5, 184, ROW_H - 5, 8, input_capturing() ? ORANGE : LIME);
            if (chosen && input_capturing()) { put(c, say((both){ "Press a button…", "ボタンを押す…" }), cx, base, 14, ART_BOLD, WHITE, AT_MIDDLE, 176); continue; }
            const input_sign s = input_binding((input_button)row, pad);
            const input_kind_t kind = pad ? input_pad_kind() : KIND_KEYBOARD;
            const CGFloat half = s.symbol == SIGN_TEXT && (strlen(s.text) > 2 || row == IN_L || row == IN_R || row == IN_START || row == IN_SELECT || row == IN_MENU) ? 24 : 12;
            /* Round for the four buttons of a face, like a tab for the rest. */
            const input_button like = half > 12 && pad ? IN_START : (input_button)(row == IN_MENU ? IN_START : row);
            art_button(c, &s, kind, like, cx - half, y + 4, cx + half, y + ROW_H - 4);
        }
    } else if (g_tab == TAB_CONTROLS) {
        put(c, say((both){ "Reset all buttons", "ボタン設定を初期化" }), x, base, 16, weight, here ? ORANGE : INK, AT_LEFT, 400);
    } else if (g_tab == TAB_GENERAL) {
        put(c, say(row == ACT_CLOSE ? (both){ "Back to the game", "ゲームに戻る" } : (both){ "Quit", "終了" }), x, base, 16, weight, here ? ORANGE : INK, AT_LEFT, 400);
    } else if (row < mods_count()) {
        const mod_info *m = mods_info(row);
        put(c, @(m->name) ?: @"?", x, base, 16, weight, ink, AT_LEFT, 420);
        box(c, right - 62, y + 5, 50, ROW_H - 10, 10, m->on ? GREEN : LINE);
        put(c, say(m->on ? ON : OFF), right - 37, base - 1, 13, ART_BOLD, m->on ? WHITE : SOFT, AT_MIDDLE, 44);
    } else put(c, say((both){ "Open the mods folder", "MODフォルダを開く" }), x, base, 16, weight, here ? ORANGE : INK, AT_LEFT, 400);
}

static NSString *help(void) {
    const option *o = option_at(g_row);
    if (o && o->which == SET_DISCORD) return [NSString stringWithFormat:@"%@ %s", say(o->help), discord_status(text_english())];
    if (o && o->which == SET_FPS) return [NSString stringWithFormat:text_english() ? @"%@ Yours: %.0f Hz." : @"%@ 現在: %.0f Hz", say(o->help), window_refresh()];
    if (o) return say(o->help);
    if (g_tab == TAB_CONTROLS) {
        if (input_capturing()) return say(g_column ? (both){ "Press the controller's button, or Esc to leave it as it is.", "コントローラーのボタンを押してください。Escで取り消し。" }
                                                   : (both){ "Press the key.", "キーを押してください。" });
        NSString *pad = *input_pad_name() ? @(input_pad_name()) : say((both){ "none connected", "未接続" });
        return [NSString stringWithFormat:text_english() ? @"Left the keyboard, right the controller (%@). Confirm, then press the new button; two that clash swap places."
                                                         : @"左がキーボード、右がコントローラー（%@）です。決定してから新しいボタンを押します。", pad];
    }
    if (g_tab == TAB_MODS) {
        if (g_row > mods_count()) return mods_count() ? say((both){ "Put mods here, each in a folder of its own. New ones are found when the game starts.", "MODは1つずつフォルダに入れてここに置きます。次回起動時に読み込まれます。" })
                                                       : say((both){ "No mods yet. Put each in a folder of its own here, then start the game again.", "MODはまだありません。フォルダごとここに置いて再起動してください。" });
        const mod_info *m = mods_info(g_row);
        NSString *what = [NSString stringWithFormat:text_english() ? @"Files: %d, songs: %d, textures: %d." : @"ファイル %d、曲 %d、テクスチャ %d。", m->files, m->songs, m->pictures];
        return [NSString stringWithFormat:@"%@ %@%@", @(m->about) ?: @"", what,
                mods_need_restart() ? say((both){ " Start the game again to apply the change.", " 変更は再起動後に反映されます。" }) : @""];
    }
    return @"";
}

static void draw_panel(CGContextRef c) {
    static const both TAB[TABS] = { { "Graphics", "グラフィック" }, { "Controls", "操作" }, { "General", "一般" }, { "Mods", "MOD" } };
    CGContextSaveGState(c);
    CGPathRef whole = CGPathCreateWithRoundedRect(CGRectMake(0, 0, PW, PH), 20, 20, NULL);
    CGContextAddPath(c, whole);
    CGContextClip(c);
    box(c, 0, 0, PW, PH, 0, PAPER);
    box(c, 0, 0, TABS_W, PH, 0, GREEN);
    put(c, say((both){ "Settings", "設定" }), 24, 46, 25, ART_HEAVY, WHITE, AT_LEFT, 150);
    for (int i = 0; i < TABS; i++) {
        const CGFloat y = 76 + i * 46;
        if (i == g_tab) box(c, 12, y, TABS_W + 20, 40, 12, PAPER);
        put(c, say(TAB[i]), 28, y + 26, 17, ART_BOLD, i == g_tab ? GREEN : WHITE, AT_LEFT, 150);
    }
    put_lines(c, @(window_renderer()), 20, PH - 34, 11.5, RGBA(255, 255, 255, 210), TABS_W - 32, 2);

    put(c, say(TAB[g_tab]), TABS_W + 18, 44, 22, ART_HEAVY, INK, AT_LEFT, 300);
    if (g_tab == TAB_CONTROLS) {
        put(c, say((both){ "Keyboard", "キーボード" }), TABS_W + 370, 46, 14, ART_BOLD, SOFT, AT_MIDDLE, 180);
        put(c, say((both){ "Controller", "コントローラー" }), TABS_W + 570, 46, 14, ART_BOLD, SOFT, AT_MIDDLE, 180);
    }
    const int n = rows();
    if (g_row < g_scroll) g_scroll = g_row;
    if (g_row >= g_scroll + SHOWN) g_scroll = g_row - SHOWN + 1;
    for (int i = 0; i < SHOWN && i + g_scroll < n; i++) draw_row(c, i + g_scroll, TOP + i * ROW_H);
    if (n > SHOWN) {
        const CGFloat all = SHOWN * ROW_H - 8, part = all * SHOWN / n;
        box(c, PW - 8, TOP + 4, 4, all, 2, LINE);
        box(c, PW - 8, TOP + 4 + (all - part) * g_scroll / (n - SHOWN), 4, part, 2, GREEN);
    }
    box(c, TABS_W + 18, HELP_Y - 4, PW - TABS_W - 36, 1, 0, LINE);
    put_lines(c, help(), TABS_W + 18, HELP_Y + 16, 13.5, SOFT, PW - TABS_W - 40, 2);

    /* The buttons to use, as the device in use has them. */
    static const struct { input_button b; both does; } HINT[] = { { IN_L, { "", "" } }, { IN_R, { "Section", "項目切替" } }, { IN_CIRCLE, { "Choose", "決定" } }, { IN_CROSS, { "Close", "閉じる" } } };
    CGFloat x = TABS_W + 18;
    for (size_t i = 0; i < sizeof HINT / sizeof *HINT; i++) {
        const input_sign s = input_sign_of(HINT[i].b);
        const CGFloat w = HINT[i].b == IN_L || HINT[i].b == IN_R || (s.symbol == SIGN_TEXT && strlen(s.text) > 2) ? 34 : 22;
        art_button(c, &s, input_kind(), HINT[i].b, x, PH - 34, x + w, PH - 12);
        x += w + 6;
        if (*HINT[i].does.en) x += put(c, say(HINT[i].does), x, PH - 18, 14, ART_BOLD, INK, AT_LEFT, 0) + 22;
    }
    CGPathRelease(whole);
    CGContextRestoreGState(c);
}

/* A short text on a dark plate, at the size of its letters. */
static void plate(int slot, NSString *s, int w, int h, int foot) {
    const double k = h / 544.0;
    CTFontRef font = art_font(ART_BOLD, 15);
    CGFloat wide;
    CGPathRelease(art_outline((__bridge CFStringRef)s, font, &wide));
    CFRelease(font);
    const int uw = (int)ceil(wide) + 28, uh = 28, pw = (int)(uw * k), ph = (int)(uh * k);
    uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
    CGContextRef c = px ? art_canvas(px, uw, uh, k, 1) : NULL;
    if (c) {
        box(c, 0, 0, uw, uh, uh / 2.0, RGBA(20, 28, 20, 200));
        put(c, s, uw / 2.0, 19.5, 15, ART_BOLD, WHITE, AT_MIDDLE, 0);
        CGContextRelease(c);
        window_overlay(slot, px, foot ? (w - pw) / 2 : (int)(10 * k), foot ? h - ph - (int)(18 * k) : (int)(10 * k), pw, ph);
    }
    free(px);
}

void menu_draw(int w, int h) {
    static int was_w, was_h, noticed, counting;
    static unsigned settings, inputs;
    static double counted;
    static char shown[256];
    const double now = CACurrentMediaTime();
    const int resized = w != was_w || h != was_h;
    was_w = w;
    was_h = h;
    if (settings != settings_changes() || inputs != input_changes()) { settings = settings_changes(); inputs = input_changes(); g_dirty = 1; }
    @autoreleasepool {
        const int note = now < g_notice_until;
        if (note && (!noticed || resized || strcmp(shown, g_notice))) { snprintf(shown, sizeof shown, "%s", g_notice); plate(OVERLAY_NOTE, @(shown), w, h, 1); }
        if (!note && noticed) window_overlay(OVERLAY_NOTE, NULL, 0, 0, 0, 0);
        noticed = note;

        const int count = settings_get(SET_SHOW_FPS);
        if (count && (!counting || resized || now - counted >= 0.5)) {
            float drawn = 0, made = 0;
#ifdef __APPLE__
            render_rate(&drawn, &made);
#endif
            plate(OVERLAY_FPS, [NSString stringWithFormat:@"%.0f fps  (%.0f)", drawn, made], w, h, 0);
            counted = now;
        }
        if (!count && counting) window_overlay(OVERLAY_FPS, NULL, 0, 0, 0, 0);
        counting = count;

        if (!g_dirty && !(g_open && resized)) return;
        g_dirty = 0;
        if (!g_open) { window_overlay(OVERLAY_MENU, NULL, 0, 0, 0, 0); return; }
        g_unit = fmin(h / 544.0, w / 960.0);
        const int pw = (int)(PW * g_unit), ph = (int)(PH * g_unit);
        uint32_t *px = calloc((size_t)pw * (size_t)ph, 4);
        CGContextRef c = px ? art_canvas(px, PW, PH, g_unit, 1) : NULL;
        if (c) {
            draw_panel(c);
            CGContextRelease(c);
            g_panel = CGRectMake((w - pw) / 2, (h - ph) / 2, pw, ph);
            window_overlay(OVERLAY_MENU, px, (int)g_panel.origin.x, (int)g_panel.origin.y, pw, ph);
        }
        free(px);
    }
}
