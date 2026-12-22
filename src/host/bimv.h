/* "BIMV" files: how the game keeps its song list, its charts, its menus and the index of its archive. A
 * file is a tree of lists and dictionaries, whose leaves are whole numbers, floats and strings. */
#ifndef MEGPOID_BIMV_H
#define MEGPOID_BIMV_H

#include <stddef.h>
#include <stdint.h>

typedef enum { BIMV_INT = 1, BIMV_FLOAT = 2, BIMV_STRING = 5, BIMV_LIST = 7, BIMV_DICT = 8 } bimv_type;

typedef struct bimv {
    bimv_type type;
    union { int32_t i; float f; char *s; };
    int length;                  /* of a string: it may hold any byte */
    int count, room;             /* a dictionary's items are key, value, key, value */
    struct bimv **item;
} bimv;

/* NULL if it is no such file. */
bimv *bimv_read(const uint8_t *data, size_t size);
/* For the caller to free. */
uint8_t *bimv_write(const bimv *root, size_t *size);
void  bimv_free(bimv *b);
bimv *bimv_copy(const bimv *b);

bimv *bimv_int(int32_t v);
bimv *bimv_float(float v);
bimv *bimv_string(const char *s);
bimv *bimv_bytes(const char *s, int length);
bimv *bimv_new(bimv_type list_or_dict);
void  bimv_add(bimv *list, bimv *item);
/* The value of a dictionary's key, or NULL; and gives it another. */
bimv *bimv_get(const bimv *dict, const char *key);
void  bimv_set(bimv *dict, const char *key, bimv *value);
/* The string under a key, or "". */
const char *bimv_text(const bimv *dict, const char *key);

/* The hash the game finds names by: CRC-32. */
uint32_t bimv_hash(const void *p, size_t n);

#endif
