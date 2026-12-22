#include "bimv.h"

#include <stdlib.h>
#include <string.h>

/* A file is """"BIMV01, two zeros, then chunks of a name, a size and data, then """". BIMI holds the
 * lists and dictionaries as words: how many words follow and the kind, where the parent is, and where in
 * the parent this one stands; then a pair of words for each item, its kind and length, and its value or
 * where it is. BIMB holds the strings, and BIMH where they are, in the order of their hashes. */
#define LIST_BLOCK 9
#define NOWHERE    0xBEEFCA0Eu
#define DEEPEST    64

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void *need(void *p) { if (!p) abort(); return p; }

uint32_t bimv_hash(const void *p, size_t n) {
    uint32_t h = 0xFFFFFFFFu;
    for (const uint8_t *b = p; n--; b++) {
        h ^= *b;
        for (int i = 0; i < 8; i++) h = h >> 1 ^ (0xEDB88320u & (0u - (h & 1)));
    }
    return ~h;
}

/* ---- trees ------------------------------------------------------------------ */

static bimv *make(bimv_type t) { bimv *b = need(calloc(1, sizeof *b)); b->type = t; return b; }
bimv *bimv_int(int32_t v) { bimv *b = make(BIMV_INT); b->i = v; return b; }
bimv *bimv_float(float v) { bimv *b = make(BIMV_FLOAT); b->f = v; return b; }
bimv *bimv_bytes(const char *s, int length) {
    bimv *b = make(BIMV_STRING);
    b->s = need(malloc((size_t)length + 1));
    memcpy(b->s, s, (size_t)length);
    b->s[length] = 0;
    b->length = length;
    return b;
}
bimv *bimv_string(const char *s) { return bimv_bytes(s, (int)strlen(s)); }
bimv *bimv_new(bimv_type t) { return make(t); }

void bimv_add(bimv *b, bimv *item) {
    if (b->count == b->room) {
        b->room = b->room ? b->room * 2 : 8;
        b->item = need(realloc(b->item, (size_t)b->room * sizeof *b->item));
    }
    b->item[b->count++] = item;
}

void bimv_free(bimv *b) {
    if (!b) return;
    if (b->type == BIMV_STRING) free(b->s);
    for (int i = 0; i < b->count; i++) bimv_free(b->item[i]);
    free(b->item);
    free(b);
}

bimv *bimv_copy(const bimv *b) {
    if (b->type == BIMV_STRING) return bimv_bytes(b->s, b->length);
    bimv *c = make(b->type);
    if (b->type == BIMV_INT || b->type == BIMV_FLOAT) { c->i = b->i; return c; }
    for (int i = 0; i < b->count; i++) bimv_add(c, bimv_copy(b->item[i]));
    return c;
}

static int key_at(const bimv *d, const char *key) {
    if (d && d->type == BIMV_DICT)
        for (int i = 0; i + 1 < d->count; i += 2) if (d->item[i]->type == BIMV_STRING && !strcmp(d->item[i]->s, key)) return i;
    return -1;
}
bimv *bimv_get(const bimv *d, const char *key) { const int i = key_at(d, key); return i < 0 ? NULL : d->item[i + 1]; }
void bimv_set(bimv *dict, const char *key, bimv *value) {
    int at = dict->count;
    for (int i = 0; i < dict->count; i += 2) {
        const int c = strcmp(dict->item[i]->s, key);
        if (c == 0) { bimv_free(dict->item[i + 1]); dict->item[i + 1] = value; return; }
        if (c > 0) { at = i; break; }
    }
    /* The game looks for keys in alphabetical order. */
    bimv_add(dict, NULL);
    bimv_add(dict, NULL);
    memmove(dict->item + at + 2, dict->item + at, (size_t)(dict->count - 2 - at) * sizeof *dict->item);
    dict->item[at] = bimv_string(key);
    dict->item[at + 1] = value;
}
const char *bimv_text(const bimv *d, const char *key) { const bimv *v = bimv_get(d, key); return v && v->type == BIMV_STRING ? v->s : ""; }

/* ---- reading ---------------------------------------------------------------- */

typedef struct { const uint8_t *tree, *strings; uint32_t tree_size, strings_size; int bad; long left; } source;

static bimv *read_block(source *s, uint32_t at, int depth) {
    if (depth > DEEPEST || at % 4 || at > s->tree_size || s->tree_size - at < 12) { s->bad = 1; return make(BIMV_LIST); }
    const uint32_t tag = rd32(s->tree + at), words = tag & 0xFFFFFF, kind = tag >> 24;
    bimv *b = make(kind == BIMV_DICT ? BIMV_DICT : BIMV_LIST);
    if ((kind != BIMV_DICT && kind != LIST_BLOCK) || words % (kind == BIMV_DICT ? 4 : 2) || words * 4 > s->tree_size - at - 12) { s->bad = 1; return b; }
    for (uint32_t i = 0; i < words && !s->bad; i += 2) {
        const uint32_t t = rd32(s->tree + at + 12 + i * 4), v = rd32(s->tree + at + 16 + i * 4);
        bimv *item;
        if (--s->left < 0) { s->bad = 1; break; }     /* a block may not hold itself */
        switch (t >> 24) {
        case BIMV_INT: item = bimv_int((int32_t)v); break;
        case BIMV_FLOAT: item = make(BIMV_FLOAT); memcpy(&item->f, &v, 4); break;
        case BIMV_STRING: {
            const uint32_t n = v <= s->strings_size && s->strings_size - v >= 4 ? rd32(s->strings + v) : 0;
            if (v > s->strings_size || s->strings_size - v < 4 || n > s->strings_size - v - 4) { s->bad = 1; item = bimv_string(""); break; }
            item = bimv_bytes((const char *)s->strings + v + 4, (int)n);
            break;
        }
        case BIMV_LIST: case BIMV_DICT: item = read_block(s, v, depth + 1); break;
        default: s->bad = 1; item = bimv_int(0); break;
        }
        bimv_add(b, item);
    }
    return b;
}

bimv *bimv_read(const uint8_t *d, size_t size) {
    source s = { 0 };
    if (size < 16 || memcmp(d, "\"\"\"\"BIMV01\0", 12)) return NULL;
    for (size_t p = 12; p + 8 <= size; ) {
        const uint32_t n = rd32(d + p + 4);
        if (n > size - p - 8) break;
        if (!memcmp(d + p, "BIMI", 4)) { s.tree = d + p + 8; s.tree_size = n; }
        if (!memcmp(d + p, "BIMB", 4)) { s.strings = d + p + 8; s.strings_size = n; }
        p += 8 + (size_t)n;
    }
    if (!s.tree) return NULL;
    s.left = (long)(s.tree_size / 8);
    bimv *root = read_block(&s, 0, 0);
    if (!s.bad) return root;
    bimv_free(root);
    return NULL;
}

/* ---- writing ---------------------------------------------------------------- */

typedef struct { uint8_t *p; size_t n, room; } buffer;
static uint8_t *grow(buffer *b, size_t more) {
    if (b->n + more > b->room) {
        while (b->n + more > b->room) b->room = b->room ? b->room * 2 : 4096;
        b->p = need(realloc(b->p, b->room));
    }
    uint8_t *at = b->p + b->n;
    memset(at, 0, more);
    b->n += more;
    return at;
}
static void put32(buffer *b, uint32_t v) { wr32(grow(b, 4), v); }

/* Every string is kept once: found again by its hash. */
typedef struct { buffer tree, strings; uint32_t *slot; size_t slots, used; } sink;

static uint32_t string_at(sink *s, const char *text, int length) {
    if (s->used * 2 >= s->slots) {
        const size_t old = s->slots;
        uint32_t *was = s->slot;
        s->slots = old ? old * 2 : 1024;
        s->slot = need(calloc(s->slots, sizeof *s->slot));
        for (size_t i = 0; i < old; i++) if (was[i]) {
            const uint8_t *e = s->strings.p + was[i] - 1;
            size_t k = bimv_hash(e + 4, rd32(e)) & (s->slots - 1);
            while (s->slot[k]) k = (k + 1) & (s->slots - 1);
            s->slot[k] = was[i];
        }
        free(was);
    }
    size_t k = bimv_hash(text, (size_t)length) & (s->slots - 1);
    for (; s->slot[k]; k = (k + 1) & (s->slots - 1)) {
        const uint8_t *e = s->strings.p + s->slot[k] - 1;
        if (rd32(e) == (uint32_t)length && !memcmp(e + 4, text, (size_t)length)) return s->slot[k] - 1;
    }
    const uint32_t at = (uint32_t)s->strings.n;
    uint8_t *e = grow(&s->strings, 4 + (((size_t)length + 4) & ~(size_t)3));
    wr32(e, (uint32_t)length);
    memcpy(e + 4, text, (size_t)length);
    s->slot[k] = at + 1;
    s->used++;
    return at;
}

static void write_block(sink *s, const bimv *b, uint32_t parent, uint32_t place) {
    const uint32_t at = (uint32_t)s->tree.n;
    grow(&s->tree, 12 + (size_t)b->count * 8);
    wr32(s->tree.p + at, (uint32_t)(b->type == BIMV_DICT ? BIMV_DICT : LIST_BLOCK) << 24 | (uint32_t)b->count * 2);
    wr32(s->tree.p + at + 4, parent);
    wr32(s->tree.p + at + 8, place);
    for (int i = 0; i < b->count; i++) {
        const bimv *v = b->item[i];
        const uint32_t slot = at + 12 + (uint32_t)i * 8;
        uint32_t length = 1, value = 0;
        if (v->type == BIMV_INT || v->type == BIMV_FLOAT) memcpy(&value, &v->i, 4);
        else if (v->type == BIMV_STRING) { length = (uint32_t)v->length; value = string_at(s, v->s, v->length); }
        else {
            length = v->type == BIMV_LIST ? (uint32_t)v->count * 4 : (uint32_t)v->count / 2;
            value = (uint32_t)s->tree.n;
            write_block(s, v, at, slot);
        }
        wr32(s->tree.p + slot, (uint32_t)v->type << 24 | length);
        wr32(s->tree.p + slot + 4, value);
    }
}

static int by_hash(const void *a, const void *b) {
    const uint32_t x = rd32(a), y = rd32(b);
    return x < y ? -1 : x > y;
}

static void put_chunk(buffer *out, const char *name, const buffer *data) {
    memcpy(grow(out, 4), name, 4);
    put32(out, (uint32_t)data->n);
    if (data->n) memcpy(grow(out, data->n), data->p, data->n);
}

uint8_t *bimv_write(const bimv *root, size_t *size) {
    sink s = { 0 };
    buffer out = { 0 }, hashes = { 0 };
    write_block(&s, root, NOWHERE, NOWHERE);
    for (size_t at = 0; at < s.strings.n; ) {
        const uint32_t n = rd32(s.strings.p + at);
        put32(&hashes, bimv_hash(s.strings.p + at + 4, n));
        put32(&hashes, (uint32_t)at);
        at += 4 + (((size_t)n + 4) & ~(size_t)3);
    }
    if (hashes.n) qsort(hashes.p, hashes.n / 8, 8, by_hash);
    memcpy(grow(&out, 12), "\"\"\"\"BIMV01\0", 12);
    put_chunk(&out, "BIMI", &s.tree);
    put_chunk(&out, "BIMB", &s.strings);
    put_chunk(&out, "BIMH", &hashes);
    memcpy(grow(&out, 4), "\"\"\"\"", 4);
    free(s.tree.p); free(s.strings.p); free(s.slot); free(hashes.p);
    *size = out.n;
    return out.p;
}
