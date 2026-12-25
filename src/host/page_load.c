#include "page.h"
#include "welcome.h"

#include "../port/port.h"

#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LARGEST 0x40000u

/* A tree's file is its magic, three chunks (the tree, its strings, their hashes) and four bytes. */
static uint32_t size_of(uint32_t at) {
    uint32_t n = 12;
    for (int chunk = 0; chunk < 3; chunk++) {
        if (!psp_mem_ptr(at + n, 8)) return 0;
        const uint32_t size = psp_read32(at + n + 4);
        if (size > LARGEST) return 0;
        n += 8 + size;
        if (n > LARGEST) return 0;
    }
    return n + 4;
}

int page_on_load(void) {
    const uint32_t at = psp_cpu.r[4];
    const uint8_t *head = psp_mem_ptr(at, 12);
    if (!head || memcmp(head, "\"\"\"\"BIMV01", 10)) return 0;
    const uint32_t n = size_of(at);
    uint8_t *d = n ? psp_mem_ptr(at, n) : NULL;
    if (!d || !memmem(d, n, "UserControl", 11)) return 0;
    bimv *root = bimv_read(d, n);
    if (root && page_edit(root)) {
        /* With nothing to load, there is nothing to choose either. */
        const int alone = !save_there() && page_hide_start(root);
        size_t size;
        uint8_t *now = bimv_write(root, &size);
        if (now && size <= n) { memcpy(d, now, size); if (alone) welcome_new_game(); }
        else fprintf(stderr, "page: %s does not fit in its place\n", bimv_text(root->item[1], "Class"));
        free(now);
    }
    bimv_free(root);
    return 0;
}
