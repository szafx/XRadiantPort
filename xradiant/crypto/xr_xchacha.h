//
//  xr_xchacha.h — XChaCha20-Poly1305 decrypt (portable C).
//

#ifndef XR_XCHACHA_H
#define XR_XCHACHA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* nonce = 24 bytes; tag (16) separated. Returns 0 on success, -1 on auth failure. */
int xr_xchacha20poly1305_decrypt(const uint8_t key[32], const uint8_t nonce[24],
                                 const uint8_t *aad, size_t aadlen,
                                 const uint8_t *ct, size_t ctlen,
                                 const uint8_t *tag, size_t taglen,
                                 uint8_t *pt);

#ifdef __cplusplus
}
#endif

#endif
