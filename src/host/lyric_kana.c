/* See lyric_latin.h: where there is no dictionary, kana by the table and kanji as they are. The files of the
 * folder "lyrics" that come with the game's data were made on a Mac, so this is only for lines they lack. */
#include "lyric_latin.h"
#include "../port/port.h"

#include <string.h>

static const char *const KANA[] = {     /* from U+3041 */
    "a", "a", "i", "i", "u", "u", "e", "e", "o", "o", "ka", "ga", "ki", "gi", "ku", "gu", "ke", "ge", "ko", "go", "sa", "za", "shi", "ji", "su", "zu", "se", "ze", "so", "zo",
    "ta", "da", "chi", "ji", "", "tsu", "zu", "te", "de", "to", "do", "na", "ni", "nu", "ne", "no", "ha", "ba", "pa", "hi", "bi", "pi", "fu", "bu", "pu", "he", "be", "pe", "ho", "bo", "po",
    "ma", "mi", "mu", "me", "mo", "ya", "ya", "yu", "yu", "yo", "yo", "ra", "ri", "ru", "re", "ro", "wa", "wa", "i", "e", "o", "n", "vu", "ka", "ke" };

static const char *mark_of(uint32_t c) {
    static const struct { uint32_t c; const char *s; } MARK[] = { { 0x3001, "," }, { 0x3002, "." }, { 0x300C, "\"" }, { 0x300D, "\"" }, { 0x300E, "\"" }, { 0x300F, "\"" }, { 0x301C, "~" }, { 0xFF5E, "~" },
        { 0x30FB, " " }, { 0x2026, "..." }, { 0x3000, " " }, { 0x2019, "'" } };
    for (size_t i = 0; i < sizeof MARK / sizeof *MARK; i++) if (MARK[i].c == c) return MARK[i].s;
    return NULL;
}

char *lyric_latin(const char *s) {
    char *out = str("%*s", (int)strlen(s) * 4 + 1, "");
    size_t n = 0;
    int doubled = 0;
    for (uint32_t c; (c = str_letter(&s)); ) {
        const uint32_t low = c >= 0x30A1 && c <= 0x30F6 ? c - 0x60 : c;
        char letter[5];
        if (low == 0x3063) { doubled = 1; continue; }
        if (c == 0x30FC) { if (n) { out[n] = out[n - 1]; n++; } continue; }
        const char *k = low >= 0x3041 && low <= 0x3096 ? KANA[low - 0x3041] : NULL;
        /* A small ya, yu or yo takes the place of an i. */
        if (k && (low == 0x3083 || low == 0x3085 || low == 0x3087) && n && out[n - 1] == 'i') {
            n--;
            if (n && (out[n - 1] == 'h' || out[n - 1] == 'j')) k++;
        } else if (k && low < 0x304B && low & 1 && n && strchr("uei", out[n - 1])) n--;
        if (!k) k = mark_of(c);
        if (!k && c >= 0xFF01 && c <= 0xFF5D) c -= 0xFEE0;
        if (!k) { str_put(c, letter); k = letter; }
        if (doubled && *k >= 'a' && *k <= 'z') out[n++] = *k == 'c' ? 't' : *k;
        doubled = 0;
        for (; *k; k++) out[n++] = *k;
    }
    out[n] = 0;
    return out;
}
