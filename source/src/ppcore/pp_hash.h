/* pp_hash.h — PS Play v1.005: SHA-256 and SHA3-256 (pp_hash.c) */
#ifndef PP_HASH_H
#define PP_HASH_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct pp_sha256 { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; };
void pp_sha256_init(struct pp_sha256 *c);
void pp_sha256_update(struct pp_sha256 *c, const void *data, size_t len);
void pp_sha256_final(struct pp_sha256 *c, uint8_t out[32]);
struct pp_sha3 { uint64_t s[25]; size_t n; };
void pp_sha3_256_init(struct pp_sha3 *c);
void pp_sha3_256_update(struct pp_sha3 *c, const void *data, size_t len);
void pp_sha3_256_final(struct pp_sha3 *c, uint8_t out[32]);
#ifdef __cplusplus
}
#endif
#endif
