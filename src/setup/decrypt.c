/* The disc's program is encrypted. What follows is the PSP's own way to read a game of this one's kind (its tag is
 * 0xD91613F0, of the second type), with the numbers built into every console, which are public. The ciphers are
 * psprecomp's. The result carries its own check: a wrong byte anywhere and nothing comes out. */
#include "setup.h"

#include "../../third_party/psprecomp/tools/allegrexrecomp/crypto/aes.h"
#include "../../third_party/psprecomp/tools/allegrexrecomp/crypto/kirk.h"
#include "../../third_party/psprecomp/tools/allegrexrecomp/crypto/sha1.h"

#include <stdlib.h>
#include <string.h>

#define TAG 0xD91613F0u
enum { HEADER = 0x150, PLAIN = 0x80 };      /* the first part of the header is not encrypted, and checked too */
static const uint8_t SEED[16]  = { 0xEB, 0xFF, 0x40, 0xD8, 0xB4, 0x1A, 0xE1, 0x66, 0x91, 0x3B, 0x8F, 0x64, 0xB6, 0xFC, 0xB7, 0x12 };
static const uint8_t FOR_TAG[16] = { 0x11, 0x5A, 0x5D, 0x20, 0xD5, 0x3A, 0x8D, 0xD3, 0x9C, 0xC5, 0xAF, 0x41, 0x0F, 0x0F, 0x18, 0x6F };
static const uint8_t KIRK1[16] = { 0x98, 0xC9, 0x40, 0x97, 0x5C, 0x1D, 0x10, 0xE8, 0x7F, 0xE6, 0x0E, 0xA3, 0xFD, 0x03, 0xA8, 0xBA };
static const char WRONG[] = "The game's program is not the one expected. Is this an unchanged image of Megpoid the Music# (ULJM-06226)?\n"
    "ゲームのプログラムが想定と異なります。変更されていないディスクイメージか確認してください。";

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

const char *eboot_decrypt(const uint8_t *in, size_t bytes, uint8_t **out, size_t *out_bytes) {
    static const uint8_t none[16];
    *out = NULL;
    if (bytes >= 4 && !memcmp(in, "\x7f" "ELF", 4)) {       /* some images have it decrypted already */
        if (!(*out = malloc(bytes))) return WRONG;
        memcpy(*out, in, *out_bytes = bytes);
        return NULL;
    }
    if (bytes < HEADER || memcmp(in, "~PSP", 4) || rd32(in + 0xD0) != TAG) return WRONG;
    aes_ctx key;
    aes_init(&key, FOR_TAG, 128);

    uint8_t mask[0x90];
    for (int i = 0; i < (int)sizeof mask; i += 16) { memcpy(mask + i, SEED, 16); mask[i] = (uint8_t)(i / 16); }
    aes_cbc_decrypt(&key, none, mask, mask, sizeof mask);

    uint8_t part[0x60];                                     /* what is checked, and the header of the cipher's */
    memcpy(part, in + 0x140, 0x10);
    memcpy(part + 0x10, in + 0x12C, 0x14);
    memcpy(part + 0x24, in + 0x80, 0x30);
    memcpy(part + 0x54, in + 0xC0, 0x0C);
    uint8_t last[4];                                        /* sixteen bytes, of which four lie past the part */
    memcpy(last, in + 0xCC, 4);
    aes_cbc_decrypt(&key, none, part, part, sizeof part);

    uint8_t whole[4 + 16 + 0x58 + 16 + 0x40 + 16 + PLAIN], *w = whole, got[SHA1_DIGEST_SIZE];
    memcpy(w, in + 0xD0, 4);             w += 4;
    memcpy(w, mask, 16);                 w += 16;
    memset(w, 0, 0x58);                  w += 0x58;
    memcpy(w, part, 16);                 w += 16;
    uint8_t *const head = w;
    memcpy(w, part + 0x24, 0x3C);        w += 0x3C;
    memcpy(w, last, 4);                  w += 4;
    memcpy(w, in + 0xB0, 16);            w += 16;
    memcpy(w, in, PLAIN);
    sha1(whole, sizeof whole, got);
    if (memcmp(got, part + 0x10, sizeof got)) return WRONG;

    /* The cipher's own header, the plain part again, and the program after that. */
    const size_t body = bytes - HEADER, all = KIRK1_HEADER_SIZE + PLAIN + body;
    uint8_t *k = calloc(1, all), *plain;
    if (!k) return WRONG;
    for (int i = 0; i < 0x40; i++) k[i] = head[i] ^ mask[0x10 + i];
    aes_cbc_decrypt(&key, none, k, k, 0x40);
    for (int i = 0; i < 0x40; i++) k[i] ^= mask[0x50 + i];
    memcpy(k + 0x70, in + 0xB0, 16);
    k[0x60] = 1;
    memcpy(k + KIRK1_HEADER_SIZE, in, PLAIN);
    memcpy(k + KIRK1_HEADER_SIZE + PLAIN, in + HEADER, body);
    uint32_t n = 0;
    kirk1_info info;
    const kirk_result r = kirk_cmd1_decrypt(KIRK1, k, all, &info, &plain, &n);
    if (r != KIRK_OK || n < 4 || memcmp(plain, "\x7f" "ELF", 4) || !(*out = malloc(n))) { free(k); return WRONG; }
    memcpy(*out, plain, *out_bytes = n);
    free(k);
    return NULL;
}
