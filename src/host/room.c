#include "room.h"
#include "dialog.h"
#include "input.h"
#include "link.h"
#include "menu.h"
#include "osk.h"
#include "session.h"
#include "text.h"
#include "../port/port.h"

#include <stdio.h>
#include <string.h>

/* Seconds a guest knocks before being told what else to do, and a room is waited for in all. */
#define PATIENCE 7
#define ENOUGH 120

static enum { NOTHING, ASKING, TYPING, WRONG, REACHING, HELPING, LOOKING, TELLING, REPLYING } g_at;
static char g_code[LINK_CODE];          /* the one entered last, or of the player's own room */
static double g_since;
static int g_told;                      /* the code of the room, once */
static char g_left[80];
static int g_versus, g_backed;

static double now(void) { return now_seconds(); }
static void go(int to) { g_at = to; g_since = now(); }
static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }

static void open3(const char *title, const char *text, const char *a, const char *b) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, "%s", text);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", a);
    snprintf(d.choice[1], sizeof d.choice[1], "%s", b);
    dialog_open(&d);
}

/* What was chosen, DIALOG_WAITING until then. */
static int chosen(void) {
    const int a = dialog_answer();
    return a == DIALOG_WAITING && !dialog_is_open() ? DIALOG_BACK : a;
}

/* ---- a room of one's own --------------------------------------------------- */

static void tell_code(void) {
    char text[512];
    snprintf(text, sizeof text, say("%s\n\nThis code is on the clipboard. Send it to up to three friends:\nthey choose Online Play, %s, Join, and enter it.",
                                    "%s\n\nコピー済みのこのコードを友達（3人まで）に送ってください。\n友達はオンラインプレイの「%s」で参加を選び、入力します。"), g_code, session_players() ? say("Co-op", "協力プレイ") : "VS");
    dialog_copy(g_code);
    open3(say("Your room is open", "ルームを開きました"), text, "OK", say("A friend can't join", "友達が入れないとき"));
    go(TELLING);
}

void room_opened(void) {
    g_told = 0;
    *g_code = 0;
    go(NOTHING);
}

void room_close(void) {
    if (g_at != NOTHING) dialog_close();
    dialog_line("");
    *g_code = 0;
    go(NOTHING);
}

void room_left(const char *name) {
    uint16_t wide[40];
    const int n = osk_from_game(name, 39, wide);
    int k = 0;
    for (int i = 0; i < n && k < (int)sizeof g_left - 4; i++) {
        const unsigned c = wide[i];
        if (c < 0x80) g_left[k++] = (char)c;
        else if (c < 0x800) { g_left[k++] = (char)(0xC0 | c >> 6); g_left[k++] = (char)(0x80 | (c & 63)); }
        else { g_left[k++] = (char)(0xE0 | c >> 12); g_left[k++] = (char)(0x80 | (c >> 6 & 63)); g_left[k++] = (char)(0x80 | (c & 63)); }
    }
    g_left[k] = 0;
    if (!k) return;
    char note[160];
    snprintf(note, sizeof note, say("%s has left", "%sさんが退出しました"), g_left);
    menu_notice(note, note);
}

/* ---- looking for one ------------------------------------------------------- */

static void ask(void) {
    open3(say("Join a friend", "友達のルームに参加"),
          say("Enter the code of your friend's room, or look for rooms on this network.", "友達のルームのコードを入力するか、\nこのネットワークのルームを探します。"),
          say("Enter a code", "コードを入力"), say("Look nearby", "近くを探す"));
    go(ASKING);
}

void room_ask(void) { g_versus = 0; ask(); }
void room_ask_for_versus(void) { g_versus = 1; g_backed = 0; ask(); }
int  room_backed(void) { const int b = g_backed; g_backed = 0; return b; }
int  room_by_code(void) { return *g_code != 0; }

int room_asked(void) { return g_at == NOTHING || g_at == LOOKING; }

static void look(const char *code) {
    snprintf(g_code, sizeof g_code, "%s", code);
    link_look(code);
    go(*code ? REACHING : LOOKING);
}

static void type(int next, const char *title, const char *hint) {
    osk_prompt(title, hint, LINK_CODE - 1);
    go(next);
}
static void type_code(void) {
    type(TYPING, say("Room code", "ルームのコード"), say("Paste or type the code your friend sent you.", "友達から届いたコードを貼り付けるか、入力してください。"));
}

/* Neither router lets the other side in: with this, both knock at the same time and both open. */
static void help(void) {
    char reply[LINK_CODE], text[512];
    link_reply(reply);
    if (*reply) {
        dialog_copy(reply);
        snprintf(text, sizeof text, say("Your friend's router is not letting you in yet. Send your friend this code, which is on the clipboard:\n%s\n"
                                        "They press Triangle in their room, choose \"A friend can't join\" and enter it. Keep this open meanwhile.",
                                        "ルームに届きません。コピー済みの次のコードを友達に送ってください。\n%s\n"
                                        "友達は△を押し、「友達が入れないとき」を選んで入力します。\nこのまま待っていてください。"), reply);
    } else snprintf(text, sizeof text, "%s", say("There is no answer from the room. Is it still open, and are you both online?", "ルームから応答がありません。ルームが開いているか、\nインターネットに接続しているか確認してください。"));
    open3(say("Trying to reach the room...", "ルームに接続しています…"), text, say("Stop", "やめる"), "");
    go(HELPING);
}

static int reached(void) {
    link_room r[1];
    return link_rooms(r, 1) > 0;
}

/* ---- */

void room_step(int lobby) {
    char typed[64];
    int a;
    switch (g_at) {
    case NOTHING: case LOOKING: break;
    case ASKING:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a == 0) type_code();
        else if (a == DIALOG_BACK && g_versus) { g_backed = 1; *g_code = 0; go(NOTHING); }
        else look("");
        break;
    case TYPING:
        if ((a = osk_prompted(typed, sizeof typed)) < 0) break;
        if (!a) { if (g_versus) ask(); else look(""); }
        else if (link_code_ok(typed)) look(typed);
        else {
            open3(say("Room code", "ルームのコード"), say("That is not a room's code. They look like this:\nABCDE-FGHJK-MNPQR-STVWX", "ルームのコードではありません。コードは次のような形です。\nABCDE-FGHJK-MNPQR-STVWX"),
                  say("Try again", "もう一度"), say("Look nearby", "近くを探す"));
            go(WRONG);
        }
        break;
    case WRONG:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a == 0) type_code();
        else look("");
        break;
    case REACHING:
        if (reached()) go(LOOKING);
        else if (now() - g_since > PATIENCE) help();
        break;
    case HELPING:
        if (reached()) { dialog_close(); go(LOOKING); }
        else if (chosen() != DIALOG_WAITING || now() - g_since > ENOUGH) { dialog_close(); go(LOOKING); }
        break;
    case TELLING:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a == 1) {
            type(REPLYING, say("Your friend's code", "友達のコード"), say("If a friend can't get in, their copy shows them a short code. Enter it here.", "入れない友達の画面に出る短いコードを入力してください。"));
        } else go(NOTHING);
        break;
    case REPLYING:
        if ((a = osk_prompted(typed, sizeof typed)) < 0) break;
        if (!a) { go(NOTHING); break; }
        if (link_reach(typed)) menu_notice("Letting your friend in", "友達を待っています");
        else { dialog_tell(say("Your friend's code", "友達のコード"), say("That is not a code of a friend's. They look like this:\nABCDE-FGHJK", "友達のコードではありません。次のような形です。\nABCDE-FGHJK")); }
        go(NOTHING);
        break;
    default: go(NOTHING);
    }

    if (!lobby) { if (*g_code && g_told) dialog_line(""); return; }
    if (!*g_code) {
        link_code(g_code);
        if (!*g_code) { dialog_line(say("Preparing the room's code...", "ルームのコードを準備しています…")); return; }
    }
    if (!g_told && !dialog_is_open() && g_at == NOTHING) { g_told = 1; tell_code(); }
    const input_sign s = input_sign_of(IN_TRIANGLE);
    char line[160];
    snprintf(line, sizeof line, say("Room code  %s     %s  Copy", "ルームのコード  %s     %s  コピー"), g_code, s.symbol == SIGN_TRIANGLE ? "△" : s.text);
    dialog_line(line);
    if (dialog_line_pressed() && g_at == NOTHING) tell_code();
}
