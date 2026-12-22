//
//  xr_sha256.h — tiny SHA-256 / HMAC-SHA256 / HKDF-SHA256 (portable C).
//

#ifndef XR_SHA256_H
#define XR_SHA256_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    size_t buflen;
} xr_sha256_ctx;

void xr_sha256_init(xr_sha256_ctx *c);
void xr_sha256_update(xr_sha256_ctx *c, const void *data, size_t len);
void xr_sha256_final(xr_sha256_ctx *c, uint8_t out[32]);
void xr_sha256(const void *data, size_t len, uint8_t out[32]);

void xr_hmac_sha256(const uint8_t *key, size_t keylen,
                    const uint8_t *msg, size_t msglen, uint8_t out[32]);

/* HKDF-SHA256, single 32-byte block: okm = HMAC(prk, info || 0x01) */
void xr_hkdf_sha256_32(const uint8_t *ikm, size_t ikmlen,
                       const uint8_t *salt, size_t saltlen,
                       const uint8_t *info, size_t infolen, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif
