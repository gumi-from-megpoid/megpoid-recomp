/* See lyric.h. */
#include "lyric.h"
#include "archive.h"
#include "bimv.h"
#include "settings.h"
#include "song.h"
#include "text.h"
#include "lyric_latin.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

/* A GIM file of one picture: its pixels, and where their number is. */
#define GIM_PIXELS 0x80
#define GIM_WIDTH  0x48
#define GIM_HEIGHT 0x4A

enum { ORIGINAL, ROMAJI, ENGLISH };
typedef struct { uint64_t key; uint32_t bytes; const char *words[3]; } line;

static line *g_line;
static int g_lines, g_room, g_songs, g_songs_english;
static tally *g_reading;

/* ---- reading ------------------------------------------------------------------- */

typedef struct { const char *picture, *words, *latin, *english; } said;
typedef struct { said *p; int n, room; } sayings;

static void say(sayings *all, said one) {
    if (all->n == all->room && !(all->p = realloc(all->p, (size_t)(all->room = all->room * 2 + 64) * sizeof *all->p))) abort();
    all->p[all->n++] = one;
}

/* The lists in the tree that are lines: [tick, '0x...' the picture's name, bar, ?, ?, the words]. */
static void find_lines(const bimv *b, sayings *found) {
    if (b->type != BIMV_LIST && b->type != BIMV_DICT) return;
    if (b->type == BIMV_LIST && b->count >= 6 && b->item[1]->type == BIMV_STRING && !strncasecmp(b->item[1]->s, "0x", 2)) {
        const bimv *w = b->item[b->count - 1];
        if (w->type == BIMV_STRING && w->length > 0) {
            const char *s = str_trim(str_from_sjis(w->s, strnlen(w->s, (size_t)w->length)));
            char *name = str("%s", b->item[1]->s);
            for (char *p = name; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 'a' - 'A';
            if (*s) say(found, (said){ name, s, NULL, NULL });
        }
        return;
    }
    for (int i = 0; i < b->count; i++) find_lines(b->item[i], found);
}

/* The player's words: Japanese, Latin letters, English, with tabs between. 0 if there is no such file. */
static int read_words(const char *path, sayings *own) {
    char *all = read_file(path, NULL);
    if (!all) return 0;
    const char *rest = all;
    for (const char *row; (row = str_cut(&rest, "\r\n")); ) {
        if (!*row || *row == '#') continue;
        const char *part[3] = { "", "", "" };
        for (int i = 0; i < 3 && row; i++) part[i] = str_trim(str_cut(&row, "\t"));
        say(own, (said){ NULL, part[0], part[1], part[2] });
    }
    free(all);
    return 1;
}

static const said *words_of(const sayings *all, const char *words, int before) {
    for (int i = before; i--; ) if (!strcmp(all->p[i].words, words)) return &all->p[i];
    return NULL;
}

static void write_words(const char *path, int song, const sayings *lines) {
    char title[192] = "", artist[192] = "";
    song_title(song, title, artist, sizeof title);
    if (text_english()) text_translated(title, sizeof title);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "# %s\n# Japanese, romaji, English, with a tab between them. Write the English at the end of each line;\n"
               "# the romaji was made by the computer and can be corrected. Read when the game starts.\n", title);
    for (int i = 0; i < lines->n; i++) if (!words_of(lines, lines->p[i].words, i)) fprintf(f, "%s\t%s\t\n", lines->p[i].words, lines->p[i].latin);
    fclose(f);
}

static void read_song(archive *a, int song, const char *folder) {
    size_t n;
    uint8_t *d = archive_get(a, str("SCENEDATA/S%03d/S%03d_LYRICS.MBITS", song, song), &n);
    bimv *tree = d ? bimv_read(d, n) : NULL;
    free(d);
    if (!tree) return;
    sayings lines = { 0 }, own = { 0 };
    find_lines(tree, &lines);
    bimv_free(tree);
    if (!lines.n) { free(lines.p); return; }

    const char *path = str("%s/S%03d.tsv", folder, song);
    const int written = read_words(path, &own);
    for (int i = 0; i < lines.n; i++) {
        said *l = &lines.p[i];
        const said *before = words_of(&lines, l->words, i), *mine = words_of(&own, l->words, own.n);
        l->latin = before ? before->latin : mine && *mine->latin ? mine->latin : lyric_latin(l->words);
        l->english = mine && *mine->english ? mine->english : NULL;
    }
    if (!written) write_words(path, song, &lines);
    int english = 0;
    for (int i = 0; i < lines.n; i++) {
        const said *l = &lines.p[i];
        int again = 0;
        for (int k = 0; k < i && !again; k++) again = !strcmp(lines.p[k].picture, l->picture);
        if (again || !(d = archive_get(a, str("SCENEDATA/S%03d/PSP/%s.GIM", song, l->picture), &n))) continue;
        const uint32_t bytes = n > GIM_PIXELS ? (uint32_t)(d[GIM_WIDTH] | d[GIM_WIDTH + 1] << 8) * (uint32_t)(d[GIM_HEIGHT] | d[GIM_HEIGHT + 1] << 8) : 0;
        if (bytes && bytes <= n - GIM_PIXELS) {
            if (g_lines == g_room && !(g_line = realloc(g_line, (size_t)(g_room = g_room * 2 + 512) * sizeof *g_line))) abort();
            english |= l->english != NULL;
            g_line[g_lines++] = (line){ text_hash(d + GIM_PIXELS, bytes), bytes, { strdup(l->words), strdup(l->latin), l->english ? strdup(l->english) : NULL } };
        }
        free(d);
    }
    free(lines.p);
    free(own.p);
    g_songs++;
    g_songs_english += english;
}

static int by_key(const void *p, const void *q) {
    const line *a = p, *b = q;
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    return !!b->words[ENGLISH] - !!a->words[ENGLISH];      /* of the same line in two songs, the one with English */
}

static void read_all(void *arg) {
    char *dir = arg;
    archive *a = archive_open(dir, "DATA");
    free(dir);
    if (!a) return;
    const char *folder = str("%s/lyrics", settings_data_dir());
    if (!SDL_GetPathInfo(folder, NULL)) {       /* a finished build brings the files, as only a Mac can make them well */
        make_dir(folder);
        const char *with = str("%s/game/lyrics", port_resources());
        int n = 0;
        char **file = SDL_GlobDirectory(with, "*", 0, &n);
        for (int i = 0; i < n; i++) SDL_CopyFile(str("%s/%s", with, file[i]), str("%s/%s", folder, file[i]));
        SDL_free(file);
    }
    for (int i = 0, song; (song = song_number(i)); i++) { void *pool = pool_in(); read_song(a, song, folder); pool_out(pool); }
    archive_close(a);
    qsort(g_line, (size_t)g_lines, sizeof *g_line, by_key);
    fprintf(stderr, "lyrics: %d lines of %d songs, %d with English\n", g_lines, g_songs, g_songs_english);
}

void lyric_start(const char *disc) {
    char *dir;
    if (asprintf(&dir, "%s/PSP_GAME/USRDIR", disc) < 0) return;
    g_reading = tally_new();
    crew_do(crew_new("lyrics", 1), g_reading, read_all, dir);
}

const char *lyric_find(uint64_t key, uint32_t bytes) {
    if (!g_reading) return NULL;
    tally_wait(g_reading, -1);
    int low = 0, high = g_lines;
    while (low < high) { const int mid = (low + high) / 2; if (g_line[mid].key < key) low = mid + 1; else high = mid; }
    if (low == g_lines || g_line[low].key != key || g_line[low].bytes != bytes) return NULL;
    const line *l = &g_line[low];
    const int as = settings_get(SET_LYRICS);
    return l->words[as] ? l->words[as] : l->words[ROMAJI];
}

void lyric_count(int *english, int *all) {
    *english = *all = 0;
    if (!g_reading || tally_wait(g_reading, 0)) return;
    *english = g_songs_english;
    *all = g_songs;
}
