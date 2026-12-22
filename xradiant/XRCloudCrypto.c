//
//  XRCloudCrypto.c — XRadiant cloud protocol crypto helpers.
//

#include "XRCloudCrypto.h"
#include "fips202.h"
#include "mlkem768/api.h"
#include "randombytes.h"
#include <string.h>
#include <stdlib.h>

extern int curve25519_donna(unsigned char *mypublic, const unsigned char *secret, const unsigned char *basepoint);

int xr_cloud_xwing_encaps(const uint8_t pk[1216], uint8_t ct[1120], uint8_t ss[32]) {
    if (!pk || !ct || !ss) return -1;
    const uint8_t *pk_mlkem = pk;
    const uint8_t *pk_x = pk + 1184;
    uint8_t ml_ss[32];
    uint8_t ml_ct[1088];
    PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc(ml_ct, ml_ss, pk_mlkem);

    uint8_t sk_x[32];
    randombytes(sk_x, 32);
    uint8_t base[32];
    memset(base, 0, sizeof(base));
    base[0] = 9;
    uint8_t eph_pk[32];
    curve25519_donna(eph_pk, sk_x, base);
    uint8_t ss_x[32];
    curve25519_donna(ss_x, sk_x, pk_x);

    static const uint8_t label[6] = { 0x5c, 0x2e, 0x2f, 0x2f, 0x5e, 0x5c };
    uint8_t buf[134];
    memcpy(buf + 0, ml_ss, 32);
    memcpy(buf + 32, ss_x, 32);
    memcpy(buf + 64, eph_pk, 32);
    memcpy(buf + 96, pk_x, 32);
    memcpy(buf + 128, label, 6);
    sha3_256(ss, buf, sizeof(buf));

    memcpy(ct, ml_ct, 1088);
    memcpy(ct + 1088, eph_pk, 32);
    return 0;
}

void xr_cloud_sha3_256(const uint8_t *data, size_t len, uint8_t out[32]) {
    sha3_256(out, data, len);
}

/* ---------------- base64 ---------------- */

static const char b64c[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *xr_cloud_b64_encode(const uint8_t *in, size_t len) {
    size_t outlen = ((len + 2) / 3) * 4;
    char *out = (char *)malloc(outlen + 1);
    if (!out) return NULL;
    size_t i = 0, o = 0;
    while (i < len) {
        uint32_t a = in[i++];
        uint32_t b = (i < len) ? in[i++] : 0;
        uint32_t c = (i < len) ? in[i++] : 0;
        uint32_t t = (a << 16) | (b << 8) | c;
        out[o++] = b64c[(t >> 18) & 63];
        out[o++] = b64c[(t >> 12) & 63];
        out[o++] = b64c[(t >> 6) & 63];
        out[o++] = b64c[t & 63];
    }
    if (len % 3 == 1) { out[outlen - 2] = '='; out[outlen - 1] = '='; }
    else if (len % 3 == 2) { out[outlen - 1] = '='; }
    out[outlen] = 0;
    return out;
}

static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

uint8_t *xr_cloud_b64_decode(const char *s, size_t *outlen) {
    if (!s) { if (outlen) *outlen = 0; return (uint8_t *)calloc(1, 1); }
    size_t n = strlen(s);
    uint8_t *out = (uint8_t *)malloc(n / 4 * 3 + 4);
    if (!out) { if (outlen) *outlen = 0; return NULL; }
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c == '=') break;
        int v = b64v(c);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)((acc >> bits) & 0xff);
        }
    }
    if (outlen) *outlen = o;
    return out;
}
