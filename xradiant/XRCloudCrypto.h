//
//  XRCloudCrypto.h — XRadiant cloud protocol crypto helpers (X-Wing encaps + base64).
//

#ifndef XRCLOUDCRYPTO_H
#define XRCLOUDCRYPTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* X-Wing encapsulation against a 1216-byte server KEM public key.
   ct = mlkem_ct(1088) || x25519_eph_pk(32); ss = SHA3-256(ss_mlkem||ss_x||ct_x||pk_x||label). */
int xr_cloud_xwing_encaps(const uint8_t pk[1216], uint8_t ct[1120], uint8_t ss[32]);

/* Standard base64 with padding. Returned buffers are malloc'ed (caller frees). */
char *xr_cloud_b64_encode(const uint8_t *in, size_t len);
uint8_t *xr_cloud_b64_decode(const char *s, size_t *outlen);

/* SHA3-256 (used by X-Wing combiner). */
void xr_cloud_sha3_256(const uint8_t *data, size_t len, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif
