//
//  xr_aesgcm.h — AES-256-GCM decrypt (portable C, no deps).
//

#ifndef XR_AESGCM_H
#define XR_AESGCM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* key = 32 bytes; iv = 12 bytes; tag separated. Returns 0 on success (tag verified), -1 on auth failure. */
int xr_aes256gcm_decrypt(const uint8_t key[32],
                         const uint8_t *iv, size_t ivlen,
                         const uint8_t *aad, size_t aadlen,
                         const uint8_t *ct, size_t ctlen,
                         const uint8_t *tag, size_t taglen,
                         uint8_t *pt);

#ifdef __cplusplus
}
#endif

#endif
