/* archive_test <dir of an archive> <its name> <empty dir>: adds to a copy, and reads both back. */
#include "../src/host/archive.h"
#include "../src/host/bimv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("archive: FAILED: %s\n", #x); return 1; } } while (0)
static char *repeat(size_t n) { char *p = malloc(n); for (size_t i = 0; i < n; i++) p[i] = (char)(i * 7); return p; }

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    archive *a = archive_open(argv[1], argv[2]);
    CHECK(a);
    size_t n, m;
    char *big = repeat(100000);
    CHECK(!archive_changed(a) && !archive_has(a, "NEW/FILE.BIN"));
    CHECK(archive_put(a, "new/deeper/file.bin", big, 100000));
    CHECK(archive_put(a, "first.txt", "one", 3) && archive_put(a, "FIRST.TXT", "three", 5));
    CHECK(archive_link(a, "NEW/SAME.BIN", "NEW/DEEPER/FILE.BIN"));
    CHECK(!archive_put(a, "../escape", "x", 1) && !archive_put(a, "NEW", "x", 1) && !archive_link(a, "X", "MISSING"));
    CHECK(archive_save(a, argv[3]) == 0);
    archive_close(a);
    CHECK((a = archive_open(argv[3], argv[2])));
    uint8_t *d = archive_get(a, "NEW/DEEPER/FILE.BIN", &n), *e = archive_get(a, "first.txt", &m), *s = NULL;
    CHECK(d && n == 100000 && !memcmp(d, big, n) && e && m == 5 && !memcmp(e, "three", 5));
    CHECK((s = archive_get(a, "NEW/SAME.BIN", &n)) && n == 100000 && !memcmp(s, big, n));
    free(d); free(e); free(s); free(big);
    for (int i = 4; i < argc; i++) CHECK((d = archive_get(a, argv[i], &n)) && n && (free(d), 1));
    archive_close(a);
    printf("archive: passed\n");
    return 0;
}
