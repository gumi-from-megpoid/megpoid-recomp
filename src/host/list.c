/* A step in a list gives every row another picture. The game drops the old ones at once, then takes five frames
 * to ask for, read and take the new ones, and shows the rows empty meanwhile: on the PSP, the disc took its time.
 * With the button held a step follows every few frames, so there the rows stayed empty nearly all the time. Here
 * nothing has to be waited for: all of it is done in the frame of the step, by the game's own routines. That takes
 * a small part of the frame. */
#include "list.h"
#include "scroll.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <string.h>

/* Of a page. */
#define PARTS         4            /* where its parts begin and end: (?, part, count of its owners) each */
#define BUSY          0x1E2A       /* a part is being loaded */
#define LOADING       0x1E2C       /* that part, and the count of its owners */
#define LOADER        0x1E34       /* the thread that reads its pictures */
#define TO_LOAD       0x1F30
/* Of a part. */
#define PART_STATE    0x54
#define PART_ASKED    0x40
#define PART_LOADING  0x20
#define PART_NEW      0x08
/* Of a picture. */
#define PART          0x210        /* the part it is in */
#define STATE         0x218
#define SHOWN         0x20
#define ASKED         0x10
#define WANTED        0x08
#define TO_DROP       0x04
/* Of a thread. */
#define RUNNING       0x14

#define CREATE_THREAD 0x08AF13FCu  /* (thread, name, priority, stack) */
#define START_THREAD  0x08AF15D0u
#define NAME          0x08C46B1Cu
#define PRIORITY      0x10         /* the game has 0x6F, the last of all; but a frame waits for it, and it is short */
#define STACK         0x10000

#define PAGE_FRAME    0x08AAE454u  /* (page) and the time passed */
#define PAGE_ADD      0x08AA79E4u  /* (page, part and count): load this part */
#define PAGE_MAY_LOAD 0x0884F478u  /* (page) */
#define PAGE_LOAD     0x0884F428u  /* (page) */
#define DROP          0x08A560A8u  /* (picture), the second time for good */
#define ASK           0x08A7C050u  /* (picture) */
#define TAKE          0x08A7DCF4u  /* (picture) */

#define DRAW_SYNC     0xB287BD61u  /* sceGeDrawSync(1): */
#define DRAWING       2u           /* the last frame is still being drawn */

#define STEP_US       100
#define MOST_US       30000        /* no more, whatever it is doing */
#define WAIT_DRAW_US  4000         /* don't stall the UI thread for a whole frame waiting on GE */
#define MOST          64

static uint32_t g_changed[MOST];
static int g_changes;

static uint32_t call(uint32_t routine, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t keep[32];
    memcpy(keep, psp_cpu.r, sizeof keep);
    psp_cpu.r[4] = a; psp_cpu.r[5] = b; psp_cpu.r[6] = c; psp_cpu.r[7] = d;
    psp_cpu.r[29] -= 64;
    psp_call_from_host(routine);
    const uint32_t result = psp_cpu.r[2];
    memcpy(psp_cpu.r, keep, sizeof keep);
    return result;
}

int list_on_load(void) {
    const uint32_t thread = psp_read32(psp_cpu.r[4] + LOADER);
    if (!thread) return 1;
    call(CREATE_THREAD, thread, NAME, PRIORITY, STACK);
    call(START_THREAD, thread, 0, 0, 0);
    for (int us = 0; us < MOST_US && psp_read8(thread + RUNNING); us += STEP_US) psp_threadman_sleep_us(STEP_US);
    return 1;
}

int list_on_picture(void) {
    const uint32_t picture = psp_cpu.r[4];
    for (int i = 0; i < g_changes; i++) if (g_changed[i] == picture) return 0;
    if (g_changes < MOST) g_changed[g_changes++] = picture;
    return 0;
}

/* Where the page keeps this part, 0 if it is not its. */
static uint32_t find_part(uint32_t page, uint32_t part) {
    const uint32_t end = psp_read32(page + PARTS + 4);
    for (uint32_t at = psp_read32(page + PARTS); at < end; at += 12) if (psp_read32(at + 4) == part) return at + 4;
    return 0;
}

/* The new pictures take the place of the old ones in memory, and after a late frame those are still being drawn. The
 * disc of the PSP was never that fast. */
static void wait_for_drawing(void) {
    const psp_cpu_state keep = psp_cpu;
    for (int us = 0; us < WAIT_DRAW_US; us += STEP_US) {
        psp_cpu.r[4] = 1;
        psp_hle_call(DRAW_SYNC);
        if (psp_cpu.r[2] != DRAWING) break;
        psp_threadman_sleep_us(STEP_US);
    }
    psp_cpu = keep;
}

static void load(uint32_t page, uint32_t part, uint32_t at, const uint32_t *pictures, int count) {
    if (psp_read8(page + BUSY) || psp_read8(part + PART_STATE) & (PART_ASKED | PART_LOADING | PART_NEW)) return;
    if (!psp_read32(page + LOADER) || !call(PAGE_MAY_LOAD, page, 0, 0, 0)) return;
    int any_shown = 0;
    for (int i = 0; i < count; i++) {
        const uint32_t p = pictures[i];
        if (psp_read32(p + PART) == part && (psp_read8(p + STATE) & SHOWN)) { any_shown = 1; break; }
    }
    if (!any_shown) return;
    wait_for_drawing();
    for (int i = 0; i < count; i++) {
        const uint32_t p = pictures[i];
        if (psp_read32(p + PART) != part || !(psp_read8(p + STATE) & SHOWN)) continue;
        for (int n = 0; n < 2 && psp_read8(p + STATE) & TO_DROP; n++) call(DROP, p, 0, 0, 0);
        call(ASK, p, 0, 0, 0);
    }
    if (!(psp_read8(part + PART_STATE) & PART_ASKED)) return;
    call(PAGE_ADD, page, at, 0, 0);
    if (psp_read8(page + TO_LOAD) != 1) return;
    psp_write8(page + TO_LOAD, 0);
    call(PAGE_LOAD, page, 0, 0, 0);
    if (psp_read8(page + BUSY) || psp_read8(part + PART_STATE) & (PART_ASKED | PART_LOADING)) return;
    /* The page lets go of the part when it next draws, and the pictures wait for that. It is not the last owner. */
    const uint32_t owners = psp_read32(page + LOADING + 4);
    if (psp_read32(page + LOADING) != part || !owners || psp_read32(owners) < 2) return;
    psp_write32(owners, psp_read32(owners) - 1);
    psp_write32(page + LOADING, 0);
    psp_write32(page + LOADING + 4, 0);
    for (int i = 0; i < count; i++) if (psp_read32(pictures[i] + PART) == part) call(TAKE, pictures[i], 0, 0, 0);
}

int list_on_page(void) {
    static int again;
    const uint32_t page = psp_cpu.r[4];
    if (!again) psp_cpu.f[12] = scroll_on_page(page, psp_cpu.f[12]);
    if (!g_changes) return 0;
    uint32_t pictures[MOST];
    int count = 0, left = 0;
    for (int i = 0; i < g_changes; i++)
        if (find_part(page, psp_read32(g_changed[i] + PART))) pictures[count++] = g_changed[i];
        else g_changed[left++] = g_changed[i];
    if (!count) return 0;
    scroll_on_rows(page);
    /* The game's own frame first: it is what moves the rows. This comes here again, with no changes left. */
    g_changes = left;
    again = 1;
    call(PAGE_FRAME, page, 0, 0, 0);
    again = 0;
    uint32_t done[MOST];
    int n_done = 0;
    for (int i = 0; i < count; i++) {
        const uint32_t part = psp_read32(pictures[i] + PART), at = find_part(page, part);
        if (!at || !(psp_read8(pictures[i] + STATE) & WANTED)) continue;
        int seen = 0;
        for (int k = 0; k < n_done; k++) if (done[k] == part) { seen = 1; break; }
        if (seen) continue;
        if (n_done < MOST) done[n_done++] = part;
        load(page, part, at, pictures, count);
    }
    return 1;
}
