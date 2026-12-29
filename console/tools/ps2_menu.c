/* Removes the Ad-Hoc / Online Play item (_3) from UI/0200_GAMEMENU.XAML.BIM for the PS2 build.
 * Build: cc -O2 -o build/console/ps2/ps2_menu console/tools/ps2_menu.c src/host/bimv.c
 * Usage: ps2_menu <in.bim> <out.bim> */
#include "../../src/host/bimv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { KIND, WITH, TEXT, INSIDE };

static const char *kind(const bimv *e) { return e && e->type == BIMV_LIST && e->count && e->item[KIND]->type == BIMV_STRING ? e->item[KIND]->s : ""; }
static bimv *with(const bimv *e) { return e && e->count > WITH && e->item[WITH]->type == BIMV_DICT ? e->item[WITH] : NULL; }
static const char *has(const bimv *e, const char *key) { return *kind(e) && with(e) ? bimv_text(with(e), key) : ""; }
static bimv *inside(const bimv *e) { return e && e->type == BIMV_LIST && e->count > INSIDE && e->item[INSIDE]->type == BIMV_LIST ? e->item[INSIDE] : NULL; }

static int remove_named(bimv *e, const char *name) {
    bimv *in = inside(e);
    int n = 0;
    for (int i = 0; in && i < in->count; i++) {
        if (!strcmp(has(in->item[i], "Name"), name) || !strcmp(has(in->item[i], "Storyboard.TargetName"), name)) {
            bimv_free(in->item[i]);
            memmove(in->item + i, in->item + i + 1, (size_t)(--in->count - i) * sizeof *in->item);
            i--;
            n++;
        } else {
            n += remove_named(in->item[i], name);
        }
    }
    return n;
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s <in.bim> <out.bim>\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)len);
    if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(buf); return 1; }
    fclose(f);

    bimv *root = bimv_read(buf, (size_t)len);
    free(buf);
    if (!root) { fprintf(stderr, "ps2_menu: failed to parse %s\n", argv[1]); return 1; }
    const int removed = remove_named(root, "_3");
    size_t out_len = 0;
    uint8_t *out = bimv_write(root, &out_len);
    bimv_free(root);
    if (!out) { fprintf(stderr, "ps2_menu: failed to write %s\n", argv[2]); return 1; }
    FILE *o = fopen(argv[2], "wb");
    if (!o || fwrite(out, 1, out_len, o) != out_len || fclose(o) != 0) { free(out); perror(argv[2]); return 1; }
    free(out);
    fprintf(stderr, "ps2_menu: removed %d online play element(s) from %s\n", removed, argv[1]);
    return 0;
}
