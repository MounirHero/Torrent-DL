#pragma once
#include <cstddef>
typedef struct { unsigned char d[32]; } mbedtls_sha256_context;
inline void mbedtls_sha256_init(mbedtls_sha256_context *c) { for (auto &x : c->d) x = 0; }
inline int mbedtls_sha256_starts_ret(mbedtls_sha256_context *, int) { return 0; }
inline int mbedtls_sha256_update_ret(mbedtls_sha256_context *c, const unsigned char *p, size_t n) { for (size_t i = 0; i < n; ++i) c->d[i % 32] ^= p[i]; return 0; }
inline int mbedtls_sha256_finish_ret(mbedtls_sha256_context *c, unsigned char *o) { for (int i = 0; i < 32; ++i) o[i] = c->d[i]; return 0; }
inline void mbedtls_sha256_free(mbedtls_sha256_context *) {}
