/* Minimal entropy shims for the bckscan payload - the full ppcore_shims.c clashes with the SDK libc. */
#include <string.h>
#include "mbedtls/entropy.h"
void arc4random_buf(void *, size_t);
void mbedtls_entropy_init(mbedtls_entropy_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }
void mbedtls_entropy_free(mbedtls_entropy_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }
int mbedtls_entropy_func(void *data, unsigned char *output, size_t len) { (void)data; arc4random_buf(output, len); return 0; }
