/* What of a typed text the game can take, and the game's own text back. */
#include "../src/host/osk.h"
#include <stdio.h>
#include <string.h>
typedef uint_least16_t char16_t;     /* macOS has no uchar.h */
#define CHECK(x) do { if (!(x)) { printf("osk: FAILED at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int fits(const char16_t *in, int limit, const char16_t *want) {
    uint16_t out[64];
    int n = 0, w = 0;
    memset(out, 0xEE, sizeof out);
    while (in[n]) n++;
    while (want[w]) w++;
    return osk_fit((const uint16_t *)in, n, limit, out) == w && !memcmp(out, want, ((size_t)w + 1) * 2) && out[limit + 1] == 0xEEEE;
}

int main(void) {
    CHECK(fits(u"GUMI", 8, u"GUMI"));
    CHECK(fits(u"", 8, u""));
    CHECK(fits(u"めぐっぽいど", 8, u"めぐっぽいど"));
    CHECK(fits(u"日本語の長い名前です", 8, u"日本語の長い名前"));
    CHECK(fits(u"か\u3099き", 8, u"がき"));               /* a kana and its mark apart, as macOS pastes them */
    CHECK(fits(u"ｶﾞｰ①♪☆", 8, u"ｶﾞｰ①♪☆"));
    CHECK(fits(u"\u301C\u2212\u00A5", 8, u"\uFF5E\uFF0D\\"));
    CHECK(fits(u"a🎤é한\n\tb", 8, u"ab"));                   /* not in Shift-JIS */
    CHECK(fits(u"🎤🎤🎤🎤123456789", 8, u"12345678"));       /* and not counted */
    uint16_t out[64];
    CHECK(osk_from_game("\x82\xDF\x82\xAE", 8, out) == 2 && !memcmp(out, u"めぐ", 6));
    CHECK(osk_from_game("", 8, out) == 0 && !out[0]);
    CHECK(osk_from_game("\x82", 8, out) == 0 && !out[0]);    /* cut in half */
    puts("osk: passed");
    return 0;
}
