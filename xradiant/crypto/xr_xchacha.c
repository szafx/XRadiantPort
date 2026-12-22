//
//  xr_xchacha.c — HChaCha20 + ChaCha20 + Poly1305 (XChaCha20-Poly1305 IETF AEAD decrypt).
//

#include "xr_xchacha.h"
#include <string.h>

static inline uint32_t rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

static inline uint32_t load32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void store32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void store64le(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

#define QR(a, b, c, d) do { \
    a += b; d ^= a; d = rotl32(d, 16); \
    c += d; b ^= c; b = rotl32(b, 12); \
    a += b; d ^= a; d = rotl32(d, 8);  \
    c += d; b ^= c; b = rotl32(b, 7);  \
} while (0)

static void chacha20_rounds(uint32_t x[16]) {
    for (int i = 0; i < 10; i++) {
        QR(x[0], x[4], x[8],  x[12]);
        QR(x[1], x[5], x[9],  x[13]);
        QR(x[2], x[6], x[10], x[14]);
        QR(x[3], x[7], x[11], x[15]);
        QR(x[0], x[5], x[10], x[15]);
        QR(x[1], x[6], x[11], x[12]);
        QR(x[2], x[7], x[8],  x[13]);
        QR(x[3], x[4], x[9],  x[14]);
    }
}

static void chacha20_block(uint8_t out[64], const uint32_t key[8], uint32_t counter, const uint32_t nonce[3]) {
    uint32_t in[16], x[16];
    in[0] = 0x61707865u; in[1] = 0x3320646eu; in[2] = 0x79622d32u; in[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) in[4 + i] = key[i];
    in[12] = counter;
    in[13] = nonce[0]; in[14] = nonce[1]; in[15] = nonce[2];
    memcpy(x, in, sizeof(x));
    chacha20_rounds(x);
    for (int i = 0; i < 16; i++) store32le(out + 4 * i, x[i] + in[i]);
}

static void hchacha20(uint8_t out[32], const uint32_t key[8], const uint32_t nonce16[4]) {
    uint32_t x[16];
    x[0] = 0x61707865u; x[1] = 0x3320646eu; x[2] = 0x79622d32u; x[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) x[4 + i] = key[i];
    for (int i = 0; i < 4; i++) x[12 + i] = nonce16[i];
    chacha20_rounds(x);
    store32le(out + 0,  x[0]);
    store32le(out + 4,  x[1]);
    store32le(out + 8,  x[2]);
    store32le(out + 12, x[3]);
    store32le(out + 16, x[12]);
    store32le(out + 20, x[13]);
    store32le(out + 24, x[14]);
    store32le(out + 28, x[15]);
}

/* ---------------- Poly1305 (donna 32-bit limbs) ---------------- */

typedef struct {
    uint32_t r[5];
    uint32_t h[5];
    uint32_t pad[4];
    size_t leftover;
    uint8_t buffer[16];
} xr_poly1305_ctx;

static void poly1305_init(xr_poly1305_ctx *st, const uint8_t key[32]) {
    st->r[0] = (load32le(key + 0)) & 0x3ffffff;
    st->r[1] = (load32le(key + 3) >> 2) & 0x3ffff03;
    st->r[2] = (load32le(key + 6) >> 4) & 0x3ffc0ff;
    st->r[3] = (load32le(key + 9) >> 6) & 0x3f03fff;
    st->r[4] = (load32le(key + 12) >> 8) & 0x00fffff;
    st->pad[0] = load32le(key + 16);
    st->pad[1] = load32le(key + 20);
    st->pad[2] = load32le(key + 24);
    st->pad[3] = load32le(key + 28);
    st->h[0] = st->h[1] = st->h[2] = st->h[3] = st->h[4] = 0;
    st->leftover = 0;
}

static void poly1305_blocks(xr_poly1305_ctx *st, const uint8_t *m, size_t bytes, uint32_t hibit) {
    const uint32_t r0 = st->r[0], r1 = st->r[1], r2 = st->r[2], r3 = st->r[3], r4 = st->r[4];
    const uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    while (bytes >= 16) {
        h0 += (load32le(m + 0)) & 0x3ffffff;
        h1 += (load32le(m + 3) >> 2) & 0x3ffffff;
        h2 += (load32le(m + 6) >> 4) & 0x3ffffff;
        h3 += (load32le(m + 9) >> 6) & 0x3ffffff;
        h4 += (load32le(m + 12) >> 8) | hibit;

        uint64_t d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 + (uint64_t)h4 * s1;
        uint64_t d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 + (uint64_t)h4 * s2;
        uint64_t d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 + (uint64_t)h4 * s3;
        uint64_t d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 + (uint64_t)h4 * s4;
        uint64_t d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 + (uint64_t)h4 * r0;

        uint32_t cc;
        cc = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x3ffffff; d1 += cc;
        cc = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x3ffffff; d2 += cc;
        cc = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x3ffffff; d3 += cc;
        cc = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x3ffffff; d4 += cc;
        cc = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x3ffffff;
        h0 += cc * 5; cc = h0 >> 26; h0 &= 0x3ffffff; h1 += cc;

        m += 16;
        bytes -= 16;
    }
    st->h[0] = h0; st->h[1] = h1; st->h[2] = h2; st->h[3] = h3; st->h[4] = h4;
}

static void poly1305_update(xr_poly1305_ctx *st, const uint8_t *m, size_t bytes) {
    if (st->leftover) {
        size_t want = 16 - st->leftover;
        if (want > bytes) want = bytes;
        memcpy(st->buffer + st->leftover, m, want);
        bytes -= want; m += want; st->leftover += want;
        if (st->leftover < 16) return;
        poly1305_blocks(st, st->buffer, 16, 1u << 24);
        st->leftover = 0;
    }
    if (bytes >= 16) {
        size_t want = bytes & ~(size_t)15;
        poly1305_blocks(st, m, want, 1u << 24);
        m += want; bytes -= want;
    }
    if (bytes) {
        memcpy(st->buffer, m, bytes);
        st->leftover = bytes;
    }
}

static void poly1305_finish(xr_poly1305_ctx *st, uint8_t mac[16]) {
    if (st->leftover) {
        uint8_t *b = st->buffer;
        size_t i = st->leftover;
        b[i++] = 1;
        while (i < 16) b[i++] = 0;
        poly1305_blocks(st, b, 16, 0);
    }
    uint32_t h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    uint32_t c;
    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;

    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    uint32_t g4 = h4 + c - (1u << 26);

    uint32_t mask = (g4 >> 31) - 1u;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;

    /* combine to 128-bit and add pad */
    uint32_t f0 = (uint32_t)(((h0) | (h1 << 26)) & 0xffffffffu);
    uint32_t f1 = (uint32_t)(((h1 >> 6) | (h2 << 20)) & 0xffffffffu);
    uint32_t f2 = (uint32_t)(((h2 >> 12) | (h3 << 14)) & 0xffffffffu);
    uint32_t f3 = (uint32_t)(((h3 >> 18) | (h4 << 8)) & 0xffffffffu);

    uint64_t ff = (uint64_t)f0 + st->pad[0];
    f0 = (uint32_t)ff;
    ff = (uint64_t)f1 + st->pad[1] + (ff >> 32);
    f1 = (uint32_t)ff;
    ff = (uint64_t)f2 + st->pad[2] + (ff >> 32);
    f2 = (uint32_t)ff;
    ff = (uint64_t)f3 + st->pad[3] + (ff >> 32);
    f3 = (uint32_t)ff;

    store32le(mac + 0, f0);
    store32le(mac + 4, f1);
    store32le(mac + 8, f2);
    store32le(mac + 12, f3);
}

/* ---------------- XChaCha20-Poly1305 AEAD decrypt ---------------- */

int xr_xchacha20poly1305_decrypt(const uint8_t key[32], const uint8_t nonce[24],
                                 const uint8_t *aad, size_t aadlen,
                                 const uint8_t *ct, size_t ctlen,
                                 const uint8_t *tag, size_t taglen,
                                 uint8_t *pt) {
    if (!key || !nonce || !pt) return -1;
    uint32_t k[8];
    for (int i = 0; i < 8; i++) k[i] = load32le(key + 4 * i);
    uint32_t n16[4];
    for (int i = 0; i < 4; i++) n16[i] = load32le(nonce + 4 * i);
    uint8_t subkey[32];
    hchacha20(subkey, k, n16);
    uint32_t sk[8];
    for (int i = 0; i < 8; i++) sk[i] = load32le(subkey + 4 * i);
    uint32_t n12[3];
    n12[0] = 0;
    n12[1] = load32le(nonce + 16);
    n12[2] = load32le(nonce + 20);

    /* poly1305 key: block with counter 0 */
    uint8_t blk0[64];
    chacha20_block(blk0, sk, 0, n12);
    xr_poly1305_ctx pctx;
    poly1305_init(&pctx, blk0);

    /* aad || pad16 */
    static const uint8_t zeros[16] = {0};
    if (aadlen) poly1305_update(&pctx, aad, aadlen);
    if (aadlen & 15) poly1305_update(&pctx, zeros, 16 - (aadlen & 15));
    if (ctlen) poly1305_update(&pctx, ct, ctlen);
    if (ctlen & 15) poly1305_update(&pctx, zeros, 16 - (ctlen & 15));
    uint8_t lb[16];
    store64le(lb, (uint64_t)aadlen);
    store64le(lb + 8, (uint64_t)ctlen);
    poly1305_update(&pctx, lb, 16);
    uint8_t mac[16];
    poly1305_finish(&pctx, mac);

    size_t tlen = taglen ? taglen : 16;
    if (tlen > 16) tlen = 16;
    uint8_t diff = 0;
    for (size_t i = 0; i < tlen; i++) diff |= (uint8_t)(mac[i] ^ tag[i]);
    if (diff != 0) return -1;

    /* decrypt with counter starting at 1 */
    uint32_t ctr = 1;
    size_t off = 0;
    while (off < ctlen) {
        uint8_t ks[64];
        chacha20_block(ks, sk, ctr++, n12);
        size_t take = ctlen - off;
        if (take > 64) take = 64;
        for (size_t i = 0; i < take; i++) pt[off + i] = (uint8_t)(ct[off + i] ^ ks[i]);
        off += take;
    }
    return 0;
}
