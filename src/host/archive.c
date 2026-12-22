#include "archive.h"
#include "bimv.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#include <copyfile.h>
#endif

/* An entry is a list: DIR or FILE, 0, the name's hash, the name, where its PKZIP header is, its size,
 * then the list of what is in it, or for a file its packed size and how it is packed. */
enum { E_KIND, E_ZERO, E_HASH, E_NAME, E_AT, E_SIZE, E_ITEMS, E_PACKED };
#define HEADER 30

typedef struct { bimv *entry; char path[256]; uint8_t *data; uint32_t size; } fresh;

struct archive {
    char zip[1200], name[32];
    FILE *file;
    bimv *index, *root;
    uint32_t size;                 /* of the ZIP */
    fresh *add;
    int adds;
};

static uint8_t *whole_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    uint8_t *d = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (d) *size = (size_t)n;
    return d;
}

static int good_entry(const bimv *e) {
    return e->type == BIMV_LIST && e->count > E_ITEMS && e->item[E_KIND]->type == BIMV_STRING && e->item[E_NAME]->type == BIMV_STRING &&
           e->item[E_AT]->type == BIMV_INT && e->item[E_SIZE]->type == BIMV_INT;
}
static int is_dir(const bimv *e) { return good_entry(e) && !strcmp(e->item[E_KIND]->s, "DIR") && e->item[E_ITEMS]->type == BIMV_LIST; }

archive *archive_open(const char *dir, const char *name) {
    char path[1200];
    size_t n = 0;
    snprintf(path, sizeof path, "%s/%s.IDX", dir, name);
    uint8_t *d = whole_file(path, &n);
    bimv *index = d ? bimv_read(d, n) : NULL;
    free(d);
    archive *a = calloc(1, sizeof *a);
    if (!a || !index || index->count != 3 || !is_dir(index->item[2])) { bimv_free(index); free(a); return NULL; }
    a->index = index;
    a->root = index->item[2];
    snprintf(a->name, sizeof a->name, "%s", name);
    snprintf(a->zip, sizeof a->zip, "%s/%s.ZIP", dir, name);
    a->file = fopen(a->zip, "rb");
    if (!a->file) { archive_close(a); return NULL; }
    fseeko(a->file, 0, SEEK_END);
    a->size = (uint32_t)ftello(a->file);
    return a;
}

void archive_close(archive *a) {
    if (!a) return;
    if (a->file) fclose(a->file);
    for (int i = 0; i < a->adds; i++) free(a->add[i].data);
    free(a->add);
    bimv_free(a->index);
    free(a);
}

/* The next part of a path in capitals. 0 at its end, -1 if it is no good. */
static int next_part(const char **p, char part[128]) {
    while (**p == '/') (*p)++;
    int n = 0;
    for (; **p && **p != '/'; (*p)++) {
        if (n == 127 || (uint8_t)**p < ' ' || **p == '\\') return -1;
        part[n++] = (char)toupper((uint8_t)**p);
    }
    part[n] = 0;
    return n && (!strcmp(part, ".") || !strcmp(part, "..")) ? -1 : n;
}

static bimv *child(const bimv *dir, const char *name) {
    const bimv *items = dir->item[E_ITEMS];
    for (int i = 0; i < items->count; i++) if (good_entry(items->item[i]) && !strcmp(items->item[i]->item[E_NAME]->s, name)) return items->item[i];
    return NULL;
}

static bimv *entry_of(archive *a, const char *path) {
    char part[128];
    bimv *e = a->root;
    int n;
    while ((n = next_part(&path, part)) > 0) {
        if (!is_dir(e) || !(e = child(e, part))) return NULL;
    }
    return n < 0 || is_dir(e) ? NULL : e;
}

int archive_has(archive *a, const char *path) { return entry_of(a, path) != NULL; }

uint8_t *archive_get(archive *a, const char *path, size_t *size) {
    const bimv *e = entry_of(a, path);
    if (!e) return NULL;
    for (int i = 0; i < a->adds; i++) {
        if (a->add[i].entry != e || !a->add[i].data) continue;
        uint8_t *d = malloc((size_t)a->add[i].size + 1);
        if (d) memcpy(d, a->add[i].data, a->add[i].size);
        *size = a->add[i].size;
        return d;
    }
    uint8_t h[HEADER];
    const uint32_t at = (uint32_t)e->item[E_AT]->i, n = (uint32_t)e->item[E_SIZE]->i;
    if (fseeko(a->file, at, SEEK_SET) || fread(h, 1, HEADER, a->file) != HEADER || memcmp(h, "PK\3\4", 4)) return NULL;
    if (n > a->size || fseeko(a->file, (h[26] | h[27] << 8) + (h[28] | h[29] << 8), SEEK_CUR)) return NULL;
    uint8_t *d = malloc((size_t)n + 1);
    if (d && fread(d, 1, n, a->file) != n) { free(d); return NULL; }
    *size = n;
    return d;
}

static bimv *new_entry(const char *kind, const char *name) {
    bimv *e = bimv_new(BIMV_LIST);
    bimv_add(e, bimv_string(kind));
    bimv_add(e, bimv_int(0));
    bimv_add(e, bimv_int((int32_t)bimv_hash(name, strlen(name))));
    bimv_add(e, bimv_string(name));
    bimv_add(e, bimv_int(0));
    bimv_add(e, bimv_int(0));
    if (*kind == 'D') bimv_add(e, bimv_new(BIMV_LIST));
    else { bimv_add(e, bimv_int(0)); bimv_add(e, bimv_string("none")); }
    return e;
}

/* The file's entry, made if need be, with the folders it is in. */
static bimv *make_entry(archive *a, const char *path, char upper[256]) {
    char part[128];
    bimv *e = a->root;
    int n, k = 0;
    while ((n = next_part(&path, part)) > 0) {
        while (*path == '/') path++;
        if (!is_dir(e) || k + n + 2 > 256) return NULL;
        k += snprintf(upper + k, 256 - (size_t)k, "%s%s", k ? "/" : "", part);
        bimv *c = child(e, part);
        if (!c) bimv_add(e->item[E_ITEMS], c = new_entry(*path ? "DIR" : "FILE", part));
        e = c;
    }
    return n < 0 || e == a->root || is_dir(e) ? NULL : e;
}

static fresh *fresh_of(archive *a, bimv *e, const char *path) {
    for (int i = 0; i < a->adds; i++) if (a->add[i].entry == e) { free(a->add[i].data); a->add[i].data = NULL; return &a->add[i]; }
    fresh *more = realloc(a->add, (size_t)(a->adds + 1) * sizeof *more);
    if (!more) return NULL;
    a->add = more;
    a->add[a->adds] = (fresh){ .entry = e };
    snprintf(a->add[a->adds].path, sizeof a->add->path, "%s", path);
    return &a->add[a->adds++];
}

int archive_put(archive *a, const char *path, const void *data, size_t size) {
    char upper[256];
    if (size > 0x40000000u) return 0;
    bimv *e = make_entry(a, path, upper);
    fresh *f = e ? fresh_of(a, e, upper) : NULL;
    if (!f || !(f->data = malloc(size + 1))) return 0;
    memcpy(f->data, data, size);
    f->size = (uint32_t)size;
    e->item[E_SIZE]->i = e->item[E_ITEMS]->i = (int32_t)size;
    return 1;
}

int archive_link(archive *a, const char *path, const char *other) {
    char upper[256];
    size_t n;
    if (!archive_has(a, other)) return 0;
    for (int i = 0; i < a->adds; i++) if (a->add[i].data && a->add[i].entry == entry_of(a, other)) {   /* has no place in the ZIP yet */
        uint8_t *d = archive_get(a, other, &n);
        const int ok = d && archive_put(a, path, d, n);
        free(d);
        return ok;
    }
    bimv *e = make_entry(a, path, upper);
    const bimv *o = entry_of(a, other);
    if (!e || !fresh_of(a, e, upper)) return 0;
    e->item[E_AT]->i = o->item[E_AT]->i;
    e->item[E_SIZE]->i = e->item[E_ITEMS]->i = o->item[E_SIZE]->i;
    return 1;
}

int archive_changed(const archive *a) { return a->adds != 0; }

static int copy_file(const char *from, const char *to) {
    unlink(to);
#ifdef __APPLE__
    if (clonefile(from, to, 0) == 0 || copyfile(from, to, NULL, COPYFILE_DATA) == 0) return chmod(to, 0644);
    return -1;
#else
    FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
    char part[65536];
    size_t n;
    int bad = !in || !out;
    while (!bad && (n = fread(part, 1, sizeof part, in)) > 0) bad = fwrite(part, 1, n, out) != n;
    if (in) fclose(in);
    if (out && fclose(out)) bad = 1;
    return bad ? -1 : 0;
#endif
}

int archive_save(archive *a, const char *dir) {
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.ZIP", dir, a->name);
    if (copy_file(a->zip, path) != 0) return -1;
    FILE *f = fopen(path, "ab");
    if (!f) return -1;
    /* What is new goes behind the old, whose own table of contents nothing reads. */
    uint64_t at = a->size;
    int bad = 0;
    for (int i = 0; i < a->adds; i++) {
        const fresh *n = &a->add[i];
        if (!n->data) continue;
        const uint16_t name = (uint16_t)strlen(n->path);
        uint8_t h[HEADER] = { 'P', 'K', 3, 4, 20 };
        const uint32_t v[3] = { bimv_hash(n->data, n->size), n->size, n->size };
        for (int k = 0; k < 12; k++) h[14 + k] = (uint8_t)(v[k / 4] >> k % 4 * 8);
        h[26] = (uint8_t)name;
        h[27] = (uint8_t)(name >> 8);
        n->entry->item[E_AT]->i = (int32_t)at;
        bad |= fwrite(h, 1, HEADER, f) != HEADER || fwrite(n->path, 1, name, f) != name || fwrite(n->data, 1, n->size, f) != n->size;
        at += HEADER + (uint64_t)name + n->size;
    }
    if (fclose(f) || bad || at > 0x7FFFFFFF) return -1;
    size_t size;
    uint8_t *d = bimv_write(a->index, &size);
    snprintf(path, sizeof path, "%s/%s.IDX", dir, a->name);
    unlink(path);                     /* it may be a link to the original */
    f = fopen(path, "wb");
    bad = !f || fwrite(d, 1, size, f) != size;
    if (f && fclose(f)) bad = 1;
    free(d);
    return bad ? -1 : 0;
}
