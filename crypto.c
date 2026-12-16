// crypto.c - see crypto.h. SHA-256 as in FIPS 180-4, HMAC as in RFC 2104.
#include "crypto.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t h[8];
    uint64_t n;
    uint8_t b[64];
} sha;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))

static void block(sha *s, const uint8_t *p) {
    uint32_t w[64], a[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3, s1 = R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10;
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(a, s->h, sizeof a);
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = a[7] + (R(a[4], 6) ^ R(a[4], 11) ^ R(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
        uint32_t t2 = (R(a[0], 2) ^ R(a[0], 13) ^ R(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        memmove(a + 1, a, 7 * sizeof *a);
        a[4] += t1;
        a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++)
        s->h[i] += a[i];
}
static void init(sha *s) {
    static const uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, h, sizeof h);
    s->n = 0;
}
static void update(sha *s, const void *d, size_t n) {
    const uint8_t *p = d;
    while (n) {
        size_t k = s->n % 64, m = 64 - k < n ? 64 - k : n;
        memcpy(s->b + k, p, m);
        s->n += m;
        p += m;
        n -= m;
        if (s->n % 64 == 0)
            block(s, s->b);
    }
}
static void finish(sha *s, uint8_t out[32]) {
    uint64_t bits = s->n * 8;
    uint8_t pad = 0x80, z = 0;
    update(s, &pad, 1);
    while (s->n % 64 != 56)
        update(s, &z, 1);
    for (int i = 7; i >= 0; i--) {
        uint8_t c = (uint8_t)(bits >> (8 * i));
        update(s, &c, 1);
    }
    for (int i = 0; i < 32; i++)
        out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

void fs_sha256(const void *data, size_t n, uint8_t out[32]) {
    sha s;
    init(&s);
    update(&s, data, n);
    finish(&s, out);
}

void fs_hmac(const uint8_t *key, size_t key_n, const void *a, size_t a_n, const void *b, size_t b_n, uint8_t out[32]) {
    uint8_t k[64] = {0}, pad[64], inner[32];
    sha s;
    if (key_n > 64)
        fs_sha256(key, key_n, k);
    else
        memcpy(k, key, key_n);
    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x36;
    init(&s);
    update(&s, pad, 64);
    update(&s, a, a_n);
    if (b)
        update(&s, b, b_n);
    finish(&s, inner);
    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x5c;
    init(&s);
    update(&s, pad, 64);
    update(&s, inner, 32);
    finish(&s, out);
}

int fs_equal(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++)
        d |= a[i] ^ b[i];
    return !d;
}

#ifdef __PROSPERO__
int sceRandomGetRandomNumber(void *buf, size_t n);
int fs_random(void *buf, size_t n) {
    uint8_t *p = buf;
    while (n) {
        size_t k = n < 64 ? n : 64;
        if (sceRandomGetRandomNumber(p, k) != 0) {
            arc4random_buf(p, n);
            return 0;
        }
        p += k;
        n -= k;
    }
    return 0;
}
#else
#include <sys/random.h>
int fs_random(void *buf, size_t n) {
    uint8_t *p = buf;
    while (n) {
        ssize_t k = getrandom(p, n, 0);
        if (k <= 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}
#endif

void fs_hex(const uint8_t *in, size_t n, char *out) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = d[in[i] >> 4];
        out[2 * i + 1] = d[in[i] & 15];
    }
    out[2 * n] = 0;
}
int fs_unhex(const char *in, uint8_t *out, size_t n) {
    for (size_t i = 0; i < 2 * n; i++) {
        char c = in[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0)
            return -1;
        if (i & 1)
            out[i / 2] |= (uint8_t)v;
        else
            out[i / 2] = (uint8_t)(v << 4);
    }
    return 0;
}
