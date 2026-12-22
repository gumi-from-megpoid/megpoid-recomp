/* Reads and writes files of the game's data format: each must come out as it was. Also reads each with
 * bytes changed, which must not crash. Without files it tests a tree of its own. */
#include "../src/host/bimv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int same(const uint8_t *d, size_t n, const char *name) {
    bimv *b = bimv_read(d, n);
    if (!b) { printf("%s: cannot be read\n", name); return 0; }
    size_t m;
    uint8_t *w = bimv_write(b, &m);
    const int ok = m == n && !memcmp(w, d, n);
    if (!ok) { size_t i = 0; while (i < m && i < n && w[i] == d[i]) i++; printf("%s: %zu bytes, written %zu, first difference at %zu\n", name, n, m, i); }
    free(w);
    bimv_free(b);
    return ok;
}

int main(int argc, char **argv) {
    int bad = 0, files = 0;
    bimv *root = bimv_new(BIMV_LIST), *d = bimv_new(BIMV_DICT);
    bimv_set(d, "name", bimv_string("GUMI"));
    bimv_set(d, "length", bimv_int(-5));
    bimv_set(d, "speed", bimv_float(1.5f));
    bimv_set(d, "empty", bimv_string(""));
    bimv_set(d, "length", bimv_int(7));
    bimv_add(root, d);
    bimv_add(root, bimv_new(BIMV_LIST));
    bimv_add(root, bimv_copy(d));
    size_t n;
    uint8_t *w = bimv_write(root, &n);
    bimv *back = bimv_read(w, n);
    bad += !same(w, n, "own tree") || !back || back->count != 3 || strcmp(bimv_text(back->item[2], "name"), "GUMI") ||
           bimv_get(back->item[0], "length")->i != 7 || bimv_get(back->item[0], "speed")->f != 1.5f;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) { bad++; continue; }
        fseek(f, 0, SEEK_END);
        n = (size_t)ftell(f);
        rewind(f);
        uint8_t *data = malloc(n);
        if (fread(data, 1, n, f) != n) bad++;
        fclose(f);
        files++;
        bad += !same(data, n, argv[i]);
        srand((unsigned)i);
        for (int k = 0; k < 20 && n > 32; k++) {
            data[12 + (size_t)rand() % (n - 12)] = (uint8_t)rand();
            bimv_free(bimv_read(data, n));
        }
        free(data);
    }
    printf("bimv: %s (%d files)\n", bad ? "FAILED" : "passed", files);
    return bad != 0;
}
