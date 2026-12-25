/* See scores.h. */
#include "scores.h"
#include "scores_server.h"
#include "dialog.h"
#include "lobby.h"
#include "match.h"
#include "menu.h"
#include "mods.h"
#include "osk.h"
#include "settings.h"
#include "song.h"
#include "stage.h"
#include "text.h"
#include "versus.h"
#include "../port/http.h"
#include "../port/port.h"

#include <psprecomp/mem.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* In the rhythm game's object. */
#define SONG       0x37DCu
#define DIFFICULTY 0x37E0u
/* What the game's result screen shows, as the game adds it up before that. */
#define RESULT 0x08CE1F80u
enum { R_SCORE, R_COMBO, R_COUNT, R_GRADE = 7, R_STATE = 19, CLEARED = 2, FAILED = 4, UNKNOWN = 4 };        /* of a score from the saved game the grade is not known */

/* The song's records in the game's data, and in each: what is there four times is for each difficulty. */
#define GAME  0x08C916A0u
#define SONGS 0x1AF0u
enum { REC_ID = 0x08, REC_BEST = 0x70, REC_COMBO = 0x80, REC_CLEARS = 0xB4 };

#define KEPT      256
#define AT_ONCE   20            /* in one request */
#define SECRET    65
#define FIRST_TRY 60.0          /* seconds until the next one after one that failed, and twice that each time, */
#define LAST_TRY  1800.0        /* up to this */
#define ASKED     "scores_asked"
#define SERVER    "scores_server"
#define FROM_SAVE "scores_from_save"      /* the server that has been given those */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static score g_kept[KEPT];
static int g_count, g_sending, g_loading, g_dead;
static double g_next, g_pause = FIRST_TRY;
static char g_name[VERSUS_NAME], g_told[VERSUS_NAME], g_secret[SECRET];
static top_list g_top;
static atomic_uint g_changes;
static crew *g_crew;

static const char *say(const char *en, const char *ja) { return text_english() ? en : ja; }
unsigned scores_changes(void) { return atomic_load(&g_changes); }
static void changed(void) { atomic_fetch_add(&g_changes, 1); }

/* ---- the server and the player's secret ---------------------------------------- */

/* The secret goes there, so only over HTTPS; but for a server on this computer. */
static int is_address(const char *s) {
    if (!strncmp(s, "https://", 8)) return s[8] != 0;
    return (!strncmp(s, "http://localhost", 16) || !strncmp(s, "http://127.0.0.1", 16)) && (!s[16] || s[16] == ':' || s[16] == '/');
}

void scores_server(char out[SCORES_URL]) {
    const char *test = getenv("MEGPOID_SCORES");
    if (test) snprintf(out, SCORES_URL, "%s", test);
    else settings_text(SERVER, out, SCORES_URL);
    if (!*out) snprintf(out, SCORES_URL, "%s", MEGPOID_SCORES_SERVER);
    for (size_t n = strlen(out); n && out[n - 1] == '/'; ) out[--n] = 0;
    if (!is_address(out)) *out = 0;
}

void scores_ask_server(void) {
    char now[SCORES_URL];
    settings_text(SERVER, now, sizeof now);
    osk_prompt_text(say("Ranking server", "ランキングサーバー"),
                    *MEGPOID_SCORES_SERVER ? say("The address of a server for the online ranking. Leave it empty for the usual one.", "オンラインランキングのサーバーのアドレスです。空欄にすると標準のサーバーになります。")
                                           : say("The address of a server for the online ranking, beginning with https://", "オンラインランキングのサーバーのアドレスです（https://で始まります）。"), now, 120);
}

int scores_asked_server(void) {
    char typed[SCORES_URL];
    const int a = osk_prompted_text(typed, sizeof typed);
    if (a < 0) return 0;
    if (!a) return 1;
    void *pool = pool_in();
    const char *s = str_trim(typed);
    if (*s && !strstr(s, "://")) s = str("https://%s", s);
    if (*s && !is_address(s)) menu_notice("That is no address: it has to begin with https://", "https://で始まるアドレスを入力してください");
    else {
        settings_set_text(SERVER, s);
        pthread_mutex_lock(&g_lock);
        g_top.state = TOP_NOTHING;
        g_dead = 0;
        g_next = 0;
        *g_told = 0;
        pthread_mutex_unlock(&g_lock);
        changed();
    }
    pool_out(pool);
    return 1;
}

/* The server knows the player by it. Made when it is first needed. Not in the settings, which people show each other. */
static const char *secret(int make) {
    if (*g_secret) return g_secret;
    char path[1200];
    snprintf(path, sizeof path, "%s/player.key", settings_data_dir());
    size_t n;
    char *had = read_file(path, &n);
    if (had && strspn(had, "0123456789abcdef") == SECRET - 1) memcpy(g_secret, had, SECRET - 1);
    free(had);
    if (*g_secret || !make) return *g_secret ? g_secret : NULL;
    uint8_t raw[(SECRET - 1) / 2];
    char made[SECRET];
    random_bytes(raw, sizeof raw);
    for (size_t i = 0; i < sizeof raw; i++) snprintf(made + i * 2, 3, "%02x", raw[i]);
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "scores: cannot write %s\n", path); return NULL; }
    fprintf(f, "%s\nWhoever has this file can change your scores in the online ranking. Keep it, and show it to nobody.\n", made);
    if (fclose(f) != 0) return NULL;
    memcpy(g_secret, made, sizeof g_secret);
    return g_secret;
}

/* ---- what is kept ---------------------------------------------------------------- */

static void path_of(char *out, size_t size) { snprintf(out, size, "%s/scores.tsv", settings_data_dir()); }

/* With g_lock. */
static void save(void) {
    char path[1200], part[1220], line[400];
    path_of(path, sizeof path);
    snprintf(part, sizeof part, "%s.new", path);
    if (!g_count) { remove(path); return; }
    FILE *f = fopen(part, "w");
    if (!f) return;
    for (int i = 0; i < g_count; i++) if (score_write(&g_kept[i], line, sizeof line)) fputs(line, f);
    const int bad = ferror(f);
    if (fclose(f) != 0 || bad || rename(part, path) != 0) fprintf(stderr, "scores: cannot save %s\n", path);
}

static void drop(uint32_t song, int level, int up_to) {
    for (int i = 0; i < g_count; i++) if (g_kept[i].song == song && g_kept[i].level == level && g_kept[i].score <= up_to) { g_kept[i] = g_kept[--g_count]; return; }
}

int scores_waiting(void) { pthread_mutex_lock(&g_lock); const int n = g_count; pthread_mutex_unlock(&g_lock); return n; }

/* ---- sending: on the crew's thread ------------------------------------------------ */

static char *ordinal(int n) { const int t = n % 100, o = n % 10; return str("%d%s", n, t > 10 && t < 14 ? "th" : o == 1 ? "st" : o == 2 ? "nd" : o == 3 ? "rd" : "th"); }

static void placed(const char *line, const score *sent, int n) {
    str_cut(&line, "\t");
    int f[6] = { 0 };
    const uint32_t song = (uint32_t)strtoul(line, NULL, 10);
    for (int i = 0; i < 6; i++) { const char *s = str_cut(&line, "\t"); f[i] = s ? atoi(s) : 0; }
    for (int i = 0; i < n; i++) if (sent[i].song == song && sent[i].level == f[1] && sent[i].fresh) {
        if (f[5]) menu_notice(str("Online ranking: %s of %d", ordinal(f[2]), f[3]), str("オンラインランキング：%d人中%d位", f[3], f[2]));
        else menu_notice(str("Online ranking: your best is still %s of %d", ordinal(f[2]), f[3]), str("オンラインランキング：自己ベストは%d人中%d位のままです", f[3], f[2]));
    }
}

static void send_now(void *arg) {
    static char answer[16384];
    static score sent[AT_ONCE];
    char url[SCORES_URL], name[VERSUS_NAME], line[400];
    (void)arg;
    void *pool = pool_in();
    scores_server(url);
    pthread_mutex_lock(&g_lock);
    const int n = g_count < AT_ONCE ? g_count : AT_ONCE;
    memcpy(sent, g_kept, (size_t)n * sizeof *sent);
    memcpy(name, g_name, sizeof name);
    pthread_mutex_unlock(&g_lock);
    const char *who = secret(n > 0);
    int status = 0, again = 0;
    if (who && *url && *name) {
        char *body = str("megpoid 1\nname\t%s\n", name);
        for (int i = 0; i < n; i++) if (score_write(&sent[i], line, sizeof line)) body = str("%s%s", body, line);
        status = http_ask("POST", str("%s/v1/scores", url), who, body, answer, sizeof answer);
    }
    pthread_mutex_lock(&g_lock);
    if (status == 200 && !strncmp(answer, "ok\n", 3)) {
        for (int i = 0; i < n; i++) drop(sent[i].song, sent[i].level, sent[i].score);
        memcpy(g_told, name, sizeof g_told);
        g_pause = FIRST_TRY;
        g_next = 0;
        if (g_top.state == TOP_THERE) g_top.state = TOP_NOTHING;        /* it may have changed */
        if (n) save();
        again = g_count > 0;
    } else {
        fprintf(stderr, "scores: not sent (%d %.80s)\n", status, answer);
        /* What the server does not want now it will not want later. */
        g_dead = status >= 400 && status < 500 && status != 429 && status != 404;
        g_next = now_seconds() + g_pause;
        g_pause = g_pause * 2 < LAST_TRY ? g_pause * 2 : LAST_TRY;
    }
    g_sending = 0;
    pthread_mutex_unlock(&g_lock);
    if (status == 200) {
        const char *rest = answer, *l;
        while ((l = str_cut(&rest, "\n"))) {
            if (!strncmp(l, "place\t", 6)) placed(l, sent, n);
            if (!strncmp(l, "refused\t", 8)) fprintf(stderr, "scores: the server has %s\n", l);
        }
    }
    pool_out(pool);
    changed();
    if (again) scores_send();
}

void scores_send(void) {
    char url[SCORES_URL];
    scores_server(url);
    pthread_mutex_lock(&g_lock);
    const int go = g_crew && settings_get(SET_SCORES) && *url && *g_name && !g_sending && !g_dead && now_seconds() >= g_next && (g_count || (*g_told && strcmp(g_told, g_name)));
    if (go) g_sending = 1;
    pthread_mutex_unlock(&g_lock);
    if (go) crew_do(g_crew, NULL, send_now, NULL);
}

static void forget_now(void *arg) {
    char url[SCORES_URL], answer[256] = "";
    (void)arg;
    void *pool = pool_in();
    scores_server(url);
    const char *who = secret(0);
    const int status = who ? http_ask("DELETE", str("%s/v1/player", url), who, NULL, answer, sizeof answer) : 200;
    if (status == 200) {
        pthread_mutex_lock(&g_lock);
        g_top.state = TOP_NOTHING;
        *g_told = 0;
        pthread_mutex_unlock(&g_lock);
        menu_notice("Your scores have been deleted from the server", "サーバーからスコアを削除しました");
    } else menu_notice("The server cannot be reached: nothing was deleted", "サーバーに接続できません。削除されていません");
    pool_out(pool);
    changed();
}
void scores_forget(void) {
    settings_set_text(FROM_SAVE, "");
    settings_set(SET_SCORES, 0);            /* or they would soon be there again */
    if (g_crew) crew_do(g_crew, NULL, forget_now, NULL);
}

/* ---- the rankings ------------------------------------------------------------------ */

static void load_now(void *arg) {
    static char answer[32768];
    static top_list got;
    char url[SCORES_URL];
    (void)arg;
    void *pool = pool_in();
    scores_server(url);
    pthread_mutex_lock(&g_lock);
    const uint32_t song = g_top.song;
    const int level = g_top.level;
    pthread_mutex_unlock(&g_lock);
    const int status = *url ? http_ask("GET", str("%s/v1/top?song=%u&level=%d&count=%d", url, song, level, TOP_ROWS), secret(0), NULL, answer, sizeof answer) : 0;
    got = (top_list){ .song = song, .level = level };
    got.state = status == 200 && top_read(answer, &got) ? TOP_THERE : TOP_FAILED;
    pthread_mutex_lock(&g_lock);
    const int still = g_top.song == song && g_top.level == level;
    if (still) g_top = got;
    else crew_do(g_crew, NULL, load_now, NULL);         /* the player has gone on to another */
    g_loading = !still;
    pthread_mutex_unlock(&g_lock);
    pool_out(pool);
    changed();
}

void scores_want(uint32_t song, int level, int again) {
    pthread_mutex_lock(&g_lock);
    if (g_top.song != song || g_top.level != level || g_top.state == TOP_NOTHING || (again && g_top.state != TOP_LOADING)) {
        g_top = (top_list){ .song = song, .level = level, .state = TOP_LOADING };
        if (!g_loading && g_crew) { g_loading = 1; crew_do(g_crew, NULL, load_now, NULL); }
    }
    pthread_mutex_unlock(&g_lock);
    changed();
}

void scores_top(top_list *out) { pthread_mutex_lock(&g_lock); *out = g_top; pthread_mutex_unlock(&g_lock); }

/* ---- the game's thread --------------------------------------------------------------- */

void scores_on_result(unsigned rhythm) {
    score s = { .fresh = 1 };
    char artist[128];
    uint32_t r[20];
    for (int i = 0; i < 20; i++) r[i] = psp_read32(RESULT + (uint32_t)i * 4);
    const int number = (int)psp_read32(rhythm + SONG);
    s.level = (int)psp_read32(rhythm + DIFFICULTY);
    s.score = (int)r[R_SCORE];
    s.combo = (int)r[R_COMBO];
    s.grade = (int)r[R_GRADE];
    for (int i = 0; i < 5; i++) s.count[i] = (int)r[R_COUNT + i];
    fprintf(stderr, "result: song %d, difficulty %d, score %d, combo %d, %d %d %d %d %d, grade %d, state %u\n", number, s.level, s.score, s.combo,
            s.count[0], s.count[1], s.count[2], s.count[3], s.count[4], s.grade, r[R_STATE]);
    if (r[R_STATE] != CLEARED || s.grade >= FAILED || s.score <= 0 || s.level < 1 || s.level > 4 || mods_changed_chart(number)) return;
    if (!song_title(number, s.title, artist, sizeof s.title)) return;
    s.song = match_key(number, s.title);
    if (!(s.song >> 31)) *s.title = 0;                  /* the server knows the game's own */
    if (strpbrk(s.title, "\t\r\n")) return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_count; i++) g_kept[i].fresh = 0;
    if (score_keep(g_kept, &g_count, KEPT, &s)) save();
    g_next = 0;
    pthread_mutex_unlock(&g_lock);
    changed();
}

/* The bests that the saved game had before, once. It does not keep how they came about. */
static void add_saved(void) {
    char url[SCORES_URL], had[SCORES_URL], artist[128];
    if (!settings_get(SET_SCORES)) return;
    scores_server(url);
    settings_text(FROM_SAVE, had, sizeof had);
    const uint32_t game = psp_read32(GAME), from = game ? psp_read32(game + SONGS) : 0, to = from ? psp_read32(game + SONGS + 4) : 0;
    if (!*url || !strcmp(url, had) || to <= from || to - from > 4096) return;
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (uint32_t at = from; at < to; at += 4) {
        const uint32_t r = psp_read32(at);
        const int number = (int)psp_read32(r + REC_ID);
        score s = { .grade = UNKNOWN };
        if (mods_changed_chart(number) || !song_title(number, s.title, artist, sizeof s.title) || strpbrk(s.title, "\t\r\n")) continue;
        s.song = match_key(number, s.title);
        if (!(s.song >> 31)) *s.title = 0;
        for (s.level = 1; s.level <= 4; s.level++) {
            const uint32_t i = (uint32_t)(s.level - 1) * 4;
            s.score = (int)psp_read32(r + REC_BEST + i);
            s.combo = (int)psp_read32(r + REC_COMBO + i);
            if (s.score > 0 && s.combo >= 0 && psp_read32(r + REC_CLEARS + i)) n += score_keep(g_kept, &g_count, KEPT, &s);
        }
    }
    if (n) save();
    pthread_mutex_unlock(&g_lock);
    if (n) settings_set_text(FROM_SAVE, url);       /* they are in the file now, which is sent until all of it is */
}

/* The first time there is something to send, back from the song. */
static void ask_once(void) {
    static int asking;
    char url[SCORES_URL], done[8];
    if (asking) {
        const int a = dialog_answer();
        if (a == DIALOG_WAITING && dialog_is_open()) return;
        asking = 0;
        settings_set_text(ASKED, "1");
        if (a == 0) settings_set(SET_SCORES, 1);
        return;
    }
    if ((stage_where() != AT_LIST && stage_where() != AT_MENU) || !stage_settled() || stage_now() != STAGE_IDLE || dialog_is_open() || osk_is_open() || menu_is_open() || lobby_is_open()) return;
    if (settings_get(SET_SCORES) || !scores_waiting()) return;
    settings_text(ASKED, done, sizeof done);
    scores_server(url);
    if (*done || !*url) return;
    dialog d = { .first = 0 };
    snprintf(d.title, sizeof d.title, "%s", say("Online ranking", "オンラインランキング"));
    snprintf(d.text, sizeof d.text, say("Send your best scores to the online ranking?\n\nEverybody can see them there, with your name: %s.\nYou can change your mind, the name, and delete your scores at any time under Ranking in the main menu.",
             "ベストスコアをオンラインランキングに送信しますか？\n\nスコアとあなたの名前（%s）は誰でも見ることができます。\n設定や名前の変更、スコアの削除はメインメニューの「ランキング」でいつでもできます。"), g_name);
    snprintf(d.choice[0], sizeof d.choice[0], "%s", say("Send them", "送信する"));
    snprintf(d.choice[1], sizeof d.choice[1], "%s", say("No", "しない"));
    dialog_open(&d);
    asking = 1;
}

void scores_frame(void) {
    static int frames;
    ask_once();
    if (++frames % 60) return;
    if (stage_where() == AT_MENU || stage_where() == AT_LIST) {
        char name[VERSUS_NAME];
        versus_own_name(name, sizeof name);
        for (char *p = name; *p; p++) if ((uint8_t)*p < ' ') *p = ' ';
        pthread_mutex_lock(&g_lock);
        memcpy(g_name, name, sizeof g_name);
        pthread_mutex_unlock(&g_lock);
    }
    if (stage_where() == AT_MENU && stage_settled()) add_saved();
    scores_send();
}

void scores_start(void) {
    char path[1200];
    score s;
    path_of(path, sizeof path);
    char *all = read_file(path, NULL);
    void *pool = pool_in();
    const char *rest = all, *line;
    while (rest && (line = str_cut(&rest, "\n"))) if (score_read(line, &s)) score_keep(g_kept, &g_count, KEPT, &s);
    pool_out(pool);
    free(all);
    g_crew = crew_new("scores", 1);
}
