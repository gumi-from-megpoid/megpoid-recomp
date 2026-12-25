#include "lobby.h"
#include "bars.h"
#include "look.h"
#include "render.h"
#include "text.h"
#include "versus.h"
#include "window.h"
#include "../port/port.h"

#include <stdio.h>
#include <string.h>

/* In units, from the left and top of the middle 960 by 544. */
enum { LIST_X = 36, LIST_Y = 62, LIST_W = 548, PANEL_H = 416, SONG_Y = LIST_Y + 12, SONG_H = 33, SHOWN = 9, LEVELS_Y = LIST_Y + 364,
       SIDE_X = 600, SIDE_W = 324, PLAYER_H = 100 };

static const uint32_t OF[MATCH_PLAYERS] = { RGBA(240, 70, 90, 255), RGBA(40, 130, 240, 255), RGBA(120, 60, 210, 255), RGBA(20, 160, 130, 255) };
static const both LEVEL[5] = { { "", "" }, { "Easy", "かんたん" }, { "Normal", "ふつう" }, { "Hard", "むずかしい" }, { "Expert", "エキスパート" } };

static int g_row, g_scroll, g_level = 2, g_scores, g_scores_at, g_dirty = 1;
static look_page g_page;

static versus_screen at(void) { versus_view v; versus_see(&v); return v.screen; }
int lobby_is_open(void) { const versus_screen s = at(); return s != VERSUS_OFF && s != VERSUS_SONG; }

static const char *title_of(uint32_t key) {
    static char t[VERSUS_TITLE];
    const versus_song *s = versus_song_of(key);
    if (!s) return "?";
    snprintf(t, sizeof t, "%s", s->title);
    if (text_english()) text_translated(t, sizeof t);
    return t;
}

/* 1,234,567 */
static const char *number(uint32_t n) {
    char *s = str("%u", n), *out = str("%*s", 16, "");
    int k = 16, digits = 0;
    for (int i = (int)strlen(s); i--; ) { if (digits && digits % 3 == 0) out[--k] = ','; out[--k] = s[i]; digits++; }
    return out + k;
}

/* ---- using it ---------------------------------------------------------------- */

static void vote(const versus_view *v) {
    const versus_song *s = versus_song_at(g_row);
    if (!s) return;
    const match_vote mine = v->vote[v->me], now = { s->key, g_level };
    versus_vote(mine.song == now.song && mine.level == now.level ? (match_vote){ 0, 0 } : now);
}

static void by(int rows) {
    if (g_scores) { g_scores_at = g_scores_at + rows < 0 ? 0 : g_scores_at + rows; return; }
    const int n = versus_songs();
    if (n) g_row = rows == 1 || rows == -1 ? (g_row + n + rows) % n : g_row + rows < 0 ? 0 : g_row + rows >= n ? n - 1 : g_row + rows;
}

#define REST 2.5            /* seconds a result is there before a button does anything */
void lobby_step(uint32_t held) {
    static uint32_t was = ~0u;
    static double next, since;
    static int stage;
    if (held == ~0u) { was = ~0u; return; }
    versus_view v;
    versus_see(&v);
    const double now = now_seconds();
    /* Whoever still taps to the song is not to miss who has won. */
    const int result = v.screen == VERSUS_RESULT ? 1 + !!v.over : 0;
    if (result != stage) { stage = result; since = now; }
    if (result && now - since < REST) { was = held; return; }
    uint32_t press = held & ~was;
    if (press) next = now + 0.38;
    else if (held && now >= next) { press = held & (input_bit(IN_UP) | input_bit(IN_DOWN)); next = now + 0.08; }
    was = held;
    if (!press) return;
    g_dirty = 1;
    switch (v.screen) {
    case VERSUS_LOBBY:
        if (press & input_bit(IN_SQUARE)) { g_scores = !g_scores; g_scores_at = 0; }
        if (press & input_bit(IN_UP)) by(-1);
        if (press & input_bit(IN_DOWN)) by(1);
        if (press & input_bit(IN_L)) by(-SHOWN);
        if (press & input_bit(IN_R)) by(SHOWN);
        if (press & input_bit(IN_CROSS)) { if (g_scores) g_scores = 0; else versus_ask_leave(); break; }
        if (g_scores) break;
        if (press & input_bit(IN_LEFT) && g_level > 1) g_level--;
        if (press & input_bit(IN_RIGHT) && g_level < 4) g_level++;
        if (press & input_bit(IN_CIRCLE)) vote(&v);
        if (press & input_bit(IN_START) && v.me == 0) versus_start();
        break;
    case VERSUS_RESULT:
        if (press & input_bit(IN_CIRCLE)) { g_scores = 0; versus_next(); }
        else if (press & input_bit(IN_CROSS)) versus_ask_leave();
        break;
    case VERSUS_COMING:
        if (press & input_bit(IN_CROSS)) versus_ask_leave();
        break;
    case VERSUS_SONG:
        if (press & input_bit(IN_START)) versus_ask_leave();
        break;
    default: break;
    }
}

void lobby_wheel(float up) { if (at() == VERSUS_LOBBY && up) { const int n = versus_songs(); if (g_scores || (up > 0 ? g_row > 0 : g_row < n - 1)) by(up > 0 ? -1 : 1); g_dirty = 1; } }

static int over(double u, double w, double x, double y, double wide, double high) { return u >= x && w >= y && u < x + wide && w < y + high; }

void lobby_mouse(float x, float y, int pressed) {
    if (!pressed || !lobby_is_open() || !g_page.unit) return;
    versus_view v;
    versus_see(&v);
    const double u = (x - g_page.x) / g_page.unit - (g_page.w - 960) / 2, w = (y - g_page.y) / g_page.unit - (g_page.h - 544) / 2;
    g_dirty = 1;
    if ((y - g_page.y) / g_page.unit < LOOK_BAR_H && (x - g_page.x) / g_page.unit > g_page.w - 110) { if (g_scores) g_scores = 0; else versus_ask_leave(); return; }
    if (v.screen == VERSUS_RESULT) { versus_next(); return; }
    if (v.screen != VERSUS_LOBBY || g_scores) return;
    const int row = (int)((w - SONG_Y) / SONG_H) + g_scroll;
    if (over(u, w, LIST_X, SONG_Y, LIST_W, SHOWN * SONG_H) && row < versus_songs()) { if (row == g_row) vote(&v); g_row = row; }
    for (int l = 1; l <= 4; l++) if (over(u, w, LIST_X + 14 + (l - 1) * 131, LEVELS_Y - 4, 126, 40)) g_level = l;
    if (over(u, w, SIDE_X, LIST_Y, SIDE_W, PANEL_H)) g_scores = 1;
}

/* ---- parts --------------------------------------------------------------------- */

static void crown(CGContextRef c, CGFloat x, CGFloat y, CGFloat w) {
    static const CGFloat AT[][2] = { { 0, 0.2 }, { 0.27, 0.5 }, { 0.5, 0.05 }, { 0.73, 0.5 }, { 1, 0.2 }, { 0.88, 0.85 }, { 0.12, 0.85 } };
    CGMutablePathRef p = CGPathCreateMutable();
    for (int i = 0; i < 7; i++) if (i) CGPathAddLineToPoint(p, NULL, x + AT[i][0] * w, y + AT[i][1] * w); else CGPathMoveToPoint(p, NULL, x + AT[i][0] * w, y + AT[i][1] * w);
    CGPathCloseSubpath(p);
    CGContextAddPath(c, p);
    cg_stroke_colour(c, RGBA(150, 84, 0, 255));
    CGContextSetLineWidth(c, w * 0.1);
    CGContextStrokePath(c);
    art_fill(c, p, RGBA(255, 214, 40, 255));
    CGPathRelease(p);
}

static void badge(CGContextRef c, int player, CGFloat x, CGFloat y, CGFloat size) {
    box(c, x, y, size, size, size / 2, WHITE);
    box(c, x + size * 0.09, y + size * 0.09, size * 0.82, size * 0.82, size * 0.41, OF[player]);
    put(c, str("%d", player + 1), x + size / 2, y + size * 0.72, size * 0.62, ART_HEAVY, WHITE, AT_MIDDLE, 0);
}

static const char *level_name(int l) { return look_say(LEVEL[l >= 1 && l <= 4 ? l : 0]); }
static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

static void scroll_mark(CGContextRef c, CGFloat x, CGFloat y, CGFloat h, int from, int shown, int all) {
    if (all <= shown) return;
    const CGFloat part = h * shown / all;
    box(c, x, y, 6, h, 3, LOOK_GREY);
    box(c, x, y + (h - part) * from / (all - shown), 6, part, 3, LOOK_PALE);
}

/* ---- the pages ------------------------------------------------------------------- */

static void draw_vote(CGContextRef c, const versus_view *v) {
    const int n = versus_songs();
    if (g_row >= n) g_row = n ? n - 1 : 0;
    if (g_row < g_scroll) g_scroll = g_row;
    if (g_row >= g_scroll + SHOWN) g_scroll = g_row - SHOWN + 1;
    look_panel(c, LIST_X, LIST_Y, LIST_W, PANEL_H);
    for (int i = g_scroll; i < n && i < g_scroll + SHOWN; i++) {
        const versus_song *s = versus_song_at(i);
        const CGFloat y = SONG_Y + (i - g_scroll) * SONG_H;
        look_name(c, title_of(s->key), LIST_X + 14, y + 2, LIST_W - 164, SONG_H - 6, i == g_row);
        for (int p = 0, k = 0; p < MATCH_PLAYERS; p++) if (v->there >> p & 1 && v->vote[p].song == s->key) badge(c, p, LIST_X + LIST_W - 142 + 29 * k++, y + 2, 26);
    }
    scroll_mark(c, LIST_X + LIST_W - 14, SONG_Y, SHOWN * SONG_H - 4, g_scroll, SHOWN, n);
    look_line(c, LIST_X + 14, SONG_Y + SHOWN * SONG_H + 8, LIST_W - 28);
    const versus_song *here = versus_song_at(g_row);
    if (here) {
        char artist[VERSUS_TITLE];
        snprintf(artist, sizeof artist, "%s", here->artist);
        if (text_english()) text_translated(artist, sizeof artist);
        put(c, artist, LIST_X + LIST_W / 2.0, SONG_Y + SHOWN * SONG_H + 34, 16, ART_MEDIUM, WHITE, AT_MIDDLE, LIST_W - 40);
    }
    for (int l = 1; l <= 4; l++) look_name(c, level_name(l), LIST_X + 14 + (l - 1) * 131, LEVELS_Y, 126, 30, l == g_level);

    look_panel(c, SIDE_X, LIST_Y, SIDE_W, PANEL_H);
    for (int p = 0; p < MATCH_PLAYERS; p++) {
        const CGFloat x = SIDE_X + 14, y = LIST_Y + 10 + p * PLAYER_H;
        if (p) look_line(c, x, y - 4, SIDE_W - 28);
        if (!(v->there >> p & 1)) { put(c, say("Free place", "空き"), SIDE_X + SIDE_W / 2.0, y + 52, 17, ART_MEDIUM, LOOK_PALE, AT_MIDDLE, 0); continue; }
        badge(c, p, x, y + 4, 30);
        put(c, *v->name[p] ? v->name[p] : "…", x + 40, y + 27, 20, ART_BOLD, p == v->me ? LOOK_YELLOW : WHITE, AT_LEFT, SIDE_W - 150);
        crown(c, SIDE_X + SIDE_W - 72, y + 9, 24);
        put(c, str("%d", v->table.wins[p]), SIDE_X + SIDE_W - 16, y + 28, 20, ART_BOLD, WHITE, AT_RIGHT, 28);
        put(c, say("Total", "合計"), x + 40, y + 52, 15, ART_MEDIUM, LOOK_PALE, AT_LEFT, 0);
        put(c, number(v->table.total[p]), SIDE_X + SIDE_W - 16, y + 53, 20, ART_BOLD, WHITE, AT_RIGHT, 0);
        const match_vote mine = v->vote[p];
        if (mine.song) put(c, str("%s (%s)", title_of(mine.song), level_name(mine.level)), x + 40, y + 78, 15, ART_BOLD, LOOK_YELLOW, AT_LEFT, SIDE_W - 70);
        else put(c, say("Choosing a song…", "選曲中…"), x + 40, y + 78, 15, ART_MEDIUM, LOOK_PALE, AT_LEFT, SIDE_W - 70);
    }
}

static void draw_scores(CGContextRef c, const versus_view *v) {
    enum { X = 36, W = 888, NAME = 300, COLUMN = 142, ROWS = 9 };
    const match_table *t = &v->table;
    look_panel(c, X, LIST_Y, W, PANEL_H);
    if (g_scores_at > t->songs - ROWS) g_scores_at = t->songs > ROWS ? t->songs - ROWS : 0;
    for (int p = 0; p < MATCH_PLAYERS; p++) {
        if (!(v->there >> p & 1)) continue;
        const CGFloat x = X + NAME + p * COLUMN;
        badge(c, p, x + 6, LIST_Y + 12, 24);
        put(c, v->name[p], x + 36, LIST_Y + 31, 17, ART_BOLD, p == v->me ? LOOK_YELLOW : WHITE, AT_LEFT, COLUMN - 44);
    }
    look_line(c, X + 14, LIST_Y + 44, W - 28);
    if (!t->songs) put(c, say("No song has been played yet.", "まだ演奏された曲はありません。"), X + W / 2.0, LIST_Y + 190, 19, ART_MEDIUM, WHITE, AT_MIDDLE, 0);
    for (int i = g_scores_at; i < t->songs && i < g_scores_at + ROWS; i++) {
        const match_song *s = &t->song[i];
        const CGFloat y = LIST_Y + 52 + (i - g_scores_at) * 34;
        const unsigned top = match_winners(s->best, v->there);
        look_name(c, title_of(s->song), X + 14, y + 2, NAME - 24, 27, 0);
        for (int p = 0; p < MATCH_PLAYERS; p++) {
            if (!(v->there >> p & 1) || !s->level[p]) continue;
            const CGFloat right = X + NAME + (p + 1) * COLUMN - 10;
            if (top >> p & 1) crown(c, right - COLUMN + 16, y + 7, 16);
            put(c, number(s->best[p]), right, y + 16, 16, ART_BOLD, top >> p & 1 ? LOOK_YELLOW : WHITE, AT_RIGHT, COLUMN - 36);
            put(c, level_name(s->level[p]), right, y + 29, 11, ART_MEDIUM, LOOK_PALE, AT_RIGHT, COLUMN - 36);
        }
    }
    scroll_mark(c, X + W - 10, LIST_Y + 52, ROWS * 34, g_scores_at, ROWS, t->songs);
    look_line(c, X + 14, LIST_Y + 362, W - 28);
    const unsigned lead = match_winners(t->total, v->there);
    put(c, say("Total of all songs", "全曲の合計"), X + 26, LIST_Y + 394, 19, ART_BOLD, WHITE, AT_LEFT, NAME - 40);
    for (int p = 0; p < MATCH_PLAYERS; p++) {
        if (!(v->there >> p & 1)) continue;
        const CGFloat right = X + NAME + (p + 1) * COLUMN - 10;
        if (lead >> p & 1) crown(c, right - COLUMN + 14, LIST_Y + 376, 20);
        put(c, number(t->total[p]), right, LIST_Y + 394, 19, ART_BOLD, lead >> p & 1 ? LOOK_YELLOW : WHITE, AT_RIGHT, COLUMN - 38);
    }
}

static void draw_coming(CGContextRef c, const versus_view *v) {
    enum { W = 620, H = 300 };
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, (960 - W) / 2, 130);
    look_box(c, W, H);
    put(c, v->tie ? say("A tie: chance has chosen", "同票のため抽選で決定") : say("Most votes", "投票で決定"), W / 2.0, 44, 19, ART_BOLD, LOOK_PALE, AT_MIDDLE, W - 60);
    look_line(c, 40, 58, W - 80);
    put(c, title_of(v->now.song), W / 2.0, 112, 34, ART_BOLD, WHITE, AT_MIDDLE, W - 60);
    look_name(c, level_name(v->now.level), W / 2.0 - 90, 134, 180, 32, 1);
    int n = __builtin_popcount(v->playing), k = 0;
    for (int p = 0; p < MATCH_PLAYERS; p++) {
        if (!(v->playing >> p & 1)) continue;
        const CGFloat x = W / 2.0 + (k++ - (n - 1) / 2.0) * 140;
        badge(c, p, x - 16, 190, 32);
        put(c, v->name[p], x, 243, 16, ART_BOLD, WHITE, AT_MIDDLE, 130);
        put(c, v->ready >> p & 1 ? say("Ready", "準備完了") : say("Loading…", "読み込み中…"), x, 264, 14, ART_MEDIUM, v->ready >> p & 1 ? LOOK_BLACK : LOOK_PALE, AT_MIDDLE, 130);
    }
    CGContextRestoreGState(c);
}

static void draw_result(CGContextRef c, const versus_view *v) {
    enum { X = 80, W = 800, ROW = 78 };
    look_panel(c, X, LIST_Y, W, PANEL_H);
    put(c, str("%s  (%s)", title_of(v->now.song), level_name(v->now.level)), X + W / 2.0, LIST_Y + 34, 23, ART_BOLD, WHITE, AT_MIDDLE, W - 60);
    look_line(c, X + 14, LIST_Y + 48, W - 28);
    const unsigned won = v->over ? match_winners(v->score, v->playing) : 0;
    int row = 0;
    for (int rank = 1; rank <= MATCH_PLAYERS; rank++)
        for (int p = 0; p < MATCH_PLAYERS; p++) {
            if (!(v->playing >> p & 1) || match_rank(v->score, v->playing, p) != rank) continue;
            const CGFloat y = LIST_Y + 56 + row++ * ROW;
            if (won >> p & 1) { box(c, X + 14, y, W - 28, ROW - 8, 12, RGBA(255, 255, 255, 56)); crown(c, X + 24, y + 12, 44); }
            else put(c, str("%d", rank), X + 46, y + 46, 30, ART_HEAVY, WHITE, AT_MIDDLE, 0);
            badge(c, p, X + 84, y + 18, 34);
            put(c, *v->name[p] ? v->name[p] : say("(left)", "(退出)"), X + 130, y + 32, 23, ART_BOLD, p == v->me ? LOOK_YELLOW : WHITE, AT_LEFT, 270);
            const match_song *s = NULL;
            for (int i = 0; i < v->table.songs; i++) if (v->table.song[i].song == v->now.song) s = &v->table.song[i];
            if (v->over && s && s->level[p]) put(c, str(say("Best here: %s", "この曲の最高: %s"), number(s->best[p])), X + 130, y + 56, 15, ART_MEDIUM, LOOK_PALE, AT_LEFT, 270);
            put(c, number(v->score[p]), X + W - 220, y + 45, 30, ART_HEAVY, WHITE, AT_RIGHT, 190);
            if (!v->over && !(v->ready >> p & 1)) put(c, say("still playing", "演奏中"), X + W - 30, y + 44, 17, ART_MEDIUM, LOOK_PALE, AT_RIGHT, 160);
            else if (v->over) {
                put(c, say("Total", "合計"), X + W - 30, y + 24, 14, ART_MEDIUM, LOOK_PALE, AT_RIGHT, 0);
                put(c, number(v->table.total[p]), X + W - 30, y + 49, 21, ART_BOLD, WHITE, AT_RIGHT, 160);
            }
        }
    const char *line = say("Waiting for the others to finish…", "他のプレイヤーを待っています…");
    char *names = str("%s", "");
    if (v->over) {
        for (int p = 0; p < MATCH_PLAYERS; p++) if (won >> p & 1) names = str("%s%s%s", names, *names ? say(" and ", "と") : "", v->name[p]);
        line = !won ? say("Nobody has scored", "得点者なし") : __builtin_popcount(won) > 1 ? str(say("%s share the win!", "%sの同点優勝！"), names) : str(say("%s wins!", "%sの勝ち！"), names);
    }
    put(c, line, X + W / 2.0, LIST_Y + PANEL_H - 16, 24, ART_HEAVY, v->over ? LOOK_YELLOW : WHITE, AT_MIDDLE, W - 60);
}

static void draw_page(CGContextRef c, const look_page *g, const versus_view *v) {
    static const look_hint END = { IN_COUNT, IN_COUNT, { "", "" } }, VOTE = { IN_CIRCLE, IN_COUNT, { "Vote", "投票" } }, DIFFICULTY = { IN_LEFT, IN_RIGHT, { "Difficulty", "難易度" } },
                           SCORES = { IN_SQUARE, IN_COUNT, { "Scores", "スコア" } }, LEAVE = { IN_CROSS, IN_COUNT, { "Leave", "退出" } }, BACK = { IN_CROSS, IN_COUNT, { "Back", "戻る" } },
                           NEXT = { IN_CIRCLE, IN_COUNT, { "Next song", "次の曲へ" } }, START = { IN_START, IN_COUNT, { "Start", "開始" } };
    look_hint hint[6];
    int n = 0;
    if (v->screen == VERSUS_LOBBY && !g_scores) {
        int voted = 0;
        for (int p = 0; p < MATCH_PLAYERS; p++) voted += v->there >> p & 1 && v->vote[p].song;
        hint[n++] = VOTE;
        hint[n++] = DIFFICULTY;
        if (!v->me && voted && voted < __builtin_popcount(v->there)) hint[n++] = START;
        hint[n++] = SCORES;
    }
    if (v->screen == VERSUS_RESULT && v->over) hint[n++] = NEXT;
    if (v->screen != VERSUS_GOING) hint[n++] = g_scores && v->screen == VERSUS_LOBBY ? BACK : LEAVE;
    hint[n] = END;
    look_lamps(c, g->w, g->h, RGBA(167, 206, 88, 255));
    look_bar(c, g->w, v->screen == VERSUS_RESULT ? say("Result", "結果") : g_scores && v->screen == VERSUS_LOBBY ? say("Scores", "スコア") : "VS", hint);
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, (g->w - 960) / 2, (g->h - 544) / 2);
    if (v->screen == VERSUS_LOBBY) { if (g_scores) draw_scores(c, v); else draw_vote(c, v); }
    else if (v->screen == VERSUS_COMING) draw_coming(c, v);
    else if (v->screen == VERSUS_RESULT) draw_result(c, v);
    CGContextRestoreGState(c);
}

/* Beside the lanes: whose they are, and the score. */
static void draw_tag(int slot, const versus_view *v, int player, const bars_block *b, const look_page *g) {
    const CGFloat sy = (double)g->ph / 272, unit = g->unit, high = b->height * sy / unit;
    enum { WIDE = 132 };
    const int two = high >= 40, h = two ? 42 : 22;
    look_canvas k;
    if (!look_begin(&k, unit, WIDE, h)) return;
    box(k.c, 0, 0, WIDE, h, 7, (OF[player] & 0xFFFFFF) | 0xC8000000u);
    const int lead = match_winners(v->score, v->playing & v->there) >> player & 1;
    if (two) {
        put(k.c, v->name[player], 8, 17, 14, ART_BOLD, WHITE, AT_LEFT, lead ? 94 : 116);
        put(k.c, number(v->score[player]), WIDE - 8, 36, 18, ART_HEAVY, player == v->me ? LOOK_YELLOW : WHITE, AT_RIGHT, 116);
        if (lead) crown(k.c, WIDE - 26, 3, 18);
    } else {
        put(k.c, v->name[player], 6, 15.5, 12, ART_BOLD, WHITE, AT_LEFT, 54);
        put(k.c, number(v->score[player]), WIDE - 6, 16, 14, ART_HEAVY, lead ? LOOK_YELLOW : WHITE, AT_RIGHT, 66);
    }
    look_end(&k, slot, g->x + (int)(4 * unit), g->y + (int)((b->top + b->height / 2) * sy - h * unit / 2));
}

void lobby_draw(int w, int h) {
    static unsigned seen, inputs;
    static int was_w, was_h, tags, english;
    static versus_screen was;
    static uint32_t scores[MATCH_PLAYERS];
    static unsigned led;
    static unsigned was_there;
    static double tagged;
    versus_view v;
    bars_draw(w, h);
    const unsigned changes = versus_changes();
    const int resized = w != was_w || h != was_h || inputs != input_changes() || english != text_english();
    if (!g_dirty && !resized && changes == seen && at() != VERSUS_SONG) return;
    versus_see(&v);
    void *pool = pool_in();
    const int songs = v.screen == VERSUS_SONG;
    if (v.screen != was || resized || (!songs && v.screen != VERSUS_OFF && (g_dirty || changes != seen))) {
        if (songs || v.screen == VERSUS_OFF) window_overlay(OVERLAY_LOBBY, NULL, 0, 0, 0, 0);
        else {
            look_canvas k;
            g_page = look_whole(w, h);
            if (look_begin(&k, g_page.unit, g_page.w, g_page.h)) { draw_page(k.c, &g_page, &v); look_end(&k, OVERLAY_LOBBY, g_page.x, g_page.y); }
        }
    }
    if (!songs && tags) { for (int i = 0; i < MATCH_PLAYERS; i++) window_overlay(OVERLAY_TAG + i, NULL, 0, 0, 0, 0); tags = 0; }
    if (songs && (!tags || resized || was_there != v.there || (memcmp(scores, v.score, sizeof scores) && now_seconds() - tagged > 0.1))) {
        bars_place place;
        const unsigned lead = match_winners(v.score, v.playing & v.there);
        const look_page g = look_whole(w, h);
        bars_lay_out(v.now.level, __builtin_popcount(v.playing), &place);
        for (int p = 0, k = 0; p < MATCH_PLAYERS; p++) {
            if (!(v.playing >> p & 1)) continue;
            const bars_block *b = p == v.me ? &place.own : &place.other[k++];
            if (tags && !resized && scores[p] == v.score[p] && was_there == v.there && !((lead ^ led) >> p & 1)) continue;
            if (v.there >> p & 1) draw_tag(OVERLAY_TAG + p, &v, p, b, &g); else window_overlay(OVERLAY_TAG + p, NULL, 0, 0, 0, 0);
        }
        memcpy(scores, v.score, sizeof scores);
        led = lead;
        tagged = now_seconds();
        tags = 1;
    }
    pool_out(pool);
    was = v.screen;
    was_there = v.there;
    seen = changes;
    inputs = input_changes();
    english = text_english();
    was_w = w;
    was_h = h;
    g_dirty = 0;
}
