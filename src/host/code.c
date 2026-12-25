/* See code.h. */
#include "code.h"
#include "interp.h"
#include "../port/port.h"

#include <SDL3/SDL.h>
#include <psprecomp/dispatch.h>

#include <string.h>

static void beside(const char *elf, char *out, size_t size) {
    const char *end = elf;
    for (const char *p = elf; *p; p++) if (*p == '/' || *p == '\\') end = p + 1;
    snprintf(out, size, "%.*s%s", (int)(end - elf), elf, CODE_FILE);
}

#ifdef PORT_PHONE
int code_there(const char *elf) { (void)elf; return 0; }
int code_start(const char *elf) { return interp_start(elf); }
#else
static SDL_SharedObject *load(const char *elf) {
    char path[2300];
    beside(elf, path, sizeof path);
    if (!SDL_GetPathInfo(path, NULL)) return NULL;
    SDL_SharedObject *lib = SDL_LoadObject(path);
    const char *kit = lib ? (const char *)SDL_LoadFunction(lib, "megpoid_kit") : NULL;
    if (kit && !strncmp(kit, MEGPOID_KIT, sizeof MEGPOID_KIT)) return lib;
    fprintf(stderr, "code: %s is not used: %s\n", path, kit ? "it was made for another version" : SDL_GetError());
    if (lib) SDL_UnloadObject(lib);
    return NULL;
}

int code_there(const char *elf) {
    SDL_SharedObject *lib = load(elf);
    if (lib) SDL_UnloadObject(lib);
    return lib != NULL;
}

int code_start(const char *elf) {
    const char *way = SDL_getenv("MEGPOID_CODE");           /* for tests: "interp" leaves the library out */
    SDL_SharedObject *lib = way && !strcmp(way, "interp") ? NULL : load(elf);
    void (*enter)(void) = lib ? (void (*)(void))SDL_LoadFunction(lib, "psp_recomp_register") : NULL;
    if (!enter) {
        fprintf(stderr, "code: followed as it is\n");
        return interp_start(elf);
    }
    fprintf(stderr, "code: recompiled\n");
    enter();
    return 0;
}
#endif
