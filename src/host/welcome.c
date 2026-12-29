/* See welcome.h. */
#include "welcome.h"
#include "bench.h"
#include "dialog.h"
#include "lobby.h"
#include "menu.h"
#include "name.h"
#include "osk.h"
#include "render.h"
#include "save.h"
#include "scores.h"
#include "settings.h"
#include "stage.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the new game ---------------------------------------------------------- */

static int g_begin;                 /* frames since the page came, or 0 */

void welcome_new_game(void) { g_begin = 1; }

/* ---- the questions --------------------------------------------------------- */

/* How far it is, in the settings: who stops in the middle is asked the rest the next time. */
#define KEY "welcome"
typedef enum { UNKNOWN, NAME, RANKING, GRAPHICS, TUTORIAL, DONE } question;
static question g_at;
static int g_asked;                 /* it is on the screen */

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

int welcome_busy(void) { return g_at != DONE; }

static void go(question to) {
    char s[8];
    g_at = to;
    g_asked = 0;
    snprintf(s, sizeof s, "%d", (int)to);
    settings_set_text(KEY, s);
}

static void look(void) {
    char s[8], done[8];
    settings_text("onboarded", done, sizeof done);
    if (atoi(done) != 0) { g_at = DONE; return; }
    settings_text(KEY, s, sizeof s);
    const int at = atoi(s);
    if (at > UNKNOWN && at <= DONE) g_at = (question)at;
    else if (save_there()) { settings_set_text("onboarded", "1"); go(DONE); }
    else go(NAME);
}

static void ask(const char *title, const char *text, const char *yes, const char *no) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, "%s", text);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", yes);
    snprintf(d.choice[1], sizeof d.choice[1], "%s", no);
    dialog_open(&d);
    g_asked = 1;
}

/* 1 for yes, 0 for no, -1 until then. */
static int answer(void) {
    const int a = dialog_answer();
    if (a == DIALOG_WAITING) { if (!dialog_is_open()) g_asked = 0; return -1; }
    return a == 0;
}

static void questions(void) {
    if (stage_where() != AT_MENU || !stage_settled() || stage_now() != STAGE_IDLE || bench_running()) return;
    if (!g_asked && (dialog_is_open() || osk_is_open() || menu_is_open() || lobby_is_open())) return;
    int a;
    switch (g_at) {
    case NAME:
        if (!g_asked) { name_ask_first(); g_asked = 1; }
        else if (name_asked()) go(RANKING);
        break;
    case RANKING:
        if (!g_asked) {
            dialog d;
            if (!scores_question(&d)) { go(GRAPHICS); break; }
            dialog_open(&d);
            g_asked = 1;
        } else if ((a = answer()) >= 0) { scores_answered(a); go(GRAPHICS); }
        break;
    case GRAPHICS:
        if (!render_ready()) { go(TUTORIAL); break; }
        if (!g_asked)
            ask(say("Graphics settings", "グラフィック設定"),
                say("Run the graphics benchmark?\n\nIt plays a song by itself for about a minute and picks the best settings for this device.",
                    "ベンチマークを実行しますか？\n\n曲を約1分間自動で再生し、この端末に最適な設定を選びます。"),
                say("Run", "実行する"), say("Skip", "スキップ"));
        else if ((a = answer()) >= 0) { go(TUTORIAL); if (a) bench_ask(); }
        break;
    case TUTORIAL:
        if (!g_asked) ask(say("Tutorial", "チュートリアル"), say("Play the tutorial?", "チュートリアルをプレイしますか？"), say("Play", "プレイする"), say("Skip", "スキップ"));
        else if ((a = answer()) >= 0) { settings_set_text("onboarded", "1"); go(DONE); if (a) stage_tutorial(); }
        break;
    default: break;
    }
}

void welcome_frame(void) {
    if (g_begin && stage_new_game(g_begin++)) g_begin = 0;
    /* A test that plays a song by itself has nobody to ask. */
    if (g_at == UNKNOWN) { if (getenv("MEGPOID_SONG")) g_at = DONE; else look(); }
    if (g_at != DONE) questions();
}
