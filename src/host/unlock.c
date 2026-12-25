#include "unlock.h"
#include "settings.h"

#include <psprecomp/mem.h>
#include <psprecomp/recomp_rt.h>

#define GAME 0x08C916A0u           /* where the game keeps the address of its data */
#define ID   0x08u                 /* in every record */
#define MOST 192                   /* records in a list: 30 songs, 150 from mods */
#define SEEN 2                     /* not new any more: 1 would bring up a notice for each */

/* A list is two addresses, its beginning and end, and holds the addresses of its records. In those: how
 * many the player has, and whether it is new to them. */
static const struct { uint16_t list, have, seen, value, three; } KIND[] = {
    { 0x1AF0, 0x94, 0x98, 1, 0 },   /* songs */
    { 0x1B50, 0x10, 0x18, 1, 0 },   /* things to talk about */
    { 0x1B90, 0x10, 0x1C, 9, 0 },   /* presents */
    { 0x1BC0, 0x10, 0x18, 1, 0 },   /* the diary: its subjects, */
    { 0x1BE0, 0x10, 0x18, 1, 0 },   /* and the pages of each */
    { 0x1C00, 0x10, 0x18, 1, 0 },
    { 0x1C20, 0x10, 0x18, 1, 0 },
    { 0x1C40, 0x10, 0x18, 1, 0 },
    { 0x1C60, 0x10, 0x18, 1, 0 },
    { 0x1C80, 0x40, 0x44, 1, 0 },   /* outfits, */
    { 0x1C80, 0x10, 0x18, 1, 0 },   /* and their colours: most have three */
    { 0x1C80, 0x1C, 0x24, 1, 1 },
    { 0x1C80, 0x28, 0x30, 1, 1 },
    { 0x1CA0, 0x10, 0x18, 1, 0 },   /* the gallery */
    { 0x1D10, 0x10, 0x18, 1, 0 },   /* the room: walls, racks, concepts, floor */
    { 0x1D20, 0x10, 0x18, 1, 0 },
    { 0x1D30, 0x10, 0x18, 1, 0 },
    { 0x1D40, 0x10, 0x18, 1, 0 },
    { 0x1D80, 0x10, 0x18, 9, 0 },   /* items for the rhythm game */
    { 0x1E10, 0x10, 0x18, 1, 0 },   /* titles */
    { 0x1D90, 0xF0, 0,    1, 0 },   /* the player: having seen the ending, which opens Expert */
};
/* What stands in the room is not among what the player has: to give it again would make it two. */
static int in_room(unsigned kind) { return KIND[kind].list >= 0x1D10 && KIND[kind].list <= 0x1D40; }
#define KINDS (sizeof KIND / sizeof *KIND)

/* What was changed, and what it was. The game runs one thread at a time, so there is no lock. */
static struct { uint32_t record, have, seen; } g_was[KINDS][MOST];
static int g_saving;

static uint32_t record_of(unsigned kind, uint32_t i) {
    const uint32_t game = psp_read32(GAME);
    if (!game || !psp_mem_ptr(game, 0x2000)) return 0;
    const uint32_t from = psp_read32(game + KIND[kind].list), to = psp_read32(game + KIND[kind].list + 4);
    if (!from || to < from || i >= (to - from) / 4 || !psp_mem_ptr(from, to - from)) return 0;
    const uint32_t r = psp_read32(from + i * 4);
    return r && psp_mem_ptr(r, 0x100) ? r : 0;
}

/* Outfits of which there is one colour only. */
static int one_colour(uint32_t id) { return id >= 11 && id <= 14; }

static void give(void) {
    for (unsigned k = 0; k < KINDS; k++) {
        uint32_t r;
        for (uint32_t i = 0; i < MOST && (r = record_of(k, i)); i++) {
            if (psp_read32(r + KIND[k].have) || (KIND[k].three && one_colour(psp_read32(r + ID)))) continue;
            if (g_was[k][i].record == r && in_room(k)) continue;
            /* One used up is given again, but was noted before. */
            if (g_was[k][i].record != r) {
                g_was[k][i].record = r;
                g_was[k][i].have = 0;
                g_was[k][i].seen = KIND[k].seen ? psp_read32(r + KIND[k].seen) : 0;
            }
            psp_write32(r + KIND[k].have, KIND[k].value);
            if (KIND[k].seen) psp_write32(r + KIND[k].seen, SEEN);
        }
    }
}

static void take_back(int to_save) {
    for (unsigned k = 0; k < KINDS; k++)
        for (uint32_t i = 0; i < MOST; i++) {
            const uint32_t r = g_was[k][i].record;
            if (!r) continue;
            if (to_save && in_room(k) && record_of(k, i) == r && !psp_read32(r + KIND[k].have)) continue;
            g_was[k][i].record = 0;
            if (record_of(k, i) != r) continue;
            psp_write32(r + KIND[k].have, g_was[k][i].have);
            if (KIND[k].seen) psp_write32(r + KIND[k].seen, g_was[k][i].seen);
        }
}

int unlock_on_frame(void) {
    static int given, frames;
    const int on = settings_get(SET_UNLOCK);
    if (g_saving || (on == given && (!on || ++frames % 8))) return 0;
    if (on) give(); else take_back(0);
    given = on;
    return 0;
}

int unlock_on_load(void)  { take_back(0); return 0; }
int unlock_on_save(void)  { take_back(1); g_saving = 1; return 0; }
int unlock_on_saved(void) { g_saving = 0; return 0; }
