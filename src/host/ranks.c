/* See ranks.h. */
#include "ranks.h"
#include "dialog.h"
#include "look.h"
#include "match.h"
#include "menu.h"
#include "name.h"
#include "render.h"
#include "scores.h"
#include "settings.h"
#include "song.h"
#include "stage.h"
#include "text.h"
#include "versus.h"
#include "window.h"
#include "../port/port.h"

#include <stdatomic.h>
#include <string.h>

/* In units, from the left and top of the middle 960 by 544. */
enum { LIST_X = 36, TOP_Y = 62, LIST_W = 352, PANEL_H = 416, SONG_Y = TOP_Y + 12, SONG_H = 33, SHOWN = 12,
       SIDE_X = 404, SIDE_W = 520, LEVELS_Y = TOP_Y + 12, LEVEL_W = 123, HEAD_Y = TOP_Y + 78, ROW_Y = TOP_Y + 88, ROW_H = 28, ROWS = 10, MINE_Y = TOP_Y + 378 };
#define REST 0.25               /* on a song, until its ranking is asked for */

static const both LEVEL[5] = { { "", "" }, { "Easy", "かんたん" }, { "Normal", "ふつう" }, { "Hard", "むずかしい" }, { "Expert", "エキスパート" } };
/* The game's words for the result; the last one is a score out of a saved game, which does not tell. */
static const both GRADE[5] = { { "Perfect", "パーフェクト" }, { "Full combo", "フルコンボ" }, { "Excellent", "エクセレント" }, { "Clear", "クリア" }, { "", "" } };

static atomic_int g_open, g_asked, g_dirty = 1;
static int g_row, g_scroll, g_level = 2, g_from, g_songs;
static double g_moved;                  /* when the choice changed; 0 once its ranking is asked for */
static look_page g_page;

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

int  ranks_is_open(void) { return atomic_load(&g_open); }
void ranks_open(void) { atomic_store(&g_dirty, 1); atomic_store(&g_open, 1); g_moved = 1e-9; }
static void leave(void) { atomic_store(&g_open, 0); atomic_store(&g_dirty, 1); }

static uint32_t key_at(int row, char *title, int size) {
    char artist[VERSUS_TITLE];
    const int number = song_number(row);
    if (!number || !song_title(number, title, artist, size)) return 0;
    const uint32_t key = match_key(number, title);
    if (text_english()) text_translated(title, size);
    return key;
}

/* ---- the options: a dialog, looked after by the game's thread ------------------------------ */

enum { NOTHING, OPTIONS, NAMING, FORGETTING };

static void ask(const char *title, const char *text, const char *a, const char *b, const char *c, int first) {
    dialog d = { .first = first };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, "%s", text);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", a);
    snprintf(d.choice[1], sizeof d.choice[1], "%s", b);
    snprintf(d.choice[2], sizeof d.choice[2], "%s", c);
    dialog_open(&d);
}

static void ask_options(void) {
    char name[VERSUS_NAME], text[512];
    const int on = settings_get(SET_SCORES), left = scores_waiting();
    versus_own_name(name, sizeof name);
    snprintf(text, sizeof text, say("Your best scores are %s.\nYour name: %s\nWaiting to be sent: %d", "ベストスコアの送信：%s\nあなたの名前：%s\n未送信のスコア：%d"),
             on ? say("sent to the ranking", "オン") : say("not sent", "オフ"), name, left);
    ask(say("Your scores", "あなたのスコア"), text, on ? say("Stop sending", "送信しない") : say("Send my scores", "送信する"), say("Change name", "名前を変更"), say("Delete my scores", "スコアを削除"), 0);
}

void ranks_frame(void) {
    static int was, step;
    const int open = ranks_is_open();
    if (was && !open) stage_show_menu();
    was = open;
    if (step == NOTHING) { if (atomic_exchange(&g_asked, 0) && open) { ask_options(); step = OPTIONS; } return; }
    if (step == NAMING) { if (name_asked()) { ask_options(); step = OPTIONS; } return; }
    const int a = dialog_answer();
    if (a == DIALOG_WAITING && dialog_is_open()) return;
    if (step == OPTIONS && a == 1) { name_ask(); step = NAMING; return; }
    if (step == OPTIONS && a == 2) {
        ask(say("Delete my scores", "スコアを削除"), say("Delete your name and all your scores from the server?\nThis cannot be undone. Your saved game stays as it is.", "サーバーからあなたの名前とすべてのスコアを削除しますか？\nこの操作は取り消せません。セーブデータは変わりません。"),
            say("Delete", "削除する"), say("Cancel", "キャンセル"), "", 1);
        step = FORGETTING;
        return;
    }
    if (step == OPTIONS && a == 0) { settings_set(SET_SCORES, !settings_get(SET_SCORES)); settings_set_text("scores_asked", "1"); }
    if (step == FORGETTING && a == 0) scores_forget();
    step = NOTHING;
}

/* ---- using it ---------------------------------------------------------------------------- */

static void moved(void) { g_from = 0; g_moved = now_seconds(); atomic_store(&g_dirty, 1); }
static void by(int rows) {
    const int n = g_songs, to = g_row + rows;
    if (!n) return;
    g_row = rows == 1 || rows == -1 ? (to + n) % n : to < 0 ? 0 : to >= n ? n - 1 : to;
    moved();
}
static void turn(int rows) { g_from = g_from + rows < 0 ? 0 : g_from + rows; atomic_store(&g_dirty, 1); }       /* draw_page knows the end */
static void to_level(int l) { if (l >= 1 && l <= 4 && l != g_level) { g_level = l; moved(); } }

void ranks_step(uint32_t held) {
    static uint32_t was = ~0u;
    static double next;
    if (held == ~0u || !ranks_is_open()) { was = ~0u; return; }
    const uint32_t again = input_bit(IN_UP) | input_bit(IN_DOWN) | input_bit(IN_L) | input_bit(IN_R);
    const double now = now_seconds();
    uint32_t press = held & ~was;
    if (press) next = now + 0.38;
    else if (held && now >= next) { press = held & again; next = now + 0.08; }
    was = held;
    if (press & input_bit(IN_UP)) by(-1);
    if (press & input_bit(IN_DOWN)) by(1);
    if (press & input_bit(IN_LEFT)) to_level(g_level - 1);
    if (press & input_bit(IN_RIGHT)) to_level(g_level + 1);
    if (press & input_bit(IN_L)) turn(-ROWS);
    if (press & input_bit(IN_R)) turn(ROWS);
    if (press & input_bit(IN_SQUARE)) atomic_store(&g_asked, 1);
    if (press & input_bit(IN_CIRCLE)) { char t[VERSUS_TITLE]; const uint32_t key = key_at(g_row, t, sizeof t); if (key) scores_want(key, g_level, 1); g_moved = 0; }
    else if (press & input_bit(IN_CROSS)) { leave(); was = ~0u; }
}

static float g_pointer;                 /* the wheel turns what the mouse is over */
void ranks_wheel(float up) { if (up) { if (g_pointer >= SIDE_X) turn(up > 0 ? -1 : 1); else if (up > 0 ? g_row > 0 : g_row < g_songs - 1) by(up > 0 ? -1 : 1); } }

static int over(double u, double v, double x, double y, double w, double h) { return u >= x && v >= y && u < x + w && v < y + h; }

void ranks_mouse(float x, float y, int pressed) {
    if (!g_page.unit) return;
    const double u = (x - g_page.x) / g_page.unit - (g_page.w - 960) / 2, v = (y - g_page.y) / g_page.unit - (g_page.h - 544) / 2, right = g_page.w - (x - g_page.x) / g_page.unit;
    g_pointer = (float)u;
    if (!pressed) return;
    if ((y - g_page.y) / g_page.unit < LOOK_BAR_H) { if (right < 100) { leave(); input_let_go(); } else if (right < 250) atomic_store(&g_asked, 1); return; }
    const int row = (int)((v - SONG_Y) / SONG_H) + g_scroll;
    if (over(u, v, LIST_X, SONG_Y, LIST_W, SHOWN * SONG_H) && row < g_songs && row != g_row) { g_row = row; moved(); }
    for (int l = 1; l <= 4; l++) if (over(u, v, SIDE_X + 14 + (l - 1) * LEVEL_W, LEVELS_Y - 4, LEVEL_W - 6, 38)) to_level(l);
}

/* ---- drawing it ----------------------------------------------------------------------------- */

static const char *number(int n) {
    char *s = str("%d", n), *out = str("%*s", 16, "");
    int k = 16, digits = 0;
    for (int i = (int)strlen(s); i--; ) { if (digits && digits % 3 == 0) out[--k] = ','; out[--k] = s[i]; digits++; }
    return out + k;
}

static void bar(CGContextRef c, CGFloat x, CGFloat y, CGFloat h, int from, int shown, int all) {
    if (all <= shown) return;
    const CGFloat part = h * shown / all;
    box(c, x, y, 6, h, 3, LOOK_GREY);
    box(c, x, y + (h - part) * from / (all - shown), 6, part, 3, LOOK_PALE);
}

static void draw_ranking(CGContextRef c) {
    static top_list t;
    char url[SCORES_URL];
    const CGFloat x = SIDE_X + 14, end = SIDE_X + SIDE_W - 26, middle = SIDE_X + SIDE_W / 2.0;
    scores_top(&t);
    scores_server(url);
    look_panel(c, SIDE_X, TOP_Y, SIDE_W, PANEL_H);
    for (int l = 1; l <= 4; l++) look_name(c, look_say(LEVEL[l]), x + (l - 1) * LEVEL_W, LEVELS_Y, LEVEL_W - 6, 30, l == g_level);
    put(c, say("Rank", "順位"), x + 44, HEAD_Y, 13, ART_BOLD, LOOK_PALE, AT_RIGHT, 0);
    put(c, say("Player", "プレイヤー"), x + 62, HEAD_Y, 13, ART_BOLD, LOOK_PALE, AT_LEFT, 0);
    put(c, say("Score", "スコア"), x + 324, HEAD_Y, 13, ART_BOLD, LOOK_PALE, AT_RIGHT, 0);
    put(c, say("Combo", "コンボ"), x + 386, HEAD_Y, 13, ART_BOLD, LOOK_PALE, AT_RIGHT, 0);
    look_line(c, x, HEAD_Y + 6, SIDE_W - 28);
    const char *what = NULL;
    if (!*url) what = say("This program knows no ranking server yet.\nEnter one under Settings, General.", "ランキングサーバーが設定されていません。\nシステム設定の「一般」で入力してください。");
    else if (t.state == TOP_FAILED) what = say("The ranking server cannot be reached.\nCheck the connection, then confirm to try again.", "ランキングサーバーに接続できません。\n接続を確認してから決定ボタンでもう一度試してください。");
    else if (t.state != TOP_THERE || g_moved > 0) what = say("Loading…", "読み込み中…");
    else if (!t.rows) what = say("Nobody has a score here yet.\nBe the first!", "まだスコアがありません。\n最初のプレイヤーになりましょう！");
    if (what) {
        const char *line, *rest = what;
        for (int i = 0; (line = str_cut(&rest, "\n")); i++) put(c, line, middle, ROW_Y + 110 + i * 28, 18, ART_MEDIUM, WHITE, AT_MIDDLE, SIDE_W - 40);
    } else {
        if (g_from > t.rows - ROWS) g_from = t.rows > ROWS ? t.rows - ROWS : 0;
        for (int i = g_from; i < t.rows && i < g_from + ROWS; i++) {
            const top_row *r = &t.row[i];
            const CGFloat y = ROW_Y + (i - g_from) * ROW_H, base = y + 20;
            const uint32_t colour = r->mine ? LOOK_YELLOW : WHITE;
            if (r->mine) box(c, x, y + 1, SIDE_W - 44, ROW_H - 2, 6, RGBA(255, 255, 255, 56));
            put(c, str("%d", r->rank), x + 44, base, 18, r->rank <= 3 ? ART_HEAVY : ART_BOLD, r->rank <= 3 ? LOOK_YELLOW : colour, AT_RIGHT, 40);
            put(c, r->name, x + 62, base, 17, ART_BOLD, colour, AT_LEFT, 170);
            put(c, number(r->score), x + 324, base, 18, ART_BOLD, colour, AT_RIGHT, 90);
            put(c, str("%d", r->combo), x + 386, base, 15, ART_MEDIUM, colour, AT_RIGHT, 56);
            put(c, look_say(GRADE[r->grade >= 0 && r->grade < 5 ? r->grade : 4]), x + 396, base, 13, ART_BOLD, r->grade < 2 ? LOOK_YELLOW : LOOK_PALE, AT_LEFT, end - x - 400);
        }
        bar(c, SIDE_X + SIDE_W - 16, ROW_Y, ROWS * ROW_H, g_from, ROWS, t.rows);
    }
    look_line(c, x, MINE_Y, SIDE_W - 28);
    const char *mine = "";
    if (*url && !what && t.rank) mine = str(say("Your rank: %d of %d, with %s", "あなたの順位：%d位／%d人中　%s"), t.rank, t.players, number(t.score));
    else if (*url && !settings_get(SET_SCORES)) mine = say("Your scores are not sent. Press the button for Options to change that.", "スコアの送信はオフです。「設定」ボタンで変更できます。");
    else if (*url && t.state == TOP_THERE && !what) mine = say("Clear this song by yourself to be in its ranking.", "ひとりでこの曲をクリアするとランキングに登録されます。");
    put(c, mine, middle, MINE_Y + 25, 16, ART_BOLD, !what && t.rank ? LOOK_YELLOW : WHITE, AT_MIDDLE, SIDE_W - 40);
}

static void draw_page(CGContextRef c, const look_page *g) {
    static const look_hint HINT[] = { { IN_LEFT, IN_RIGHT, { "Difficulty", "難易度" } }, { IN_L, IN_R, { "Turn", "ページ" } }, { IN_SQUARE, IN_COUNT, { "Options", "設定" } }, { IN_CROSS, IN_COUNT, { "Back", "戻る" } }, { IN_COUNT, IN_COUNT, { "", "" } } };
    look_lamps(c, g->w, g->h, RGBA(167, 206, 88, 255));
    look_bar(c, g->w, say("Ranking", "ランキング"), HINT);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, (g->w - 960) / 2, (g->h - 544) / 2);
    for (g_songs = 0; song_number(g_songs); ) g_songs++;
    if (g_row >= g_songs) g_row = g_songs ? g_songs - 1 : 0;
    if (g_row < g_scroll) g_scroll = g_row;
    if (g_row >= g_scroll + SHOWN) g_scroll = g_row - SHOWN + 1;
    look_panel(c, LIST_X, TOP_Y, LIST_W, PANEL_H);
    for (int i = g_scroll; i < g_songs && i < g_scroll + SHOWN; i++) {
        char title[VERSUS_TITLE] = "?";
        key_at(i, title, sizeof title);
        look_name(c, title, LIST_X + 14, SONG_Y + (i - g_scroll) * SONG_H + 2, LIST_W - 40, SONG_H - 6, i == g_row);
    }
    bar(c, LIST_X + LIST_W - 16, SONG_Y, SHOWN * SONG_H - 4, g_scroll, SHOWN, g_songs);
    draw_ranking(c);
    CGContextRestoreGState(c);
}

void ranks_draw(int w, int h) {
    static int was_w, was_h, shown, english;
    static unsigned seen, inputs, settings;
    const int open = ranks_is_open();
    if (!open) { if (shown) window_overlay(OVERLAY_RANKS, NULL, 0, 0, 0, 0); shown = 0; return; }
    if (g_moved > 0 && now_seconds() - g_moved > REST) {
        char title[VERSUS_TITLE], url[SCORES_URL];
        const uint32_t key = key_at(g_row, title, sizeof title);
        scores_server(url);
        g_moved = 0;
        if (key && *url) scores_want(key, g_level, 0);
        atomic_store(&g_dirty, 1);
    }
    if (shown && seen != scores_changes()) {        /* what was sent may have changed it */
        static top_list t;
        scores_top(&t);
        if (t.state == TOP_NOTHING && !(g_moved > 0)) g_moved = now_seconds() - REST;
    }
    if (shown && !atomic_exchange(&g_dirty, 0) && w == was_w && h == was_h && seen == scores_changes() && inputs == input_changes() && settings == settings_changes() && english == text_english()) return;
    seen = scores_changes();
    inputs = input_changes();
    settings = settings_changes();
    english = text_english();
    was_w = w;
    was_h = h;
    shown = 1;
    void *pool = pool_in();
    look_canvas k;
    g_page = look_whole(w, h);
    if (look_begin(&k, g_page.unit, g_page.w, g_page.h)) { draw_page(k.c, &g_page); look_end(&k, OVERLAY_RANKS, g_page.x, g_page.y); }
    pool_out(pool);
}
