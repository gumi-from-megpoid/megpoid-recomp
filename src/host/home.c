#include "home.h"
#include "bench.h"
#include "menu.h"
#include "ranks.h"
#include "stage.h"
#include "versus.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>

/* The items' places, as page.c leaves them. */
enum { ITEM_ONLINE = 2, ITEM_SETTINGS = 8, ITEM_RANKS = 9 };
#define CHOSEN 0x08889664u          /* which one it was, from what the hook is given */

static int g_settings;

static int chosen(void) {
    const psp_cpu_state was = psp_cpu;
    psp_call_from_host(CHOSEN);
    const int i = (int)psp_cpu.r[2];
    psp_cpu = was;
    return i;
}

int home_on_select(void) {
    if (stage_now() != STAGE_IDLE) return 1;
    switch (chosen()) {
    case ITEM_SETTINGS:
        stage_hide_menu();
        menu_open();
        g_settings = 1;
        return 1;
    case ITEM_RANKS:
        stage_hide_menu();
        ranks_open();
        return 1;
    case ITEM_ONLINE:
        stage_hide_menu();
        versus_begin();
        return 1;
    default: return 0;
    }
}

void home_coop(void) {
    stage_show_menu();              /* its first page is a question over the menu */
    stage_open_page("0210_GM_SaveDialog.xaml.bim");
}

void home_frame(void) {
    /* The measuring takes the player away from the settings, and brings them back. */
    if (!g_settings || menu_is_open() || bench_running()) return;
    g_settings = 0;
    stage_show_menu();
}
