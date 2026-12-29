/* page_test <file>...: edits each of the game's pages, and looks whether it still fits where it was. */
#include "../src/host/page.h"
#include "../src/host/welcome.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_bad;
static const char *g_file;
static void fail(const char *what) { printf("page: %s: %s\n", g_file, what); g_bad++; }

static int named(const bimv *b, const char *text) {
    if (b->type == BIMV_STRING) return !strcmp(b->s, text);
    if (b->type != BIMV_LIST && b->type != BIMV_DICT) return 0;
    for (int i = 0; i < b->count; i++) if (named(b->item[i], text)) return 1;
    return 0;
}

/* Lists, which elements are. */
static int lists(const bimv *b) {
    int n = b->type == BIMV_LIST;
    if (b->type == BIMV_LIST || b->type == BIMV_DICT) for (int i = 0; i < b->count; i++) n += lists(b->item[i]);
    return n;
}

/* Texts that the game may choose, which it then turns red. */
static int choosable(const bimv *b) {
    if (b->type != BIMV_LIST) return 0;
    int n = b->count > 1 && b->item[0]->type == BIMV_STRING && !strcmp(b->item[0]->s, "TextBlock") && b->item[1]->type == BIMV_DICT && !bimv_get(b->item[1], "IsHitTestVisible");
    for (int i = 0; i < b->count; i++) n += choosable(b->item[i]);
    return n;
}

int main(int argc, char **argv) {
    int pages = 0, changed = 0;
    for (int i = 1; i < argc; i++) {
        g_file = argv[i];
        FILE *f = fopen(argv[i], "rb");
        if (!f) { fail("cannot be read"); continue; }
        fseek(f, 0, SEEK_END);
        const size_t n = (size_t)ftell(f);
        rewind(f);
        uint8_t *d = malloc(n + 1);
        const size_t got = fread(d, 1, n, f);
        fclose(f);
        bimv *b = got == n ? bimv_read(d, n) : NULL;
        if (b && named(b, "UserControl")) {
            pages++;
            const int had = lists(b), red = choosable(b), cut = named(b, "StartMenu_DataIns") || named(b, "Menu_DLC_select") || named(b, "Option_dis_select") || named(b, "0700_Option.xaml.bim");
            if (page_edit(b)) {
                changed++;
                size_t size;
                uint8_t *w = bimv_write(b, &size);
                if (!cut && lists(b) < had) fail("has lost something");
                if (named(b, "GameMenu.MainPage") && choosable(b) > red) fail("has a text that turns red");
                if (size > n) fail("is longer than it was");
                bimv *alone = bimv_copy(b);
                if (page_hide_start(alone)) {
                    size_t less;
                    free(bimv_write(alone, &less));
                    if (less > n) fail("is longer than it was, without its buttons");
                    if (named(alone, "StartMenu_select") || named(alone, "StartMenu_Load_select")) fail("still has its buttons");
                }
                bimv_free(alone);
                bimv *again = bimv_read(w, size);
                if (!again) fail("cannot be read back");
                else if (named(again, "StartMenu_DataIns") || named(again, "Menu_DLC_select") || named(again, "Option_dis_select") || named(again, "0700_Option.xaml.bim")) fail("still has what was to go");
                bimv_free(again);
                if (getenv("PAGES")) { char p[1024]; snprintf(p, sizeof p, "%s/%s", getenv("PAGES"), strrchr(argv[i], '/') + 1); f = fopen(p, "wb"); if (f) { fwrite(w, 1, size, f); fclose(f); } }
                free(w);
            }
        }
        bimv_free(b);
        free(d);
    }
    printf("page: %d pages, %d changed, %d problems\n", pages, changed, g_bad);
    return g_bad != 0;
}
