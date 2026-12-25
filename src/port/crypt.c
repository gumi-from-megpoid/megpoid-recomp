/* See crypt.h. FIPS 180-4, RFC 2104, FIPS 197 and SP 800-38A. */
#include "crypt.h"

#include <string.h>

static uint32_t turn(uint32_t v, int n) { return v >> n | v << (32 - n); }

static void sha_block(uint32_t h[8], const uint8_t *d) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)d[i * 4] << 24 | (uint32_t)d[i * 4 + 1] << 16 | (uint32_t)d[i * 4 + 2] << 8 | d[i * 4 + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        const uint32_t a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        const uint32_t b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof *v);
        v[4] += a;
        v[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}

typedef struct { uint32_t h[8]; uint8_t part[64]; size_t have; uint64_t all; } sha;

static void sha_begin(sha *s) {
    *s = (sha){ .h = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 } };
}
static void sha_add(sha *s, const void *data, size_t n) {
    const uint8_t *d = data;
    s->all += n;
    while (n) {
        const size_t k = n < 64 - s->have ? n : 64 - s->have;
        memcpy(s->part + s->have, d, k);
        s->have += k; d += k; n -= k;
        if (s->have == 64) { sha_block(s->h, s->part); s->have = 0; }
    }
}
static void sha_end(sha *s, uint8_t out[32]) {
    const uint64_t bits = s->all * 8;
    uint8_t end[72] = { 0x80 };
    const size_t pad = (s->have < 56 ? 56 : 120) - s->have;
    for (int i = 0; i < 8; i++) end[pad + (size_t)i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(s, end, pad + 8);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - i % 4 * 8));
}

void crypt_sha256(const void *d, size_t n, uint8_t out[32]) { sha s; sha_begin(&s); sha_add(&s, d, n); sha_end(&s, out); }

void crypt_hmac(const uint8_t *key, size_t key_bytes, const void *d, size_t n, uint8_t out[32]) {
    uint8_t k[64] = { 0 }, x[64];
    sha s;
    if (key_bytes > 64) crypt_sha256(key, key_bytes, k); else memcpy(k, key, key_bytes);
    for (int i = 0; i < 64; i++) x[i] = k[i] ^ 0x36;
    sha_begin(&s); sha_add(&s, x, 64); sha_add(&s, d, n); sha_end(&s, out);
    for (int i = 0; i < 64; i++) x[i] = k[i] ^ 0x5C;
    sha_begin(&s); sha_add(&s, x, 64); sha_add(&s, out, 32); sha_end(&s, out);
}

static uint8_t twice(uint8_t v) { return (uint8_t)(v << 1 ^ (v >> 7) * 0x1B); }

/* The S-box by its definition: the inverse, then the affine step. */
static const uint8_t *box(void) {
    static uint8_t t[256];
    static volatile int made;
    if (made) return t;
    uint8_t p = 1, q = 1, own[256];
    do {
        p = (uint8_t)(p ^ twice(p));                                    /* times 3 */
        q ^= (uint8_t)(q << 1); q ^= (uint8_t)(q << 2); q ^= (uint8_t)(q << 4);       /* over 3 */
        if (q & 0x80) q ^= 0x09;
        uint8_t v = q;
        for (int i = 1; i < 5; i++) v ^= (uint8_t)(q << i | q >> (8 - i));
        own[p] = v ^ 0x63;
    } while (p != 1);
    own[0] = 0x63;
    memcpy(t, own, sizeof t);       /* the same whoever does it */
    made = 1;
    return t;
}

void crypt_aes_ctr(const uint8_t key[16], const uint8_t iv[16], uint8_t *d, size_t n) {
    const uint8_t *s = box();
    uint8_t k[176], counter[16];
    memcpy(k, key, 16);
    for (int i = 16, round = 1; i < 176; i += 4) {
        uint8_t w[4];
        memcpy(w, k + i - 4, 4);
        if (i % 16 == 0) {
            const uint8_t first = w[0];
            w[0] = s[w[1]] ^ (uint8_t)round; w[1] = s[w[2]]; w[2] = s[w[3]]; w[3] = s[first];
            round = twice((uint8_t)round);
        }
        for (int j = 0; j < 4; j++) k[i + j] = k[i + j - 16] ^ w[j];
    }
    memcpy(counter, iv, 16);
    while (n) {
        uint8_t b[16], c[16];
        for (int i = 0; i < 16; i++) b[i] = counter[i] ^ k[i];
        for (int round = 1; round <= 10; round++) {
            for (int i = 0; i < 16; i++) c[i] = s[b[(i + i % 4 * 4) % 16]];
            for (int i = 0; i < 16; i += 4) {
                const uint8_t all = c[i] ^ c[i + 1] ^ c[i + 2] ^ c[i + 3];
                for (int j = 0; j < 4; j++) b[i + j] = round == 10 ? c[i + j] : c[i + j] ^ all ^ twice(c[i + j] ^ c[i + (j + 1) % 4]);
            }
            for (int i = 0; i < 16; i++) b[i] ^= k[round * 16 + i];
        }
        const size_t part = n < 16 ? n : 16;
        for (size_t i = 0; i < part; i++) d[i] ^= b[i];
        d += part;
        n -= part;
        for (int i = 15; i >= 0 && !++counter[i]; i--) { }
    }
}
