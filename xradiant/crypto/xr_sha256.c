//
//  xr_sha256.c — SHA-256, HMAC-SHA256, HKDF-SHA256 (portable C, no deps).
//

#include "xr_sha256.h"
#include <string.h>
#include <stdlib.h>

static const uint32_t xr_sha256_k[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static inline uint32_t ror32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void xr_sha256_block(xr_sha256_ctx *c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i*4] << 24) | ((uint32_t)p[i*4+1] << 16) |
               ((uint32_t)p[i*4+2] << 8) | (uint32_t)p[i*4+3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror32(w[i-15], 7) ^ ror32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = ror32(w[i-2], 17) ^ ror32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + xr_sha256_k[i] + w[i];
        uint32_t S0 = ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

void xr_sha256_init(xr_sha256_ctx *c) {
    c->h[0] = 0x6a09e667u; c->h[1] = 0xbb67ae85u; c->h[2] = 0x3c6ef372u; c->h[3] = 0xa54ff53au;
    c->h[4] = 0x510e527fu; c->h[5] = 0x9b05688cu; c->h[6] = 0x1f83d9abu; c->h[7] = 0x5be0cd19u;
    c->len = 0; c->buflen = 0;
}

void xr_sha256_update(xr_sha256_ctx *c, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    c->len += (uint64_t)len * 8;
    while (len > 0) {
        size_t take = 64 - c->buflen;
        if (take > len) take = len;
        memcpy(c->buf + c->buflen, p, take);
        c->buflen += take; p += take; len -= take;
        if (c->buflen == 64) { xr_sha256_block(c, c->buf); c->buflen = 0; }
    }
}

void xr_sha256_final(xr_sha256_ctx *c, uint8_t out[32]) {
    uint64_t bits = c->len;
    uint8_t pad[72];
    size_t padlen;
    pad[0] = 0x80;
    padlen = 1;
    size_t rem = (c->buflen + 1) % 64;
    size_t zeros = (rem <= 56) ? (56 - rem) : (120 - rem);
    memset(pad + 1, 0, zeros);
    padlen = 1 + zeros;
    for (int i = 0; i < 8; i++) pad[padlen + i] = (uint8_t)(bits >> (56 - i * 8));
    xr_sha256_update(c, pad, padlen + 8);
    (void)padlen;
    for (int i = 0; i < 8; i++) {
        out[i*4] = (uint8_t)(c->h[i] >> 24);
        out[i*4+1] = (uint8_t)(c->h[i] >> 16);
        out[i*4+2] = (uint8_t)(c->h[i] >> 8);
        out[i*4+3] = (uint8_t)(c->h[i]);
    }
}

void xr_sha256(const void *data, size_t len, uint8_t out[32]) {
    xr_sha256_ctx c;
    xr_sha256_init(&c);
    xr_sha256_update(&c, data, len);
    xr_sha256_final(&c, out);
}

void xr_hmac_sha256(const uint8_t *key, size_t keylen,
                    const uint8_t *msg, size_t msglen, uint8_t out[32]) {
    uint8_t kblock[64];
    memset(kblock, 0, sizeof(kblock));
    if (keylen > 64) {
        xr_sha256(key, keylen, kblock);
    } else if (keylen > 0) {
        memcpy(kblock, key, keylen);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(kblock[i] ^ 0x36);
        opad[i] = (uint8_t)(kblock[i] ^ 0x5c);
    }
    uint8_t inner[32];
    xr_sha256_ctx c;
    xr_sha256_init(&c);
    xr_sha256_update(&c, ipad, 64);
    if (msglen) xr_sha256_update(&c, msg, msglen);
    xr_sha256_final(&c, inner);
    xr_sha256_init(&c);
    xr_sha256_update(&c, opad, 64);
    xr_sha256_update(&c, inner, 32);
    xr_sha256_final(&c, out);
}

void xr_hkdf_sha256_32(const uint8_t *ikm, size_t ikmlen,
                       const uint8_t *salt, size_t saltlen,
                       const uint8_t *info, size_t infolen, uint8_t out[32]) {
    uint8_t prk[32];
    uint8_t zeros[32];
    memset(zeros, 0, sizeof(zeros));
    if (!salt || saltlen == 0) { salt = zeros; saltlen = 32; }
    xr_hmac_sha256(salt, saltlen, ikm, ikmlen, prk);
    /* T(1) = HMAC(prk, info || 0x01); info can be large (X-Wing binding is 2336 bytes) */
    uint8_t stackbuf[1024];
    uint8_t *buf = stackbuf;
    size_t bufsize = sizeof(stackbuf);
    if (infolen + 1 > bufsize) {
        buf = (uint8_t *)malloc(infolen + 1);
        if (!buf) return;
        bufsize = infolen + 1;
    }
    (void)bufsize;
    if (infolen && info) memcpy(buf, info, infolen);
    buf[infolen] = 0x01;
    xr_hmac_sha256(prk, 32, buf, infolen + 1, out);
    if (buf != stackbuf) free(buf);
}
