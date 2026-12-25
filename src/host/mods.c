#include "mods.h"
#include "archive.h"
#include "art.h"
#include "bimv.h"
#include "settings.h"
#include "song.h"
#include "text.h"
#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>

#include <dirent.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MODS 256
#define PATHS 1200
#define BUILD "5"                      /* changes when what is built from the same mods does */
#define SONGS 150                      /* what a saved game has room for */
#define DUMP_MOST (512u * 1024)        /* larger ones are pictures of a movie */

typedef struct { uint64_t key; uint32_t bytes; int mod; char *path; } picture;   /* bytes 0: whatever length it has */

static mod_info g_mod[MODS];
static int g_was_on[MODS], g_count;
static picture *g_picture;
static int g_pictures, g_lengths;
static uint32_t g_length[64];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint g_changes;
static char g_folder[PATHS], g_dump[PATHS], g_built[PATHS];

int  mods_count(void) { return g_count; }
const mod_info *mods_info(int i) { return &g_mod[i]; }
const char *mods_folder(void) { return g_folder; }
unsigned mods_changes(void) { return atomic_load(&g_changes); }

int mods_need_restart(void) {
    for (int i = 0; i < g_count; i++) if (g_mod[i].on != g_was_on[i] && (g_mod[i].files || g_mod[i].songs)) return 1;
    return 0;
}

static void off_key(int i, char key[160]) { snprintf(key, 160, "mod_off:%.50s", g_mod[i].folder); }

void mods_enable(int i, int on) {
    char key[160];
    off_key(i, key);
    pthread_mutex_lock(&g_lock);
    g_mod[i].on = on;
    pthread_mutex_unlock(&g_lock);
    atomic_fetch_add(&g_changes, 1);
    settings_set_text(key, on ? "" : "1");
}

/* ---- folders ------------------------------------------------------------------ */

static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

/* What is in a folder, in order, without the hidden. */
static char **list_folder(const char *path, int *count) {
    char **names = NULL;
    int n = 0, room = 0;
    DIR *d = opendir(path);
    for (struct dirent *e; d && (e = readdir(d)); ) {
        if (*e->d_name == '.') continue;
        if (n == room) {
            char **more = realloc(names, (size_t)(room = room ? room * 2 : 32) * sizeof *names);
            if (!more) abort();
            names = more;
        }
        names[n++] = strdup(e->d_name);
    }
    if (d) closedir(d);
    if (n) qsort(names, (size_t)n, sizeof *names, by_name);
    *count = n;
    return names;
}
static void free_list(char **names, int n) { while (n--) free(names[n]); free(names); }

static int is_folder(const char *path) { struct stat s; return stat(path, &s) == 0 && S_ISDIR(s.st_mode); }
static int is_file(const char *path) { struct stat s; return stat(path, &s) == 0 && S_ISREG(s.st_mode); }

/* Every file in and below a folder: `inside` is its path from there. */
typedef void on_file(void *to, const char *path, const char *inside);
static void walk(const char *folder, const char *inside, on_file *f, void *to, int depth) {
    int n;
    char **names = depth < 12 ? list_folder(folder, &n) : (n = 0, NULL);
    for (int i = 0; i < n; i++) {
        char path[PATHS], sub[PATHS];
        snprintf(path, sizeof path, "%s/%s", folder, names[i]);
        snprintf(sub, sizeof sub, "%s%s%s", inside, *inside ? "/" : "", names[i]);
        if (is_folder(path)) walk(path, sub, f, to, depth + 1);
        else if (is_file(path)) f(to, path, sub);
    }
    free_list(names, n);
}

static void make_folders(const char *path) {
    char part[PATHS];
    snprintf(part, sizeof part, "%s", path);
    for (char *p = part + 1; *p; p++) if (*p == '/') { *p = 0; make_dir(part); *p = '/'; }
    make_dir(part);
}

#ifdef _WIN32
#define LOOK_AT stat                 /* link_file makes no links to folders there */
#else
#define LOOK_AT lstat
#endif

/* Takes away a folder this module made; links are not followed. */
static void remove_built(const char *path) {
    int n;
    char **names = list_folder(path, &n);
    for (int i = 0; i < n; i++) {
        char sub[PATHS];
        struct stat s;
        snprintf(sub, sizeof sub, "%s/%s", path, names[i]);
        if (LOOK_AT(sub, &s) == 0 && S_ISDIR(s.st_mode)) remove_built(sub); else unlink(sub);
    }
    free_list(names, n);
    rmdir(path);
}

/* ---- pictures ------------------------------------------------------------------- */

static void add_picture(uint64_t key, uint32_t bytes, int mod, const char *path) {
    picture *more = realloc(g_picture, (size_t)(g_pictures + 1) * sizeof *more);
    if (!more) return;
    g_picture = more;
    g_picture[g_pictures++] = (picture){ key, bytes, mod, strdup(path) };
    int k = 0;
    while (k < g_lengths && g_length[k] != bytes) k++;
    if (bytes && k == g_lengths && g_lengths < 64) g_length[g_lengths++] = bytes;
}

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* The pixels of a GIM file. */
static const uint8_t *gim_pixels(const uint8_t *d, size_t n, uint32_t *bytes) {
    for (size_t p = 16; p + 16 <= n; ) {
        const uint32_t kind = d[p] | (uint32_t)d[p + 1] << 8, size = le32(d + p + 4), data = le32(d + p + 12);
        if (kind == 2 || kind == 3) { p += data ? data : 16; continue; }     /* these hold the others */
        if (kind == 4 && p + data + 0x40 <= n) {
            const uint8_t *h = d + p + data;
            const uint32_t w = h[8] | (uint32_t)h[9] << 8, rows = h[10] | (uint32_t)h[11] << 8, bits = h[12] | (uint32_t)h[13] << 8;
            const uint32_t across = h[14] | (uint32_t)h[15] << 8, down = h[16] | (uint32_t)h[17] << 8, at = le32(h + 0x1C);
            if (!across || !down) return NULL;
            const uint32_t pitch = ((w * bits + 7) / 8 + across - 1) / across * across, all = (rows + down - 1) / down * down;
            *bytes = pitch * all;
            return (size_t)(h - d) + at + *bytes <= n ? h + at : NULL;
        }
        if (!size) return NULL;
        p += size;
    }
    return NULL;
}

typedef struct { int mod; archive *data; } picture_from;

/* textures/<key>.png and <key>_<bytes>.png, or by the name of the game's file: textures/UI/PSP/LOGO.png. */
static void find_picture(void *to, const char *path, const char *inside) {
    const picture_from *f = to;
    const char *name = strrchr(inside, '/'), *dot = strrchr(inside, '.');
    char *end;
    name = name ? name + 1 : inside;
    if (!dot || dot < name) return;
    const uint64_t key = strtoull(name, &end, 16);
    if (end == name + 16 && (end == dot || *end == '_')) {
        add_picture(key, *end == '_' ? (uint32_t)strtoul(end + 1, NULL, 10) : 0, f->mod, path);
        if (f->mod >= 0) g_mod[f->mod].pictures++;
        return;
    }
    char game[PATHS];
    size_t n;
    uint32_t bytes;
    snprintf(game, sizeof game, "%.*s.GIM", (int)(dot - inside), inside);
    uint8_t *d = f->data ? archive_get(f->data, game, &n) : NULL;
    const uint8_t *px = d ? gim_pixels(d, n, &bytes) : NULL;
    if (px) { add_picture(text_hash(px, bytes), bytes, f->mod, path); g_mod[f->mod].pictures++; }
    else fprintf(stderr, "mods: %s: the game has no picture %s\n", g_mod[f->mod].folder, game);
    free(d);
}

char *mods_texture(uint32_t data, uint32_t bytes) {
    char *path = NULL;
    pthread_mutex_lock(&g_lock);
    /* Of mods that change the same one the last wins. */
    for (int l = -1; g_pictures && !path && l < g_lengths; l++) {
        const uint32_t n = l < 0 ? bytes : g_length[l];
        if (l >= 0 && (n == bytes || (uint64_t)n * 4 < bytes || n > (uint64_t)bytes * 4)) continue;
        const void *at = psp_mem_ptr(data, n);
        if (!at) continue;
        const uint64_t key = text_hash(at, n);
        for (int i = g_pictures; i-- && !path; )
            if (g_picture[i].key == key && (g_picture[i].bytes == n || (l < 0 && !g_picture[i].bytes)) && (g_picture[i].mod < 0 || g_mod[g_picture[i].mod].on))
                path = strdup(g_picture[i].path);
    }
    pthread_mutex_unlock(&g_lock);
    return path;
}

void mods_dump(uint32_t data, uint32_t bytes, const uint32_t *px, int w, int h) {
    if (!settings_get(SET_DUMP) || bytes > DUMP_MOST || !*g_dump) return;
    const void *at = psp_mem_ptr(data, bytes);
    char path[PATHS + 64];
    if (!at) return;
    snprintf(path, sizeof path, "%s/%016llx.png", g_dump, (unsigned long long)text_hash(at, bytes));
    if (access(path, F_OK) == 0) return;
    make_dir(g_dump);
    art_save(path, px, w, h);
}

/* ---- the game's files ------------------------------------------------------------- */

typedef struct { int mod; archive *data, *sound; } files_to;

static int in_sound(const char *path) { return !strncasecmp(path, "SOUND/STREAM/", 13) || !strncasecmp(path, "MOVIES/", 7); }

static void put_file(void *to, const char *path, const char *inside) {
    const files_to *f = to;
    size_t n;
    uint8_t *d = (uint8_t *)read_file(path, &n);
    if (!d || !archive_put(in_sound(inside) ? f->sound : f->data, inside, d, n)) fprintf(stderr, "mods: %s: cannot add %s\n", g_mod[f->mod].folder, inside);
    free(d);
}

static void stamp_file(void *to, const char *path, const char *inside) {
    struct stat s;
    char line[PATHS + 64];
    if (stat(path, &s)) return;
    uint64_t *h = to;
    const int n = snprintf(line, sizeof line, "%016llx %s %lld %lld", (unsigned long long)*h, inside, (long long)s.st_size, (long long)s.st_mtime);
    *h = text_hash(line, (uint32_t)(n < (int)sizeof line ? n : (int)sizeof line - 1));
}

/* SCENEDATA/S001/S001.MBITS is a song's notes, and S001_TABLE.MBITS its tempo. */
static uint8_t g_other_notes[128];
static void find_notes(void *to, const char *path, const char *inside) {
    (void)to; (void)path;
    const size_t n = strlen(inside);
    if (strncasecmp(inside, "SCENEDATA/S", 11) || n < 6 || strcasecmp(inside + n - 6, ".MBITS") || strcasestr(inside, "_LYRICS")) return;
    const int song = atoi(inside + 11);
    if (song > 0 && song < (int)sizeof g_other_notes) g_other_notes[song] = 1;
}
int mods_changed_chart(int song) { return song > 0 && song < (int)sizeof g_other_notes && g_other_notes[song]; }

static void count_file(void *to, const char *path, const char *inside) { (void)path; (void)inside; ++*(int *)to; }

/* A folder that shows what is in another, but for some names. */
static void show_same(const char *from, const char *to, const char *const *but, int buts) {
    int n;
    char **names = list_folder(from, &n);
    make_folders(to);
    for (int i = 0; i < n; i++) {
        char a[PATHS], b[PATHS];
        int skip = 0;
        for (int k = 0; k < buts; k++) skip |= !strcmp(names[i], but[k]);
        if (skip) continue;
        snprintf(a, sizeof a, "%s/%s", from, names[i]);
        snprintf(b, sizeof b, "%s/%s", to, names[i]);
        if (link_file(a, b) != 0) fprintf(stderr, "mods: cannot link %s\n", b);
    }
    free_list(names, n);
}

static bimv *read_tree(archive *a, const char *path) {
    size_t n;
    uint8_t *d = archive_get(a, path, &n);
    bimv *b = d ? bimv_read(d, n) : NULL;
    free(d);
    return b;
}

static void put_tree(archive *a, const char *path, const bimv *b) {
    size_t n;
    uint8_t *d = bimv_write(b, &n);
    archive_put(a, path, d, n);
    free(d);
}

/* Each folder with a song.ini: songs/<name>, or the mod itself. */
static int songs_of(int mod, void (*each)(void *, const char *), void *to) {
    char path[PATHS], ini[PATHS];
    int n, songs = 0;
    snprintf(path, sizeof path, "%s/%s", g_folder, g_mod[mod].folder);
    snprintf(ini, sizeof ini, "%s/song.ini", path);
    if (is_file(ini)) { songs++; if (each) each(to, path); }
    snprintf(path, sizeof path, "%s/%s/songs", g_folder, g_mod[mod].folder);
    char **names = list_folder(path, &n);
    for (int i = 0; i < n; i++) {
        char song[PATHS];
        snprintf(song, sizeof song, "%s/%s", path, names[i]);
        snprintf(ini, sizeof ini, "%s/song.ini", song);
        if (is_file(ini)) { songs++; if (each) each(to, song); }
    }
    free_list(names, n);
    return songs;
}

typedef struct { archive *data, *sound; bimv *list, *owned; int count; char pictures[PATHS]; } songs_to;
static void add_song(void *to, const char *folder) {
    songs_to *s = to;
    if (s->count == SONGS) { fprintf(stderr, "mods: more than %d songs: %s is left out\n", SONGS, folder); return; }
    const int number = song_build(folder, s->data, s->sound, s->list, s->pictures);
    if (!number) return;
    s->count++;
    if (!s->owned) return;
    char id[16];
    snprintf(id, sizeof id, "%d", number);
    bimv *have = bimv_new(BIMV_DICT);
    bimv_set(have, "id_", bimv_string(id));
    bimv_set(have, "new_", bimv_string("1"));
    bimv_set(have, "num_", bimv_string("1"));
    bimv_add(s->owned, have);
}

/* The disc folder with the mods in it, in `built`. 0 if nothing went wrong. */
static int build(const char *disc, const char *built, archive *data, archive *sound) {
    static const char *const ARCHIVES[] = { "DATA.IDX", "DATA.ZIP", "STATIC.IDX", "STATIC.ZIP" }, *const USRDIR[] = { "USRDIR" }, *const GAME[] = { "PSP_GAME" };
    char from[PATHS], to[PATHS];
    songs_to s = { data, sound, read_tree(data, SONG_LIST), read_tree(data, SONG_OWNED), 0, "" };
    snprintf(s.pictures, sizeof s.pictures, "%s/pictures", built);
    make_folders(s.pictures);
    for (int i = 0; i < g_count; i++) {
        if (!g_mod[i].on) continue;
        files_to f = { i, data, sound };
        snprintf(from, sizeof from, "%s/%s/files", g_folder, g_mod[i].folder);
        walk(from, "", put_file, &f, 0);
    }
    int songs = 0;
    for (int i = 0; i < g_count && s.list; i++) if (g_mod[i].on && g_mod[i].songs) songs += songs_of(i, add_song, &s);
    if (songs) { put_tree(data, SONG_LIST, s.list); if (s.owned) put_tree(data, SONG_OWNED, s.owned); }
    bimv_free(s.list);
    bimv_free(s.owned);

    show_same(disc, built, GAME, 1);
    snprintf(from, sizeof from, "%s/PSP_GAME", disc);
    snprintf(to, sizeof to, "%s/PSP_GAME", built);
    show_same(from, to, USRDIR, 1);
    snprintf(from, sizeof from, "%s/PSP_GAME/USRDIR", disc);
    snprintf(to, sizeof to, "%s/PSP_GAME/USRDIR", built);
    show_same(from, to, ARCHIVES, 4);
    return archive_save(data, to) || archive_save(sound, to);
}

/* ---- saved games ------------------------------------------------------------------- */

/* A saved game has 60000 bytes, about a quarter of them used, and in them the songs the player has: how
 * many, and for each what is below. The rest follows right after. */
#define SAVE_SIZE   60000
#define RECORD      196u
#define RECORD_WORD(r, n) ((r) + (n) * 4)
enum { NEW = 33, HAVE = 34, TITLE = 45, ID = 47 };    /* words of a record */

/* Records of songs whose mods were off when the game was loaded, one after another. */
static void kept_path(char path[PATHS]) { snprintf(path, PATHS, "%s/mod_songs.sav", settings_data_dir()); }

static uint8_t *kept_find(uint8_t *kept, size_t size, uint32_t id) {
    for (size_t p = 0; p + RECORD <= size; p += RECORD) if (le32(RECORD_WORD(kept + p, ID)) == id) return kept + p;
    return NULL;
}

static int in_game(uint32_t id) { for (int i = 0, n; (n = song_number(i)); i++) if ((uint32_t)n == id) return 1; return 0; }

int mods_on_load(void) {
    uint8_t *block = psp_mem_ptr(psp_cpu.r[4], SAVE_SIZE / 2);
    if (!block) return 0;
    uint32_t count = le32(block);
    const uint32_t had = count;
    if (!count || count > 30 + SONGS || 4 + count * RECORD > SAVE_SIZE / 2 + RECORD * SONGS) return 0;
    char path[PATHS];
    size_t size = 0;
    kept_path(path);
    uint8_t *kept = (uint8_t *)read_file(path, &size);
    int changed = 0;
    /* How much of the memory is this saved game's: the block starts a few hundred bytes into it. */
    const uint32_t room = SAVE_SIZE - 1024;
    if (!psp_mem_ptr(psp_cpu.r[4], room)) { free(kept); return 0; }

    for (uint32_t i = 0; i < count; ) {
        uint8_t *r = block + 4 + i * RECORD;
        const uint32_t id = le32(RECORD_WORD(r, ID));
        if (id < SONG_FIRST_NEW || in_game(id)) { i++; continue; }
        uint8_t *slot = kept_find(kept, size, id);
        if (!slot) {
            uint8_t *more = realloc(kept, size + RECORD);
            if (!more) break;
            kept = more;
            slot = kept + size;
            size += RECORD;
        }
        memcpy(slot, r, RECORD);
        changed = 1;
        memmove(r, r + RECORD, room - (size_t)(r + RECORD - block));
        memset(block + room - RECORD, 0, RECORD);
        count--;
    }
    if (changed) {
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(kept, 1, size, f); fclose(f); }
    }
    for (int i = 0, id; (id = song_number(i)); i++) {
        if (id < SONG_FIRST_NEW) continue;
        int there = 0;
        for (uint32_t k = 0; k < count && !there; k++) there = le32(RECORD_WORD(block + 4 + k * RECORD, ID)) == (uint32_t)id;
        if (there) continue;
        /* Only over nothing. */
        int empty = 1;
        for (uint32_t k = room - RECORD; k < room; k++) empty &= !block[k];
        if (!empty) { fprintf(stderr, "mods: the saved game has no room for more songs\n"); break; }
        uint8_t *r = block + 4 + count * RECORD;
        const uint8_t *old = kept_find(kept, size, (uint32_t)id);
        memmove(r + RECORD, r, room - RECORD - (size_t)(r - block));
        if (old) memcpy(r, old, RECORD);
        else {
            /* Like a song just bought and never played. */
            memcpy(r, block + 4, RECORD);
            memset(r, 0, TITLE * 4);
            *RECORD_WORD(r, NEW) = *RECORD_WORD(r, HAVE) = 1;
            for (int b = 0; b < 4; b++) RECORD_WORD(r, ID)[b] = (uint8_t)((uint32_t)id >> b * 8);
        }
        count++;
    }
    for (int b = 0; b < 4; b++) block[b] = (uint8_t)(count >> b * 8);
    if (count != had || changed) fprintf(stderr, "mods: the saved game had %u songs, now %u\n", had, count);
    free(kept);
    return 0;
}

/* ---- the start ---------------------------------------------------------------------- */

static void read_info(int i) {
    char path[PATHS], line[512], key[160], off[8];
    mod_info *m = &g_mod[i];
    snprintf(m->name, sizeof m->name, "%s", m->folder);
    snprintf(path, sizeof path, "%s/%s/mod.ini", g_folder, m->folder);
    FILE *f = fopen(path, "r");
    char author[96] = "", about[200] = "";
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *v = strchr(line, '=');
        if (!v) continue;
        char *e = v;
        *v++ = 0;
        while (e > line && e[-1] == ' ') *--e = 0;
        v += strspn(v, " ");
        if (!strcasecmp(line, "name") && *v) snprintf(m->name, sizeof m->name, "%s", v);
        if (!strcasecmp(line, "author")) snprintf(author, sizeof author, "%s", v);
        if (!strcasecmp(line, "about")) snprintf(about, sizeof about, "%s", v);
    }
    if (f) fclose(f);
    snprintf(m->about, sizeof m->about, "%s%s%s%s", about, *about && *author ? " " : "", *author ? "By " : "", author);
    if (*author) strncat(m->about, ".", sizeof m->about - strlen(m->about) - 1);
    off_key(i, key);
    settings_text(key, off, sizeof off);
    g_was_on[i] = m->on = !*off;
    snprintf(path, sizeof path, "%s/%s/files", g_folder, m->folder);
    walk(path, "", count_file, &m->files, 0);
    m->songs = songs_of(i, NULL, NULL);
}

/* The pictures of the menus are one piece near the end of the archive, and the song list reads some of them in the
 * middle of a movement. Once read, the system has them in memory, also where the disk is slow. */
#define MENUS_AT 185000000L
#define MENUS_MOST (64 << 20)

static void *read_ahead_main(void *arg) {
    FILE *f = fopen(arg, "rb");
    char *part = malloc(1 << 18);
    if (f && part && !fseek(f, MENUS_AT, SEEK_SET))
        for (int n = 0; n < MENUS_MOST && fread(part, 1, 1 << 18, f) == 1 << 18; n += 1 << 18) sleep_seconds(0.001);
    free(part);
    if (f) fclose(f);
    free(arg);
    return NULL;
}

static void read_ahead(const char *usrdir) {
    char path[PATHS + 16];
    snprintf(path, sizeof path, "%s/DATA.ZIP", usrdir);
    char *copy = strdup(path);
    pthread_t thread;
    if (copy && !pthread_create(&thread, NULL, read_ahead_main, copy)) pthread_detach(thread);
    else free(copy);
}

const char *mods_start(const char *disc) {
    char path[PATHS], stamp[PATHS];
    int n;
    snprintf(g_folder, sizeof g_folder, "%s/mods", settings_data_dir());
    snprintf(g_dump, sizeof g_dump, "%s/textures", settings_data_dir());
    snprintf(g_built, sizeof g_built, "%s/cache/mods", settings_data_dir());
    make_dir(g_folder);
    char **names = list_folder(g_folder, &n);
    for (int i = 0; i < n && g_count < MODS; i++) {
        snprintf(path, sizeof path, "%s/%s", g_folder, names[i]);
        if (!is_folder(path) || strlen(names[i]) >= sizeof g_mod->folder) continue;
        snprintf(g_mod[g_count].folder, sizeof g_mod->folder, "%s", names[i]);
        read_info(g_count++);
    }
    free_list(names, n);

    snprintf(path, sizeof path, "%s/PSP_GAME/USRDIR", disc);
    archive *data = archive_open(path, "DATA"), *sound = archive_open(path, "STATIC");
    int wanted = 0;
    uint64_t now = text_hash(BUILD, sizeof BUILD);
    for (int i = 0; i < g_count; i++) {
        picture_from f = { i, data };
        snprintf(path, sizeof path, "%s/%s/textures", g_folder, g_mod[i].folder);
        walk(path, "", find_picture, &f, 0);
        if (!g_mod[i].on || !(g_mod[i].files || g_mod[i].songs)) continue;
        wanted = 1;
        snprintf(path, sizeof path, "%s/%s", g_folder, g_mod[i].folder);
        walk(path, path, stamp_file, &now, 0);
        snprintf(path, sizeof path, "%s/%s/files", g_folder, g_mod[i].folder);
        walk(path, "", find_notes, NULL, 0);
    }
    const char *use = disc;
    if (wanted && data && sound) {
        /* Made again only when something in it has changed. */
        char text[32] = "", want[32];
        snprintf(path, sizeof path, "%s/PSP_GAME/USRDIR/DATA.ZIP", disc);
        stamp_file(&now, path, path);
        snprintf(want, sizeof want, "%016llx", (unsigned long long)now);
        snprintf(stamp, sizeof stamp, "%s/made", g_built);
        FILE *f = fopen(stamp, "r");
        if (f) { if (!fgets(text, sizeof text, f)) *text = 0; fclose(f); }
        if (strcmp(text, want)) {
            unlink(stamp);
            remove_built(g_built);
            fprintf(stderr, "mods: putting the game together with its mods\n");
            if (build(disc, g_built, data, sound) == 0 && (f = fopen(stamp, "w"))) { fputs(want, f); fclose(f); use = g_built; }
            else fprintf(stderr, "mods: that failed, and the game runs without files and songs of mods\n");
        } else use = g_built;
    } else if (wanted) fprintf(stderr, "mods: the disc folder has no archive that mods could be added to\n");
    archive_close(data);
    archive_close(sound);
    if (use == g_built) {
        /* Drawn for new songs; they belong to no mod in particular. */
        picture_from f = { -1, NULL };
        snprintf(path, sizeof path, "%s/pictures", g_built);
        walk(path, "", find_picture, &f, 0);
    }
    snprintf(path, sizeof path, "%s/PSP_GAME/USRDIR", use);
    read_ahead(path);
    if ((data = archive_open(path, "DATA"))) { song_titles(data); archive_close(data); }
    return use;
}
