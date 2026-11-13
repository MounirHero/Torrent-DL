// PS Play Android Link: the few BoringSSL helpers SPAKE2 (spake25519.cc) and curve25519.cc need, so those two files are
// used UNMODIFIED (the exact algorithm Android's adbd uses for wireless pairing). SHA-512 = Mbed TLS 3.6, random = arc4random.
#include <openssl/bytestring.h>
#include <openssl/mem.h>
#include <openssl/rand.h>
#include <openssl/sha2.h>
#include <stdlib.h>
#include <string.h>
#include "fipsmodule/bn/internal.h"
#include "mbedtls/sha512.h"

extern "C" void arc4random_buf(void *, size_t);

extern "C" {
void *OPENSSL_malloc(size_t n) { return malloc(n ? n : 1); }
void OPENSSL_free(void *p) { free(p); }
void OPENSSL_cleanse(void *p, size_t n) { volatile unsigned char *v = static_cast<volatile unsigned char *>(p); while (n--) *v++ = 0; }
int CRYPTO_memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = static_cast<const unsigned char *>(a), *y = static_cast<const unsigned char *>(b);
    unsigned char r = 0;
    for (size_t i = 0; i < n; ++i) r |= x[i] ^ y[i];
    return r;
}
int RAND_bytes(uint8_t *buf, size_t len) { arc4random_buf(buf, len); return 1; }
int CBS_stow(const CBS *cbs, uint8_t **out_ptr, size_t *out_len)
{
    free(*out_ptr);
    *out_ptr = nullptr;
    *out_len = 0;
    if (cbs->len == 0) return 1;
    *out_ptr = static_cast<uint8_t *>(malloc(cbs->len));
    if (!*out_ptr) return 0;
    memcpy(*out_ptr, cbs->data, cbs->len);
    *out_len = cbs->len;
    return 1;
}
// SHA512_CTX (208 bytes) cannot hold an mbedtls_sha512_context (216): it holds a pointer to one (Init .. Final)
static mbedtls_sha512_context *sha_of(SHA512_CTX *c) { mbedtls_sha512_context *m; memcpy(&m, c->h, sizeof m); return m; }
int SHA512_Init(SHA512_CTX *c)
{
    memset(c, 0, sizeof *c);
    mbedtls_sha512_context *m = static_cast<mbedtls_sha512_context *>(malloc(sizeof *m));
    if (!m) return 0;
    mbedtls_sha512_init(m);
    mbedtls_sha512_starts(m, 0);
    memcpy(c->h, &m, sizeof m);
    c->md_len = SHA512_DIGEST_LENGTH;
    return 1;
}
int SHA512_Update(SHA512_CTX *c, const void *data, size_t len)
{
    mbedtls_sha512_context *m = sha_of(c);
    return m && mbedtls_sha512_update(m, static_cast<const unsigned char *>(data), len) == 0;
}
int SHA512_Final(uint8_t out[SHA512_DIGEST_LENGTH], SHA512_CTX *c)
{
    mbedtls_sha512_context *m = sha_of(c);
    if (!m) return 0;
    const int ok = mbedtls_sha512_finish(m, out) == 0;
    mbedtls_sha512_free(m);
    free(m);
    memset(c, 0, sizeof *c);
    return ok;
}
} // extern "C"

namespace bssl {
BN_ULONG bn_add_words(BN_ULONG *rp, const BN_ULONG *ap, const BN_ULONG *bp, size_t num)
{
    BN_ULONG carry = 0;
    for (size_t i = 0; i < num; ++i)
    {
        const unsigned __int128 t = static_cast<unsigned __int128>(ap[i]) + bp[i] + carry;
        rp[i] = static_cast<BN_ULONG>(t);
        carry = static_cast<BN_ULONG>(t >> 64);
    }
    return carry;
}
void bn_select_words(BN_ULONG *r, BN_ULONG mask, const BN_ULONG *a, const BN_ULONG *b, size_t num)
{
    for (size_t i = 0; i < num; ++i) r[i] = (mask & a[i]) | (~mask & b[i]);   // constant time
}
} // namespace bssl
