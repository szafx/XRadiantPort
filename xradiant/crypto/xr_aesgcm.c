//
//  xr_aesgcm.c — AES-256 block cipher + GCM authenticated decryption (portable C).
//

#include "xr_aesgcm.h"
#include <string.h>

/* ---------------- AES tables ---------------- */

static const uint8_t AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t AES_RCON[11] = { 0x00,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36 };

static inline uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

typedef struct {
    uint8_t rk[15][16]; /* round keys, 14 rounds for AES-256 */
} aes256_ctx;

static void aes256_setkey(aes256_ctx *c, const uint8_t key[32]) {
    uint8_t w[60][4];
    for (int i = 0; i < 8; i++) memcpy(w[i], key + 4 * i, 4);
    for (int i = 8; i < 60; i++) {
        uint8_t t[4];
        memcpy(t, w[i - 1], 4);
        if (i % 8 == 0) {
            uint8_t tmp = t[0];
            t[0] = AES_SBOX[t[1]] ^ AES_RCON[i / 8];
            t[1] = AES_SBOX[t[2]];
            t[2] = AES_SBOX[t[3]];
            t[3] = AES_SBOX[tmp];
        } else if (i % 8 == 4) {
            for (int j = 0; j < 4; j++) t[j] = AES_SBOX[t[j]];
        }
        for (int j = 0; j < 4; j++) w[i][j] = (uint8_t)(w[i - 8][j] ^ t[j]);
    }
    for (int r = 0; r < 15; r++)
        for (int col = 0; col < 4; col++)
            memcpy(c->rk[r] + col * 4, w[r * 4 + col], 4);
}

static void aes256_encrypt_block(const aes256_ctx *c, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ c->rk[0][i];
    for (int r = 1; r <= 14; r++) {
        /* SubBytes */
        for (int i = 0; i < 16; i++) s[i] = AES_SBOX[s[i]];
        /* ShiftRows: state[r + 4c] = old[r + 4*((c+r)%4)] */
        uint8_t t[16];
        for (int row = 0; row < 4; row++)
            for (int col = 0; col < 4; col++)
                t[row + 4 * col] = s[row + 4 * ((col + row) & 3)];
        memcpy(s, t, 16);
        /* MixColumns (except final round) */
        if (r != 14) {
            for (int col = 0; col < 4; col++) {
                uint8_t *p = s + 4 * col;
                uint8_t a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
                uint8_t tt = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                p[0] = (uint8_t)(a0 ^ tt ^ xtime((uint8_t)(a0 ^ a1)));
                p[1] = (uint8_t)(a1 ^ tt ^ xtime((uint8_t)(a1 ^ a2)));
                p[2] = (uint8_t)(a2 ^ tt ^ xtime((uint8_t)(a2 ^ a3)));
                p[3] = (uint8_t)(a3 ^ tt ^ xtime((uint8_t)(a3 ^ a0)));
            }
        }
        for (int i = 0; i < 16; i++) s[i] ^= c->rk[r][i];
    }
    memcpy(out, s, 16);
}

/* ---------------- GCM ---------------- */

static void gf128_mul(const uint8_t x[16], const uint8_t h[16], uint8_t out[16]) {
    uint8_t z[16];
    uint8_t v[16];
    memset(z, 0, 16);
    memcpy(v, h, 16);
    for (int i = 0; i < 128; i++) {
        if (x[i >> 3] & (0x80 >> (i & 7))) {
            for (int j = 0; j < 16; j++) z[j] ^= v[j];
        }
        int lsb = v[15] & 1;
        for (int j = 15; j >= 1; j--) v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xe1;
    }
    memcpy(out, z, 16);
}

static void ghash_update(uint8_t s[16], const uint8_t *data, size_t len, const uint8_t h[16]) {
    size_t off = 0;
    while (off < len) {
        uint8_t blk[16];
        memset(blk, 0, 16);
        size_t take = len - off;
        if (take > 16) take = 16;
        memcpy(blk, data + off, take);
        for (int i = 0; i < 16; i++) s[i] ^= blk[i];
        gf128_mul(s, h, s);
        off += take;
    }
}

int xr_aes256gcm_decrypt(const uint8_t key[32],
                         const uint8_t *iv, size_t ivlen,
                         const uint8_t *aad, size_t aadlen,
                         const uint8_t *ct, size_t ctlen,
                         const uint8_t *tag, size_t taglen,
                         uint8_t *pt) {
    if (!key || !ct || !pt) return -1;
    aes256_ctx c;
    aes256_setkey(&c, key);

    uint8_t h[16];
    uint8_t zero[16];
    memset(zero, 0, 16);
    aes256_encrypt_block(&c, zero, h);

    /* J0 */
    uint8_t j0[16];
    memset(j0, 0, 16);
    if (ivlen == 12) {
        memcpy(j0, iv, 12);
        j0[15] = 1;
    } else {
        /* general case (not expected for XR): GHASH of IV */
        ghash_update(j0, iv, ivlen, h);
        uint8_t lb[16];
        memset(lb, 0, 16);
        uint64_t bits = (uint64_t)ivlen * 8;
        for (int i = 0; i < 8; i++) lb[8 + i] = (uint8_t)(bits >> (56 - i * 8));
        for (int i = 0; i < 16; i++) j0[i] ^= lb[i];
        gf128_mul(j0, h, j0);
    }

    /* GHASH over AAD || CT || lengths */
    uint8_t s[16];
    memset(s, 0, 16);
    if (aadlen) ghash_update(s, aad, aadlen, h);
    if (ctlen) ghash_update(s, ct, ctlen, h);
    uint8_t lb[16];
    memset(lb, 0, 16);
    {
        uint64_t abits = (uint64_t)aadlen * 8;
        uint64_t cbits = (uint64_t)ctlen * 8;
        for (int i = 0; i < 8; i++) {
            lb[i] = (uint8_t)(abits >> (56 - i * 8));
            lb[8 + i] = (uint8_t)(cbits >> (56 - i * 8));
        }
    }
    for (int i = 0; i < 16; i++) s[i] ^= lb[i];
    gf128_mul(s, h, s);

    uint8_t ej0[16];
    aes256_encrypt_block(&c, j0, ej0);
    uint8_t want[16];
    for (int i = 0; i < 16; i++) want[i] = (uint8_t)(s[i] ^ ej0[i]);

    size_t tlen = taglen ? taglen : 16;
    if (tlen > 16) tlen = 16;
    uint8_t diff = 0;
    for (size_t i = 0; i < tlen; i++) diff |= (uint8_t)(want[i] ^ tag[i]);
    if (diff != 0) return -1;

    /* decrypt: counter starts at J0+1 (inc32) */
    uint8_t ctr[16];
    memcpy(ctr, j0, 16);
    size_t off = 0;
    while (off < ctlen) {
        /* inc32 */
        for (int i = 15; i >= 12; i--) {
            ctr[i] = (uint8_t)(ctr[i] + 1);
            if (ctr[i] != 0) break;
        }
        uint8_t ks[16];
        aes256_encrypt_block(&c, ctr, ks);
        size_t take = ctlen - off;
        if (take > 16) take = 16;
        for (size_t i = 0; i < take; i++) pt[off + i] = (uint8_t)(ct[off + i] ^ ks[i]);
        off += take;
    }
    return 0;
}
