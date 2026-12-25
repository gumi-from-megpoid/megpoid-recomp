/* See osk.h. */
#include "osk.h"

#include "../port/port.h"

#include <string.h>

/* One letter as the game has it. 0 if it has none. */
static uint16_t known(uint16_t c) {
    if (c < 0x20 || c == 0x7F) return 0;
    if (c == 0x301C) c = 0xFF5E;            /* the wave dash and the minus of Shift-JIS proper, */
    if (c == 0x2212) c = 0xFF0D;            /* which Microsoft's table, the game's, has elsewhere */
    if (c == 0xA5) c = '\\';
    return sjis_of(c) > 0 ? c : 0;
}

/* A kana and its mark are one letter: か and ゛ が. 0 if they do not go together. */
static uint16_t with_mark(uint16_t c, uint16_t mark) {
    const uint16_t low = c >= 0x30A1 && c <= 0x30FA ? (uint16_t)(c - 0x60) : c;
    if (mark == 0x309A) return low >= 0x306F && low <= 0x307B && (low - 0x306F) % 3 == 0 ? (uint16_t)(c + 2) : 0;
    if (mark != 0x3099) return 0;
    if (low == 0x3046) return (uint16_t)(0x3094 + c - low);
    if ((low >= 0x304B && low <= 0x3061 && low & 1) || low == 0x3064 || low == 0x3066 || low == 0x3068) return (uint16_t)(c + 1);
    return low >= 0x306F && low <= 0x307B && (low - 0x306F) % 3 == 0 ? (uint16_t)(c + 1) : 0;
}

int osk_fit(const uint16_t *in, int n, int limit, uint16_t *out) {
    int length = 0;
    for (int i = 0; i < n && length < limit; i++) {
        uint16_t c = in[i];
        const uint16_t both = i + 1 < n ? with_mark(c, in[i + 1]) : 0;
        if (both) { c = both; i++; }
        if ((c = known(c))) out[length++] = c;
    }
    out[length] = 0;
    return length;
}

int osk_from_game(const char *sjis, int limit, uint16_t *out) {
    void *pool = pool_in();
    const char *s = str_from_sjis(sjis, strlen(sjis));
    uint16_t all[256];
    int n = 0;
    for (uint32_t c; n < 256 && (c = str_letter(&s)); ) all[n++] = (uint16_t)c;
    pool_out(pool);
    return osk_fit(all, n, limit, out);
}
