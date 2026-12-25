#include "versus.h"
#include "bars.h"
#include "dialog.h"
#include "home.h"
#include "link.h"
#include "menu.h"
#include "name.h"
#include "osk.h"
#include "room.h"
#include "song.h"
#include "stage.h"
#include "text.h"
#include "../port/port.h"

#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* ---- what is sent ------------------------------------------------------------ */

/* Of the host's records those that the co-op leaves alone, */
enum { REC_MATCH = 5, REC_ROUND = 6, REC_BEST = 7 };
/* and of each player's. */
enum { OWN_CARD = 0, OWN_VOTE = 1, OWN_PLAY = 2 };

enum { IN_LOBBY, IN_SONG };
typedef struct { uint32_t serial, song; uint8_t phase, level, players, tie; uint32_t pad; double go_at; } match_record;        /* go_at 0: not known yet */
typedef struct { uint32_t serial, song; uint8_t level, players, pad[2]; uint32_t score[4], total[4]; uint16_t wins[4]; uint32_t rounds; } round_record;
typedef struct { uint32_t count; match_song song[4]; } best_record;
enum { CARD_MODS = 13 };
typedef struct { char name[VERSUS_NAME - 1]; uint8_t version; uint32_t mods[CARD_MODS]; } card_record;    /* the songs of mods */
typedef struct { uint32_t serial; match_vote vote; } vote_record;
enum { PLAY_NONE, PLAY_LOADING, PLAY_READY, PLAY_ON, PLAY_DONE };
typedef struct { uint32_t serial, score; uint16_t combo, from; uint8_t state, pad[3]; uint8_t note[MATCH_NOTES / 2]; } play_record;
_Static_assert(sizeof(match_record) <= LINK_RECORD && sizeof(round_record) <= LINK_RECORD && sizeof(best_record) <= LINK_RECORD && sizeof(card_record) <= LINK_RECORD &&
               sizeof(vote_record) <= LINK_RECORD && sizeof(play_record) <= LINK_RECORD, "a record is too long");
#define VERSION 1

/* What a room says of itself, as session.c has it for the co-op's, with a song there is none of. */
typedef struct { char name[60], host[60]; uint32_t song, level; } about;
_Static_assert(sizeof(about) <= LINK_ABOUT, "a room does not fit");

/* ---- the state: the game's thread, and what it shows under g_lock ------------ */

#define LEAD_MS     1500        /* from the word that all are ready to the first note's clock */
#define LOADING_MS  45000       /* that a player may take */
#define LATE_MS     25000       /* that one may be behind the host at the end */
#define SEND_MS     66

static enum { OFF, WHICH, NAMING, ROLE, ASKED, FOUND, NONE_FOUND, JOINING, IN_ROOM, GOING_HOME } g_step;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static versus_view g_view;
static versus_song g_song[MATCH_SONGS];
static int g_songs;
static atomic_uint g_changes;
static struct { int vote, start, next, leave; match_vote what; } g_asked;       /* by the main thread */

static struct {
    double since;
    uint32_t room[3];
    int rooms;
    match_record match;
    round_record round;
    best_record best;
    card_record card[MATCH_PLAYERS];
    vote_record vote[MATCH_PLAYERS];
    play_record play[MATCH_PLAYERS];
    unsigned there;
    uint32_t begun;             /* the serial of the song this copy has begun last */
    int launched, bars, leaving, best_page;
    double sent, asked_at, done_at;
    unsigned carded;
    bars_place place;
} g;

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }
static void changed(void) { atomic_fetch_add(&g_changes, 1); }
static void go(int step) { g_step = step; g.since = now_seconds(); }
static double waited(void) { return now_seconds() - g.since; }

unsigned versus_changes(void) { return atomic_load(&g_changes); }
void versus_see(versus_view *v) { pthread_mutex_lock(&g_lock); *v = g_view; pthread_mutex_unlock(&g_lock); }
/* The list is made before the lobby is seen, and only names of players and marks change after that. */
int versus_songs(void) { pthread_mutex_lock(&g_lock); const int n = g_songs; pthread_mutex_unlock(&g_lock); return n; }
const versus_song *versus_song_at(int i) { return i >= 0 && i < versus_songs() ? &g_song[i] : NULL; }
const versus_song *versus_song_of(uint32_t key) { for (int i = 0, n = versus_songs(); i < n; i++) if (g_song[i].key == key) return &g_song[i]; return NULL; }

void versus_vote(match_vote v) { pthread_mutex_lock(&g_lock); g_asked.vote = 1; g_asked.what = v; pthread_mutex_unlock(&g_lock); }
void versus_start(void) { pthread_mutex_lock(&g_lock); g_asked.start = 1; pthread_mutex_unlock(&g_lock); }
void versus_next(void) { pthread_mutex_lock(&g_lock); g_asked.next = 1; pthread_mutex_unlock(&g_lock); }
void versus_ask_leave(void) { pthread_mutex_lock(&g_lock); g_asked.leave = 1; pthread_mutex_unlock(&g_lock); }

static void screen(versus_screen s) {
    pthread_mutex_lock(&g_lock);
    g_view.screen = s;
    pthread_mutex_unlock(&g_lock);
    changed();
}

static void put(int record, const void *d, int n) { link_put(record, d, n); }
static void put_own(int which, const void *d, int n) { link_put(LINK_OF(link_me(), which), d, n); }

/* ---- the songs and the players ------------------------------------------------ */

static void utf8(const char *sjis, char *out, size_t size) {
    uint16_t wide[40];
    const int n = osk_from_game(sjis, 39, wide);
    size_t k = 0;
    *out = 0;
    for (int i = 0; i < n; i++) {
        char letter[5];
        const int bytes = str_put(wide[i], letter);
        if (k + (size_t)bytes >= size) break;
        memcpy(out + k, letter, (size_t)bytes);
        out[k += (size_t)bytes] = 0;
    }
}

void versus_own_name(char *out, size_t size) {
    char chosen_one[NAME_SIZE];
    name_chosen(chosen_one);
    if (*chosen_one) { snprintf(out, size, "%s", chosen_one); return; }
    const uint32_t game = psp_read32(0x08C916A0u), players = game ? psp_read32(game + 0x1D90) : 0, player = players ? psp_read32(players) : 0;
    const uint32_t text = player ? psp_read32(player + 0x22 * 4) : 0, at = text ? psp_read32(text) : 0;
    const char *name = at ? psp_mem_ptr(at, 32) : NULL;
    char own[33] = "";
    if (name) memcpy(own, name, 32);
    utf8(own, out, size);
    if (!*str_trim(out)) snprintf(out, size, "%s", "GUMI");
}

/* Of the songs here, those that everybody in the room has. */
static void list_songs(void) {
    static versus_song made[MATCH_SONGS];
    int n = 0, number;
    for (int i = 0; n < MATCH_SONGS && (number = song_number(i)); i++) {
        versus_song *s = &made[n];
        *s = (versus_song){ .number = number };
        if (!song_title(number, s->title, s->artist, VERSUS_TITLE)) snprintf(s->title, VERSUS_TITLE, "S%03d", number);
        s->key = match_key(number, s->title);
        int all = 1;
        for (int p = 0; s->key >> 31 && p < MATCH_PLAYERS; p++) {
            if (!(g.there >> p & 1)) continue;
            int has = 0;
            for (int m = 0; m < CARD_MODS; m++) has |= g.card[p].mods[m] == s->key;
            all &= has;
        }
        if (all) n++;
    }
    pthread_mutex_lock(&g_lock);
    memcpy(g_song, made, sizeof g_song);
    g_songs = n;
    pthread_mutex_unlock(&g_lock);
    changed();
}

static void send_card(void) {
    card_record c = { .version = VERSION };
    versus_own_name(c.name, sizeof c.name);
    int n = 0, number;
    for (int i = 0; n < CARD_MODS && (number = song_number(i)); i++) {
        char title[VERSUS_TITLE], artist[VERSUS_TITLE];
        if (number > 100 && song_title(number, title, artist, VERSUS_TITLE)) c.mods[n++] = match_key(number, title);
    }
    g.card[link_me()] = c;
    put_own(OWN_CARD, &c, sizeof c);
}

/* ---- coming and going --------------------------------------------------------- */

static void ask(const char *title, const char *text, const char *a, const char *b, const char *c) {
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", title);
    snprintf(d.text, sizeof d.text, "%s", text);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", a);
    snprintf(d.choice[1], sizeof d.choice[1], "%s", b);
    snprintf(d.choice[2], sizeof d.choice[2], "%s", c);
    dialog_open(&d);
}
static int chosen(void) {
    const int a = dialog_answer();
    return a == DIALOG_WAITING && !dialog_is_open() ? DIALOG_BACK : a;
}

static void ask_which(void) {
    char name[VERSUS_NAME], text[512];
    versus_own_name(name, sizeof name);
    snprintf(text, sizeof text, say("VS: up to four players play the same song, each with notes of their own. The highest score wins.\nCo-op: play one song together.\n\nYour name: %s",
            "VS：最大4人が同じ曲をそれぞれの譜面でプレイし、スコアを競います。\n協力：1つの曲をみんなで協力してプレイします。\n\nあなたの名前：%s"), name);
    ask(say("Online Play", "オンラインプレイ"), text, "VS", say("Co-op", "協力プレイ"), say("Change name", "名前を変更"));
    go(WHICH);
}
static void ask_role(void) {
    ask("VS", say("Open a room for your friends, or join one of theirs.", "ルームを開いて友達を待つか、友達のルームに参加します。"), say("Open a room", "ルームを開く"), say("Join a room", "参加する"), "");
    go(ROLE);
}

void versus_begin(void) { ask_which(); }

static void enter(void) {
    memset(&g.match, 0, sizeof g.match);
    memset(&g.round, 0, sizeof g.round);
    memset(&g.best, 0, sizeof g.best);
    memset(g.card, 0, sizeof g.card);
    memset(g.vote, 0, sizeof g.vote);
    memset(g.play, 0, sizeof g.play);
    g.there = 1u << link_me();
    g.begun = 0;
    g.launched = g.bars = g.leaving = g.best_page = 0;
    pthread_mutex_lock(&g_lock);
    memset(&g_view, 0, sizeof g_view);
    memset(&g_asked, 0, sizeof g_asked);
    g_view.me = link_me();
    pthread_mutex_unlock(&g_lock);
    send_card();
    list_songs();
    screen(VERSUS_LOBBY);
    go(IN_ROOM);
}

static void host(void) {
    char name[VERSUS_NAME];
    about a = { .song = ~0u };
    versus_own_name(name, sizeof name);
    snprintf(a.host, sizeof a.host, "%s", name);
    snprintf(a.name, sizeof a.name, "%s", name);
    if (link_host(&a, sizeof a)) {
        dialog_tell("VS", say("The room could not be opened. Are you online?", "ルームを開けませんでした。インターネットに接続していますか？"));
        go(GOING_HOME);
        return;
    }
    link_open(1);
    room_opened();
    enter();
}

/* Back to the main menu, from wherever this is. */
static void leave(void) {
    link_leave();
    room_close();
    bars_end();
    if (stage_now() != STAGE_IDLE) stage_stop();
    screen(VERSUS_GOING);
    g.launched = 0;
    go(GOING_HOME);
}

static void look_for_rooms(void) {
    link_room r[16];
    const int n = link_rooms(r, 16);
    int other = 0;
    g.rooms = 0;
    char name[3][60];
    for (int i = 0; i < n; i++) {
        about a;
        memcpy(&a, r[i].about, sizeof a);
        if (a.song != ~0u) { other = 1; continue; }
        if (!r[i].open || r[i].players >= LINK_PLAYERS || g.rooms == 3) continue;
        a.host[sizeof a.host - 1] = 0;
        snprintf(name[g.rooms], sizeof name[0], "%s", a.host);
        g.room[g.rooms++] = r[i].id;
    }
    if (g.rooms && waited() > 1.2) {
        if (g.rooms == 1 && room_by_code()) { link_join(g.room[0]); go(JOINING); return; }
        ask(say("Join a room", "ルームに参加"), say("Whose room do you want to join?", "誰のルームに参加しますか？"), name[0], g.rooms > 1 ? name[1] : "", g.rooms > 2 ? name[2] : "");
        go(FOUND);
    } else if (waited() > 4 || link_now() != LINK_LOOKING) {
        ask(say("Join a room", "ルームに参加"), other ? say("That is a room for co-op. Choose Co-op to join it.", "そのルームは協力プレイ用です。「協力プレイ」から参加してください。")
                                                  : say("There is no open VS room to be found. One is closed while a song is played.", "参加できるVSのルームが見つかりません。演奏中のルームには入れません。"),
            say("Try again", "もう一度"), say("Back", "戻る"), "");
        go(NONE_FOUND);
    }
}

/* ---- a song ------------------------------------------------------------------- */

static int number_of(uint32_t key) { const versus_song *s = versus_song_of(key); return s ? s->number : 0; }

static void send_play(void) { put_own(OWN_PLAY, &g.play[link_me()], sizeof(play_record)); link_flush(); g.sent = link_time(); }

static void begin_song(void) {
    const int me = link_me();
    g.begun = g.match.serial;
    g.launched = g.bars = 0;
    memset(&g.play[me], 0, sizeof g.play[me]);
    g.play[me].serial = g.begun;
    g.play[me].state = PLAY_LOADING;
    send_play();
    g.vote[me] = (vote_record){ .serial = g.begun };
    put_own(OWN_VOTE, &g.vote[me], sizeof(vote_record));
    bars_lay_out(g.match.level, __builtin_popcount(g.match.players), &g.place);
    stage_lanes(g.place.own.apart, g.place.own.middle);
    pthread_mutex_lock(&g_lock);
    memset(g_view.score, 0, sizeof g_view.score);
    memset(g_view.combo, 0, sizeof g_view.combo);
    g_view.over = 0;
    pthread_mutex_unlock(&g_lock);
    dialog_close();
    screen(VERSUS_COMING);
}

static void read_score(unsigned rhythm, play_record *p) {
    const uint32_t t = psp_read32(rhythm + 0x1BF8);
    if (!t || !psp_mem_ptr(t, 0x48)) return;
    const float score = psp_bits_to_f32(psp_read32(t + 4)) * psp_bits_to_f32(psp_read32(t + 0x30)), bonus = psp_bits_to_f32(psp_read32(t + 8));
    if (score >= 0 && score < 1e8f && bonus > -1e8f && bonus < 1e8f && (int)score + (int)bonus >= 0) p->score = (uint32_t)((int)score + (int)bonus);
    p->combo = (uint16_t)psp_read32(t + 0x3C);
}

static void run_song(void) {
    const int me = link_me();
    play_record *p = &g.play[me];
    const unsigned rhythm = stage_rhythm();
    if (!g.launched) {
        const int number = number_of(g.match.song);
        if (!number) { p->state = PLAY_DONE; g.launched = 1; send_play(); return; }
        if (stage_now() == STAGE_IDLE && stage_play(number, g.match.level)) g.launched = 1;
        return;
    }
    switch (stage_now()) {
    case STAGE_READY:
        if (p->state < PLAY_READY) {
            int player[MATCH_PLAYERS - 1] = { 0 }, n = 0;
            for (int i = 0; i < MATCH_PLAYERS; i++) if (i != me && g.match.players >> i & 1) player[n++] = i;
            bars_begin(rhythm, &g.place, player);
            g.bars = 1;
            p->state = PLAY_READY;
            send_play();
        }
        if (g.match.go_at > 0 && link_time() >= g.match.go_at) stage_go();
        break;
    case STAGE_PLAYING: {
        if (p->state < PLAY_ON) { p->state = PLAY_ON; screen(VERSUS_SONG); }
        if (!rhythm) break;
        int next;
        const uint8_t *note = bars_step(rhythm, &next);
        read_score(rhythm, p);
        if (link_time() - g.sent < SEND_MS) break;
        const int from = next > MATCH_NOTES - 8 ? next - (MATCH_NOTES - 8) : 0;
        p->from = (uint16_t)from;
        match_pack(note, from, p->note, from + MATCH_NOTES < 6000 ? from + MATCH_NOTES : 6000);
        send_play();
        break;
    }
    case STAGE_OVER: case STAGE_IDLE:
        if (p->state >= PLAY_DONE) break;
        p->state = PLAY_DONE;
        bars_end();
        send_play();
        screen(VERSUS_RESULT);
        break;
    default: break;
    }
}

/* ---- the host's part ---------------------------------------------------------- */

static void send_best(void) {
    static double last;
    const int songs = g_view.table.songs, pages = (songs + 3) / 4;
    if (!pages || link_time() - last < 250) return;
    last = link_time();
    best_record b = { 0 };
    g.best_page = (g.best_page + 1) % pages;
    for (int i = g.best_page * 4; i < songs && b.count < 4; i++) b.song[b.count++] = g_view.table.song[i];
    if (!memcmp(&b, &g.best, sizeof b)) return;
    g.best = b;
    put(REC_BEST, &b, sizeof b);
}

static void send_round(void) {
    const match_table *t = &g_view.table;
    for (int i = 0; i < MATCH_PLAYERS; i++) { g.round.total[i] = t->total[i]; g.round.wins[i] = t->wins[i]; }
    g.round.rounds = t->rounds;
    put(REC_ROUND, &g.round, sizeof g.round);
}

static void lead(int start) {
    const unsigned there = g.there;
    if (g.match.phase == IN_LOBBY) {
        match_vote vote[MATCH_PLAYERS] = { 0 };
        int voted = 0;
        for (int i = 0; i < MATCH_PLAYERS; i++) if (there >> i & 1 && g.vote[i].serial == g.match.serial && g.vote[i].vote.song) { vote[i] = g.vote[i].vote; voted++; }
        const int players = __builtin_popcount(there);
        if (players < 2 || !voted || (voted < players && !start)) return;
        uint32_t random;
        random_bytes(&random, sizeof random);
        match_vote v, other = { 0 };
        if (!match_choose(vote, there, random, &v)) return;
        /* By chance, if another number had given another song. */
        int tie = 0;
        for (uint32_t r = 0; r < 12; r++) { match_choose(vote, there, r, &other); tie |= other.song != v.song; }
        link_open(0);
        g.match = (match_record){ .serial = g.match.serial + 1, .song = v.song, .phase = IN_SONG, .level = (uint8_t)v.level, .players = (uint8_t)there, .tie = (uint8_t)tie };
        put(REC_MATCH, &g.match, sizeof g.match);
        link_flush();
        g.asked_at = link_time();
        g.done_at = 0;
        return;
    }
    int ready = 1, done = 1;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        if (!(g.match.players & there & 1u << i)) continue;
        const int state = g.play[i].serial == g.match.serial ? g.play[i].state : PLAY_NONE;
        ready &= state >= PLAY_READY;
        done &= state == PLAY_DONE;
    }
    const double now = link_time();
    if (g.match.go_at <= 0) {
        if (!ready && now - g.asked_at < LOADING_MS) return;
        g.match.go_at = now + LEAD_MS;
        put(REC_MATCH, &g.match, sizeof g.match);
        link_flush();
        return;
    }
    if (g.play[0].state == PLAY_DONE && !g.done_at) g.done_at = now;
    if (!done && !(g.done_at && now - g.done_at > LATE_MS)) return;
    g.round = (round_record){ .serial = g.match.serial, .song = g.match.song, .level = g.match.level, .players = g.match.players };
    for (int i = 0; i < MATCH_PLAYERS; i++) if (g.match.players >> i & 1 && g.play[i].serial == g.match.serial) g.round.score[i] = g.play[i].score;
    pthread_mutex_lock(&g_lock);
    match_add(&g_view.table, (match_vote){ g.match.song, g.match.level }, g.round.score, g.round.players);
    pthread_mutex_unlock(&g_lock);
    send_round();
    g.match.phase = IN_LOBBY;
    put(REC_MATCH, &g.match, sizeof g.match);
    link_flush();
    link_open(1);
}

/* ---- in a room ----------------------------------------------------------------- */

static void take_all(void) {
    uint8_t d[LINK_RECORD];
    int r, n;
    while ((n = link_take(&r, d))) {
        if (r == REC_MATCH && n == (int)sizeof g.match) memcpy(&g.match, d, sizeof g.match);
        else if (r == REC_ROUND && n == (int)sizeof g.round) {
            memcpy(&g.round, d, sizeof g.round);
            pthread_mutex_lock(&g_lock);
            for (int i = 0; i < MATCH_PLAYERS; i++) { g_view.table.total[i] = g.round.total[i]; g_view.table.wins[i] = g.round.wins[i]; }
            g_view.table.rounds = (uint16_t)g.round.rounds;
            pthread_mutex_unlock(&g_lock);
        } else if (r == REC_BEST && n == (int)sizeof g.best) {
            memcpy(&g.best, d, sizeof g.best);
            pthread_mutex_lock(&g_lock);
            for (uint32_t i = 0; i < g.best.count && i < 4; i++) match_put(&g_view.table, &g.best.song[i]);
            pthread_mutex_unlock(&g_lock);
        } else if (r >= LINK_SHARED) {
            const int player = (r - LINK_SHARED) / LINK_OWN, which = (r - LINK_SHARED) % LINK_OWN;
            if (player >= MATCH_PLAYERS || player == link_me()) continue;
            if (which == OWN_CARD && n == (int)sizeof(card_record)) { memcpy(&g.card[player], d, sizeof(card_record)); g.card[player].name[sizeof g.card[player].name - 1] = 0; list_songs(); }
            else if (which == OWN_VOTE && n == (int)sizeof(vote_record)) memcpy(&g.vote[player], d, sizeof(vote_record));
            else if (which == OWN_PLAY && n == (int)sizeof(play_record)) {
                memcpy(&g.play[player], d, sizeof(play_record));
                if (g.play[player].serial == g.begun && g.bars) bars_heard(player, g.play[player].from, g.play[player].note);
            }
        }
        changed();
    }
}

static void look_who(void) {
    const unsigned there = link_there(), was = g.there;
    if (there == was) return;
    g.there = there;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        if (i == link_me() || !((there ^ was) >> i & 1)) continue;
        if (there >> i & 1) continue;
        char note[160];
        snprintf(note, sizeof note, say("%s has left", "%sさんが退出しました"), *g_view.name[i] ? g_view.name[i] : "?");
        menu_notice(note, note);
        bars_gone(i);
        memset(&g.card[i], 0, sizeof g.card[i]);
        memset(&g.vote[i], 0, sizeof g.vote[i]);
        pthread_mutex_lock(&g_lock);
        match_forget(&g_view.table, i);
        pthread_mutex_unlock(&g_lock);
        if (link_me() == 0) send_round();
    }
    list_songs();
    changed();
}

static void show(void) {
    pthread_mutex_lock(&g_lock);
    versus_view *v = &g_view;
    v->there = g.there;
    v->now = (match_vote){ g.match.song, g.match.level };
    v->playing = g.match.players;
    v->tie = g.match.tie;
    v->ready = 0;
    const int over = g.round.serial == g.begun && g.begun;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        memcpy(v->name[i], g.card[i].name, sizeof g.card[i].name);
        v->vote[i] = g.vote[i].serial == g.match.serial && g.match.phase == IN_LOBBY ? g.vote[i].vote : (match_vote){ 0, 0 };
        const int here = g.play[i].serial == g.begun;
        const int past = v->screen == VERSUS_COMING ? PLAY_READY : PLAY_DONE;
        if (here && g.play[i].state >= past) v->ready |= 1u << i;
        v->score[i] = over ? g.round.score[i] : here ? g.play[i].score : 0;
        v->combo[i] = here ? g.play[i].combo : 0;
    }
    /* Friends who never gave themselves a name are all GUMI. */
    for (int i = 0; i < MATCH_PLAYERS; i++) for (int k = 0, n = (int)strlen(g.card[i].name); n && k < MATCH_PLAYERS; k++) {
        if (k == i || !(g.there >> k & 1) || strcmp(g.card[i].name, g.card[k].name)) continue;
        while (n > VERSUS_NAME - 3) do n--; while (n && (v->name[i][n] & 0xC0) == 0x80);
        snprintf(v->name[i] + n, (size_t)(VERSUS_NAME - n), " %d", i + 1);
        break;
    }
    if (over && !v->over) changed();
    v->over = over;
    if (over) { v->now = (match_vote){ g.round.song, g.round.level }; v->playing = g.round.players; }
    pthread_mutex_unlock(&g_lock);
}

static void in_room(void) {
    const int me = link_me();
    if (link_now() == LINK_LOST || me < 0) {
        leave();
        dialog_tell("VS", say("The room is closed: the player who opened it has left, or the connection is lost.", "ルームが閉じられました。ホストが退出したか、接続が切れました。"));
        return;
    }
    pthread_mutex_lock(&g_lock);
    const int vote = g_asked.vote, start = g_asked.start, next = g_asked.next, asked = g_asked.leave;
    const match_vote what = g_asked.what;
    const versus_screen at = g_view.screen;
    g_asked.vote = g_asked.start = g_asked.next = g_asked.leave = 0;
    pthread_mutex_unlock(&g_lock);

    if (asked && !g.leaving && !dialog_is_open()) {
        ask(say("Leave the room?", "ルームを退出しますか？"), me ? say("The others go on without you.", "他のプレイヤーはそのまま続けます。") : say("It is your room: it closes for everybody.", "あなたのルームなので、全員のルームが閉じます。"),
            say("Stay", "続ける"), say("Leave", "退出する"), "");
        g.leaving = 1;
    }
    if (g.leaving) {
        const int a = chosen();
        if (a == 1) { leave(); return; }
        if (a != DIALOG_WAITING) g.leaving = 0;
    }

    look_who();
    take_all();
    if (vote && g.match.phase == IN_LOBBY && (at == VERSUS_LOBBY || at == VERSUS_RESULT)) {
        g.vote[me] = (vote_record){ .serial = g.match.serial, .vote = what };
        put_own(OWN_VOTE, &g.vote[me], sizeof(vote_record));
        changed();
    }
    if (next && at == VERSUS_RESULT && g.match.phase == IN_LOBBY) { screen(VERSUS_LOBBY); link_flush(); }
    if (g.match.phase == IN_SONG && g.match.serial != g.begun && g.match.players >> me & 1) begin_song();
    if (g.begun && g.play[me].state < PLAY_DONE) run_song();
    if (me == 0) { lead(start); send_best(); }
    show();
    link_flush();
    room_step(!g.leaving && at == VERSUS_LOBBY ? me == 0 : 0);
}

void versus_frame(void) {
    int a;
    switch (g_step) {
    case OFF: break;
    case WHICH:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a == 0) { ask_role(); break; }
        if (a == 2) { name_ask(); go(NAMING); break; }
        g_step = OFF;
        if (a == 1) home_coop(); else stage_show_menu();
        break;
    case NAMING:
        if (name_asked()) ask_which();
        break;
    case ROLE:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a == 0) host();
        else if (a == 1) { room_ask_for_versus(); go(ASKED); }
        else ask_which();
        break;
    case ASKED:
        room_step(0);
        if (room_backed()) { link_leave(); ask_role(); break; }
        if (!room_asked()) { g.since = now_seconds(); break; }
        look_for_rooms();
        break;
    case FOUND:
        if ((a = chosen()) == DIALOG_WAITING) break;
        if (a >= 0 && a < g.rooms) { link_join(g.room[a]); go(JOINING); }
        else { link_leave(); ask_role(); }
        break;
    case NONE_FOUND:
        if ((a = chosen()) == DIALOG_WAITING) break;
        link_leave();
        if (a == 0) { room_ask_for_versus(); go(ASKED); } else ask_role();
        break;
    case JOINING:
        if (link_now() == LINK_GUEST && link_there() >> link_me() & 1) { room_close(); enter(); }
        else if (link_now() != LINK_JOINING && link_now() != LINK_GUEST) {
            link_leave();
            ask(say("Join a room", "ルームに参加"), say("The room is full, or its song has begun.", "ルームが満員か、演奏が始まっています。"), say("Try again", "もう一度"), say("Back", "戻る"), "");
            go(NONE_FOUND);
        }
        break;
    case IN_ROOM: in_room(); break;
    case GOING_HOME:
        if (stage_now() != STAGE_IDLE) break;
        if (stage_where() == AT_LIST) { if (!g.launched) g.launched = stage_home(); break; }
        if (stage_where() != AT_MENU) break;
        stage_show_menu();
        screen(VERSUS_OFF);
        g_step = OFF;
        break;
    }
}
