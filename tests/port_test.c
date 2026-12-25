/* What src/port does by itself where a system has it built in: known answers. */
#include "../src/port/crypt.h"
#include "../src/port/port.h"

#include <stdio.h>
#include <string.h>

static int g_bad;
static void is(const char *what, const void *d, size_t n, const char *hex) {
    char got[129] = "";
    for (size_t i = 0; i < n && i < 64; i++) snprintf(got + i * 2, 3, "%02x", ((const uint8_t *)d)[i]);
    if (strcmp(got, hex)) { printf("port: %s: %s, not %s\n", what, got, hex); g_bad = 1; }
}
static void same(const char *what, const char *a, const char *b) { if (!a || strcmp(a, b)) { printf("port: %s: \"%s\", not \"%s\"\n", what, a ? a : "(null)", b); g_bad = 1; } }

static int g_done[100];
static void one(void *arg, int i) { ((int *)arg)[i]++; }
static void job(void *arg) { sleep_seconds(0.02); __atomic_add_fetch((int *)arg, 1, __ATOMIC_SEQ_CST); }

int main(void) {
    uint8_t out[32], key[20], d[64];
    crypt_sha256("abc", 3, out);
    is("SHA-256", out, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    crypt_sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, out);
    is("SHA-256 of two blocks", out, 32, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    memset(key, 0x0B, sizeof key);
    crypt_hmac(key, 20, "Hi There", 8, out);        /* RFC 4231 */
    is("HMAC", out, 32, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    /* SP 800-38A, F.5.1 */
    static const uint8_t K[16] = { 0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
    static const uint8_t IV[16] = { 0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff };
    static const uint8_t TEXT[32] = { 0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
                                      0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51 };
    memcpy(d, TEXT, 32);
    crypt_aes_ctr(K, IV, d, 32);
    is("AES", d, 32, "874d6191b620e3261bef6864990db6ce9806f66b7970fdff8617187bb9fffdff");

    void *pool = pool_in();
    static const char JA[] = "メグッポイド①～髙ｱ";
    is("Shift-JIS", str_to_sjis("メ①ｱ"), 5, "83818740b1");
    same("Shift-JIS and back", str_from_sjis(str_to_sjis(JA), strlen(str_to_sjis(JA))), JA);
    same("trim", str_trim(" \t a b\n"), "a b");
    pool_out(pool);

    share_out(100, one, g_done);
    for (int i = 0; i < 100; i++) if (g_done[i] != 1) { printf("port: share_out: %d done %d times\n", i, g_done[i]); g_bad = 1; }
    int count = 0;
    crew *c = crew_new("test", 4);
    tally *t = tally_new();
    for (int i = 0; i < 40; i++) crew_do(c, t, job, &count);
    if (!tally_wait(t, 0.001)) { printf("port: tally_wait came back early\n"); g_bad = 1; }
    if (tally_wait(t, -1) || count != 40) { printf("port: crew: %d of 40\n", count); g_bad = 1; }
    if (!g_bad) printf("port: ok\n");
    return g_bad;
}
