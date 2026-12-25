/* tools/prepare_elf.py for the player's computer or phone: that file says what is done here and why. Tests compare them. */
#include "setup.h"

#include <stdlib.h>
#include <string.h>

#define BASE 0x08804000u
enum { R_32 = 2, R_26 = 4, R_HI16 = 5, R_LO16 = 6, MOST_HIGH = 256, MOST_STUBS = 256 };
static const char WRONG[] = "The game's program is damaged.\nゲームのプログラムが壊れています。";

typedef struct { uint8_t *d; size_t n; int bad; } elf;

static uint32_t rd32(elf *e, size_t o) {
    if (o > e->n || e->n - o < 4) { e->bad = 1; return 0; }
    const uint8_t *p = e->d + o;
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t rd16(elf *e, size_t o) {
    if (o > e->n || e->n - o < 2) { e->bad = 1; return 0; }
    return e->d[o] | (uint32_t)e->d[o + 1] << 8;
}
static void wr32(elf *e, size_t o, uint32_t v) {
    if (o > e->n || e->n - o < 4) { e->bad = 1; return; }
    for (int i = 0; i < 4; i++) e->d[o + (size_t)i] = (uint8_t)(v >> 8 * i);
}

typedef struct { uint32_t offset, address; } segment;

static void relocate(elf *e, const segment *seg, uint32_t segs, size_t table, size_t size) {
    struct { size_t at; uint32_t add; } high[MOST_HIGH];
    int highs = 0;
    if (table > e->n || size > e->n - table) { e->bad = 1; return; }
    for (size_t o = table; o + 8 <= table + size && !e->bad; o += 8) {
        const uint32_t offset = rd32(e, o), kind = e->d[o + 4], in = e->d[o + 5], to = e->d[o + 6];
        if (in >= segs || to >= segs) { e->bad = 1; return; }
        const size_t at = (size_t)seg[in].offset + offset;
        const uint32_t add = BASE + seg[to].address, old = rd32(e, at);
        switch (kind) {
        case R_32: wr32(e, at, old + add); break;
        case R_26: wr32(e, at, (old & 0xFC000000u) | (((old & 0x3FFFFFFu) + (add >> 2)) & 0x3FFFFFFu)); break;
        case R_HI16:
            if (highs == MOST_HIGH) { e->bad = 1; return; }
            high[highs].at = at;
            high[highs++].add = add;
            break;
        case R_LO16: {
            const uint32_t low = (uint32_t)(int32_t)(int16_t)old;
            for (int i = 0; i < highs; i++) {
                if (high[i].add != add) e->bad = 1;
                const uint32_t hi = rd32(e, high[i].at), target = (hi << 16) + low + add;
                wr32(e, high[i].at, (hi & 0xFFFF0000u) | (target + 0x8000u) >> 16);
            }
            highs = 0;
            wr32(e, at, (old & 0xFFFF0000u) | ((low + add) & 0xFFFFu));
            break;
        }
        default: e->bad = 1;
        }
        wr32(e, o, BASE + seg[in].address + offset);
    }
    if (highs) e->bad = 1;
}

const char *elf_prepare(const uint8_t *in, size_t bytes, uint8_t **out, size_t *out_bytes) {
    static const char ADDED[] = ".text\0.sceStub.text";       /* with the 0 at its end */
    *out = NULL;
    if (bytes < 52 || memcmp(in, "\x7f" "ELF", 4) || bytes > 64u << 20) return WRONG;
    elf e = { malloc(bytes), bytes, 0 };
    if (!e.d) return WRONG;
    memcpy(e.d, in, bytes);
    const uint32_t entry = rd32(&e, 24), phoff = rd32(&e, 28), shoff = rd32(&e, 32);
    const uint32_t phent = rd16(&e, 42), phnum = rd16(&e, 44), shent = rd16(&e, 46), shnum = rd16(&e, 48), shstr = rd16(&e, 50);
    segment seg[16];
    if (!phnum || phnum > 16 || shstr >= shnum) e.bad = 1;
    for (uint32_t i = 0; i < phnum && !e.bad; i++) seg[i] = (segment){ rd32(&e, phoff + i * phent + 4), rd32(&e, phoff + i * phent + 8) };
    if (e.bad) goto wrong;
    uint32_t at = seg[0].address;
    int tables = 0;
    for (uint32_t i = 0; i < shnum; i++) tables += rd32(&e, shoff + i * shent + 4) == 0x700000A0u;
    if (at == 0 && tables) {
        for (uint32_t i = 0; i < shnum && !e.bad; i++) {
            const size_t h = shoff + i * shent;
            if (rd32(&e, h + 4) == 0x700000A0u) relocate(&e, seg, phnum, rd32(&e, h + 16), rd32(&e, h + 20));
        }
        for (uint32_t i = 0; i < shnum; i++) {
            const size_t h = shoff + i * shent;
            if (rd32(&e, h + 8) & 2) wr32(&e, h + 12, rd32(&e, h + 12) + BASE);
        }
        for (uint32_t i = 0; i < phnum; i++) wr32(&e, phoff + i * phent + 8, seg[i].address + BASE);
        wr32(&e, 24, entry + BASE);
        at = BASE;
    }

    const uint32_t bias = seg[0].offset - at, info = rd32(&e, phoff + 12) & 0x7FFFFFFFu;
    uint32_t top = rd32(&e, info + 0x2C), stubs[MOST_STUBS], found = 0;
    const uint32_t end = rd32(&e, info + 0x30);
    while (top < end && !e.bad) {
        const uint32_t words = rd32(&e, top + bias + 8) & 255;
        if (!words || found == MOST_STUBS) { e.bad = 1; break; }
        stubs[found++] = rd32(&e, top + bias + 16);
        top += words * 4;
    }
    const size_t names = shoff + shstr * shent, table = rd32(&e, names + 16), size = rd32(&e, names + 20);
    if (e.bad || table > bytes || size > bytes - table) goto wrong;
    int text = 0;
    for (uint32_t i = 0; i < shnum && !e.bad; i++) {
        const size_t h = shoff + i * shent;
        const uint32_t old = rd32(&e, h), address = rd32(&e, h + 12);
        if (rd32(&e, h + 4) != 1 || !(rd32(&e, h + 8) & 4) || old >= size || e.d[table + old]) continue;
        int stub = 0;
        for (uint32_t k = 0; k < found; k++) stub |= stubs[k] == address;
        if (stub) wr32(&e, h, (uint32_t)size + 6);
        else if (!text) { wr32(&e, h, (uint32_t)size); text = 1; }
    }
    wr32(&e, names + 16, (uint32_t)bytes);
    wr32(&e, names + 20, (uint32_t)(size + sizeof ADDED));
    if (e.bad || !text || !(*out = malloc(*out_bytes = bytes + size + sizeof ADDED))) goto wrong;
    memcpy(*out, e.d, bytes);
    memcpy(*out + bytes, e.d + table, size);
    memcpy(*out + bytes + size, ADDED, sizeof ADDED);
    free(e.d);
    return NULL;
wrong:
    free(e.d);
    return WRONG;
}
