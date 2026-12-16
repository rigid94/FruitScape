// crypto.h - SHA-256, HMAC-SHA256 and random bytes: what the pairing with the PC needs (proto.h).
#pragma once
#include <stddef.h>
#include <stdint.h>

void fs_sha256(const void *data, size_t n, uint8_t out[32]);
// HMAC-SHA256 over the pieces a, then b (b may be NULL)
void fs_hmac(const uint8_t *key, size_t key_n, const void *a, size_t a_n, const void *b, size_t b_n, uint8_t out[32]);
int fs_equal(const uint8_t *a, const uint8_t *b, size_t n);   // 1: the same (takes the same time either way)
int fs_random(void *buf, size_t n);                           // 0, or -1 when the system has none
void fs_hex(const uint8_t *in, size_t n, char *out);          // out: 2 * n + 1 bytes
int fs_unhex(const char *in, uint8_t *out, size_t n);         // 0 when in starts with 2 * n hex digits
