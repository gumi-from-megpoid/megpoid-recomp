/* SHA-256 with HMAC, and AES-128 in counter mode, for link.c: small packets, so nothing here is made for speed. */
#ifndef MEGPOID_CRYPT_H
#define MEGPOID_CRYPT_H

#include <stddef.h>
#include <stdint.h>

void crypt_sha256(const void *d, size_t n, uint8_t out[32]);
void crypt_hmac(const uint8_t *key, size_t key_bytes, const void *d, size_t n, uint8_t out[32]);
/* The counter is all 16 bytes of `iv`, its last byte the lowest. In place, and the same way back. */
void crypt_aes_ctr(const uint8_t key[16], const uint8_t iv[16], uint8_t *d, size_t n);

#endif
