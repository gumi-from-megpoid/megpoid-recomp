/* See caption.h. */

#include "caption.h"
#include "archive.h"
#include "settings.h"
#include "text.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* A VAG file: 48 bytes, of which the rate is the fifth word, high byte first, and blocks of 16 bytes
 * for 28 samples. */
#define VAG_HEADER 48u
#define LINGER 0.6          /* seconds a line stays after it is spoken */
#define SHORTEST 1.6

typedef struct { const char *file, *english, *japanese; } words;
/* The game's own scripts name each file beside what is said in it. Those not here (SYS001 to 007, 011,
 * 013, 014 and 017) are named nowhere. */
static const words WORDS[] = {
    { "CO001", "Good morning!", "おはよう" },
    { "CO002", "Hello!", "こんにちは" },
    { "CO003", "Good evening!", "こんばんは" },
    { "CO004", "Welcome back!", "おかえり" },
    { "CO005", "I'm off!", "いってきまーす" },
    { "CO006", "Have a good day!", "いってらっしゃい" },
    { "CO007", "Yeah!", "うん！" },
    { "CO008", "Mm-hm.", "うん" },
    { "CO009", "Uh-huh, uh-huh.", "うんうん" },
    { "CO010", "Hm?", "ん？" },
    { "CO011", "What's the matter?", "どうしたの？" },
    { "CO012", "Hehe.", "ふふ" },
    { "CO013", "I like it.", "好き" },
    { "CO014", "I love it!", "大好き！" },
    { "CO015", "Hmm...", "うーん…" },
    { "CO016", "Do your best!", "がんばってね" },
    { "CO017", "Thank you!", "ありがとう！" },
    { "CO018", "Thank you.", "ありがとう" },
    { "CO019", "No way!", "だめ" },
    { "SYS008", "Amazing, amazing!", "すごいすごい！" },
    { "SYS009", "You did it!", "やったね" },
    { "SYS010", "Not bad, I guess.", "まあまあかな" },
    { "SYS012", "Here we go!", "いくよー" },
    { "SYS015", "Hey!", "へい" },
    { "SYS016", "Yay!", "イェイ" },
    { "SYS018", "Stop!", "ストップ" },
};
#define COUNT ((int)(sizeof WORDS / sizeof *WORDS))
static const char TONES[] = "ANPSW";

typedef struct { uint64_t key; uint32_t bytes; float seconds; int words; } voice;
static voice g_voice[COUNT * 5];
static atomic_int g_voices;

/* What is being said: the line in the high half, its end in milliseconds of our clock in the low. */
static _Atomic uint64_t g_said;
static _Atomic double g_movie_from, g_movie_last;
static double g_zero;

typedef struct { double from, to; const char *english, *japanese; } title;
/* The four mascots bring in the letters of the company's name one by one. */
static const title OPENING[] = { { 4.0, 9.0, "ParaPhray", "パラフレ" } };
static title *g_own;
static int g_owns;

static double clock_now(void) { return now_seconds() - g_zero; }

/* 1
 * 00:00:01,000 --> 00:00:04,000
 * words */
static void read_srt(const char *path) {
    size_t n = 0;
    char *all = read_file(path, &n);
    if (!all) return;
    const char *rest = all;
    if (!strncmp(rest, "\xEF\xBB\xBF", 3)) rest += 3;
    title *t = calloc(n / 16 + 1, sizeof *t);
    int count = 0;
    for (const char *line; t && (line = str_cut(&rest, "\n")); ) {
        int a, b, c, d, e, f, g, h;
        if (sscanf(line, "%d:%d:%d%*1[,.]%d --> %d:%d:%d%*1[,.]%d", &a, &b, &c, &d, &e, &f, &g, &h) != 8) continue;
        char said[1024] = "";
        size_t at = 0;
        while ((line = str_cut(&rest, "\n")) && *(line = str_trim(line)) && at < sizeof said) at += (size_t)snprintf(said + at, sizeof said - at, "%s%s", at ? " " : "", line);
        const char *s = strdup(said);
        t[count++] = (title){ a * 3600 + b * 60 + c + d / 1000.0, e * 3600 + f * 60 + g + h / 1000.0, s, s };
    }
    free(all);
    g_own = t;
    g_owns = count;
    fprintf(stderr, "captions: %d lines for the opening\n", count);
}

static void read_voices(void *arg) {
    char *dir = arg;
    archive *a = archive_open(dir, "DATA");
    int n = 0;
    for (int i = 0; a && i < COUNT; i++) for (const char *tone = TONES; *tone; tone++) {
        char path[64];
        size_t size;
        snprintf(path, sizeof path, "SOUND/SE/PSP/CO/%s_%c.VAG", WORDS[i].file, *tone);
        uint8_t *d = archive_get(a, path, &size);
        if (d && size > VAG_HEADER && !memcmp(d, "VAGp", 4)) {
            const uint32_t rate = (uint32_t)d[16] << 24 | (uint32_t)d[17] << 16 | (uint32_t)d[18] << 8 | d[19], bytes = (uint32_t)(size - VAG_HEADER);
            g_voice[n++] = (voice){ text_hash(d + VAG_HEADER, bytes), bytes, rate ? bytes / 16 * 28 / (float)rate : 1, i };
        }
        free(d);
    }
    if (a) {
        size_t nsize = 0;
        uint8_t *nd = archive_get(a, "SOUND/SE/PSP/SE021.VAG", &nsize);
        if (nd && nsize > VAG_HEADER && !memcmp(nd, "VAGp", 4)) {
            extern void sas_set_note_sound(uint64_t hash, uint32_t bytes);
            const uint32_t nb = (uint32_t)(nsize - VAG_HEADER);
            sas_set_note_sound(text_hash(nd + VAG_HEADER, nb), nb);
        }
        free(nd);
        archive_close(a);
    }
    free(dir);
    atomic_store(&g_voices, n);
    fprintf(stderr, "captions: %d voices\n", n);
}

void caption_start(const char *disc) {
    g_zero = now_seconds();
    void *pool = pool_in();
    read_srt(str("%s/lyrics/OPENING.srt", settings_data_dir()));
    pool_out(pool);
    char *dir = NULL;
    if (asprintf(&dir, "%s/PSP_GAME/USRDIR", disc) < 0) return;
    crew_do(crew_new("captions", 1), NULL, read_voices, dir);
}

int caption_on_voice(void) {
    const uint32_t at = psp_cpu.r[6], bytes = psp_cpu.r[7];
    const int n = atomic_load(&g_voices);

    for (int i = 0; i < n; i++) {
        const voice *v = &g_voice[i];
        /* The size the game gives may leave out the last blocks, or be that of the whole file. */
        if (bytes + 64 < v->bytes || bytes > v->bytes + 64) continue;
        const uint8_t *p = psp_mem_ptr(at, v->bytes);
        if (!p) continue;

        if (text_hash(p, v->bytes) != v->key) continue;
        const double wait = v->seconds + LINGER;
        const uint64_t end = (uint64_t)((clock_now() + (wait < SHORTEST ? SHORTEST : wait)) * 1000);
        atomic_store(&g_said, (uint64_t)(v->words + 1) << 32 | (end & 0xFFFFFFFFu));
        if (getenv("MEGPOID_CAPTIONS")) fprintf(stderr, "voice: %s at %.2f\n", WORDS[v->words].file, clock_now());
        return 0;
    }
    if (getenv("MEGPOID_CAPTIONS")) fprintf(stderr, "voice: another, %u bytes at %.2f\n", bytes, clock_now());
    return 0;
}

void caption_on_movie(void) {
    const double now = clock_now();
    if (now - atomic_load(&g_movie_last) > 1) atomic_store(&g_movie_from, now);
    atomic_store(&g_movie_last, now);
}

const char *caption_now(void) {
    if (!settings_get(SET_SUBTITLES)) return NULL;
    const double now = clock_now();
    const int english = text_english();
    if (now - atomic_load(&g_movie_last) < 0.3 && atomic_load(&g_movie_last) > 0) {
        const double at = now - atomic_load(&g_movie_from);
        for (int i = 0; i < g_owns; i++) if (at >= g_own[i].from && at < g_own[i].to) return g_own[i].english;
        for (size_t i = 0; i < sizeof OPENING / sizeof *OPENING; i++)
            if (at >= OPENING[i].from && at < OPENING[i].to) return english ? OPENING[i].english : NULL;
        return NULL;
    }
    const uint64_t said = atomic_load(&g_said);
    if (!said || (uint64_t)(now * 1000) >= (said & 0xFFFFFFFFu)) return NULL;
    const words *w = &WORDS[(said >> 32) - 1];
    return english ? w->english : w->japanese;
}
