/* See job.h. */
#include "job.h"
#include "setup.h"
#include "../host/code.h"
#include "../port/port.h"

#include <SDL3/SDL.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { PATH = 2400 };
static char g_data[1600], g_game[PATH], g_path[PATH], g_made[PATH], g_result[PATH], g_error[1200];
static pthread_t g_thread;
static int g_joinable;
static atomic_int g_state = JOB_IDLE, g_kind, g_part, g_stop;       /* the part in millionths */

void job_start_in(const char *data_dir) {
    snprintf(g_data, sizeof g_data, "%s", data_dir);
    snprintf(g_game, sizeof g_game, "%s/game", data_dir);
}

const char *job_folder(void) { return g_game; }

static int is_there(const char *folder, const char *name) {
    char path[PATH + 64];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    return SDL_GetPathInfo(path, NULL);
}

int job_have_game(void) { return is_there(g_game, "prepared.elf") && is_there(g_game, "disc"); }

int job_have_code(void) {
    char elf[PATH + 64];
    snprintf(elf, sizeof elf, "%s/prepared.elf", g_game);
    return code_there(elf);
}

/* ---- files ------------------------------------------------------------------ */

static SDL_EnumerationResult SDLCALL remove_one(void *arg, const char *folder, const char *name);

/* Only ever a folder this program made. */
static void remove_all(const char *path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) return;
    if (info.type == SDL_PATHTYPE_DIRECTORY) SDL_EnumerateDirectory(path, remove_one, NULL);
    SDL_RemovePath(path);
}
static SDL_EnumerationResult SDLCALL remove_one(void *arg, const char *folder, const char *name) {
    (void)arg;
    char path[4096];
    if (snprintf(path, sizeof path, "%s%s", folder, name) < (int)sizeof path) remove_all(path);
    return SDL_ENUM_CONTINUE;
}

static const char *write_all(const char *folder, const char *name, const uint8_t *d, size_t n) {
    char path[PATH + 64];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "wb");
    int bad = !f || fwrite(d, 1, n, f) != n;
    if (f && fclose(f)) bad = 1;
    return bad ? "The files cannot be written. Is there enough free space?\nファイルを書き込めません。空き容量を確認してください。" : NULL;
}

static int went_on(double part, void *arg) {
    const double *range = arg;
    atomic_store(&g_part, (int)((range[0] + (range[1] - range[0]) * part) * 1e6));
    return atomic_load(&g_stop);
}

/* ---- the disc ----------------------------------------------------------------- */

static const char *take_disc(void) {
    char fresh[PATH + 16], old[PATH + 16], path[PATH + 80];
    snprintf(fresh, sizeof fresh, "%s.new", g_game);
    snprintf(old, sizeof old, "%s.old", g_game);
    remove_all(fresh);
    remove_all(old);
    make_dir(g_data);
    make_dir(fresh);
    snprintf(path, sizeof path, "%s/disc", fresh);
    make_dir(path);
    double range[2] = { 0, 0.97 };
    const char *bad = iso_extract(g_path, path, went_on, range);
    if (!bad) {
        snprintf(path, sizeof path, "%s/disc/PSP_GAME/SYSDIR/EBOOT.BIN", fresh);
        size_t n = 0, plain_n = 0, elf_n = 0;
        uint8_t *in = (uint8_t *)read_file(path, &n), *plain = NULL, *elf = NULL;
        bad = in ? eboot_decrypt(in, n, &plain, &plain_n) : "The files cannot be read.\nファイルを読み込めません。";
        if (!bad) bad = elf_prepare(plain, plain_n, &elf, &elf_n);
        if (!bad) bad = write_all(fresh, "EBOOT.elf", plain, plain_n);       /* the PS2 version is made of this one, too */
        if (!bad) bad = write_all(fresh, "prepared.elf", elf, elf_n);
        free(in);
        free(plain);
        free(elf);
    }
    /* What was there before stays until all of the new is. */
    if (!bad && SDL_GetPathInfo(g_game, NULL) && !SDL_RenamePath(g_game, old)) bad = "The files of before cannot be replaced.\n以前のファイルを置き換えられません。";
    if (!bad && !SDL_RenamePath(fresh, g_game)) { SDL_RenamePath(old, g_game); bad = "The files cannot be written.\nファイルを書き込めません。"; }
    remove_all(fresh);
    if (!bad) remove_all(old);
    return bad;
}

/* ---- what the kit does ----------------------------------------------------------- */

#ifdef PORT_PHONE
int job_can(job_kind kind) { return kind == JOB_DISC; }
static const char *run_kit(void) { return "This cannot be done here.\nこの端末ではできません。"; }
#else
static void kit_path(char out[PATH], const char *name) { snprintf(out, PATH, "%s/kit/%s", port_resources(), name); }

static const char *python(void) {
    static char path[PATH];
#ifdef _WIN32
    kit_path(path, "python/python.exe");
#else
    kit_path(path, "python/bin/python3");
    if (!SDL_GetPathInfo(path, NULL)) return "python3";         /* 32-bit Linux: the system's own */
#endif
    return path;
}

int job_can(job_kind kind) {
    static const char *const NEEDS[JOBS] = { NULL, "zig", "3ds", "ps2" };
    char path[PATH];
    if (!NEEDS[kind]) return 1;
    kit_path(path, "make.py");
    if (!SDL_GetPathInfo(path, NULL)) return 0;
    kit_path(path, NEEDS[kind]);
    return SDL_GetPathInfo(path, NULL);
}

static const char *run_kit(void) {
    static const char *const WHAT[JOBS] = { "", "pc", "3ds", "ps2" };
    const int kind = atomic_load(&g_kind);
    char make[PATH], from[PATH + 64], to[PATH + 64];
    kit_path(make, "make.py");
    if (kind == JOB_CODE) {
        snprintf(from, sizeof from, "%s/prepared.elf", g_game);
        snprintf(to, sizeof to, "%s/%s", g_game, CODE_FILE);
    } else {
        snprintf(from, sizeof from, "%s", g_game);
        snprintf(to, sizeof to, "%s", g_path);
    }
    /* Python goes by nothing of the player's own: -I, and no files of its own into the program's folder: -B. The kit stops when its
     * input ends, which it does if this program is gone, too. */
    const char *const args[] = { python(), "-I", "-B", make, WHAT[kind], from, to, "--with-host", NULL };
    SDL_PropertiesID how = SDL_CreateProperties();
    SDL_SetPointerProperty(how, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(how, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(how, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(how, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process *p = SDL_CreateProcessWithProperties(how);
    SDL_DestroyProperties(how);
    if (!p) {
        fprintf(stderr, "setup: %s: %s\n", args[0], SDL_GetError());
        return "The tools for this cannot be started. Is this program installed whole?\n必要なツールを起動できません。インストールし直してください。";
    }
    SDL_IOStream *out = SDL_GetProcessOutput(p);
    char line[4096];
    size_t n = 0;
    int code = -1;
    static char said[1000];
    *said = 0;
    for (int stopping = 0, ended = 0, told = 0; ; ) {
        char some[2048];
        const size_t got = SDL_ReadIO(out, some, sizeof some);
        for (size_t i = 0; i < got; i++) {
            if (some[i] != '\n') { if (n < sizeof line - 1) line[n++] = some[i]; continue; }
            if (n && line[n - 1] == '\r') n--;       /* on Windows */
            line[n] = 0;
            n = 0;
            if (!strncmp(line, "= ", 2)) { atomic_store(&g_part, (int)(SDL_strtod(line + 2, NULL) * 1e6)); continue; }
            fprintf(stderr, "kit: %s\n", line);
            if (!strncmp(line, "made: ", 6)) snprintf(g_made, sizeof g_made, "%s", line + 6);
            /* What it says itself of a failure, or else its last words. */
            if (!strncmp(line, "failed: ", 8)) { told = 1; snprintf(said, sizeof said, "%s", line + 8); }
            else if (!told && *line) snprintf(said, sizeof said, "%s", line);
        }
        if (atomic_load(&g_stop) && !stopping) { stopping = 1; SDL_CloseIO(SDL_GetProcessInput(p)); }
        if (!got) {
            if (ended) break;
            ended = SDL_WaitProcess(p, false, &code);           /* and once more for what it said last */
            if (!ended) SDL_Delay(30);
        }
    }
    SDL_DestroyProcess(p);
    if (!code) return NULL;
    static char why[1200];
    snprintf(why, sizeof why, "This did not work: %.400s\n作成できませんでした：%.400s", *said ? said : "?", *said ? said : "?");
    return why;
}
#endif

/* ---- the thread ------------------------------------------------------------------- */

static void *work(void *arg) {
    (void)arg;
    const int kind = atomic_load(&g_kind);
    const char *bad = kind == JOB_DISC ? take_disc() : run_kit();
    if (bad) { snprintf(g_error, sizeof g_error, "%s", bad); fprintf(stderr, "setup: %s\n", bad); }
    else snprintf(g_result, sizeof g_result, "%s", kind == JOB_DISC || kind == JOB_CODE ? g_game : g_made);
    atomic_store(&g_state, atomic_load(&g_stop) ? JOB_STOPPED : bad ? JOB_FAILED : JOB_DONE);
    return NULL;
}

void job_do(job_kind kind, const char *path) {
    if (atomic_load(&g_state) == JOB_RUNNING) return;
    if (g_joinable) pthread_join(g_thread, NULL);
    snprintf(g_path, sizeof g_path, "%s", path);
    atomic_store(&g_kind, kind);
    atomic_store(&g_part, 0);
    atomic_store(&g_stop, 0);
    atomic_store(&g_state, JOB_RUNNING);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 4u << 20);
    g_joinable = !pthread_create(&g_thread, &attr, work, NULL);
    if (!g_joinable) { snprintf(g_error, sizeof g_error, "There is not enough memory.\nメモリが足りません。"); atomic_store(&g_state, JOB_FAILED); }
}

job_state job_now(job_kind *kind, double *part) {
    const job_state s = (job_state)atomic_load(&g_state);
    if (kind) *kind = (job_kind)atomic_load(&g_kind);
    if (part) *part = atomic_load(&g_part) / 1e6;
    return s;
}

const char *job_error(void) { return g_error; }
const char *job_result(void) { return g_result; }

void job_stop(void) {
    atomic_store(&g_stop, 1);
    if (g_joinable) pthread_join(g_thread, NULL);
    g_joinable = 0;
}
