#ifdef __PROSPERO__
// Glue richiesto da libdht (definito dall'utente, vedi dht.h).
#include <mbedtls/sha1.h>

#include <cstdlib>
#include <cstring>
#include <sys/socket.h>

extern "C" int dht_sendto(int sockfd, const void *buf, int len, int flags,
                          const struct sockaddr *to, int tolen)
{
    return static_cast<int>(
        ::sendto(sockfd, buf, static_cast<size_t>(len), flags, to,
                 static_cast<socklen_t>(tolen)));
}

extern "C" int dht_blacklisted(const struct sockaddr *, int)
{
    return 0;
}

extern "C" void dht_hash(void *hash_return, int hash_size, const void *v1, int len1,
                         const void *v2, int len2, const void *v3, int len3)
{
    unsigned char full[20];
    mbedtls_sha1_context ctx;
    mbedtls_sha1_init(&ctx);
    mbedtls_sha1_starts(&ctx);
    if (len1 > 0)
        mbedtls_sha1_update(&ctx, static_cast<const unsigned char *>(v1),
                            static_cast<size_t>(len1));
    if (len2 > 0)
        mbedtls_sha1_update(&ctx, static_cast<const unsigned char *>(v2),
                            static_cast<size_t>(len2));
    if (len3 > 0)
        mbedtls_sha1_update(&ctx, static_cast<const unsigned char *>(v3),
                            static_cast<size_t>(len3));
    mbedtls_sha1_finish(&ctx, full);
    mbedtls_sha1_free(&ctx);
    std::memcpy(hash_return, full, static_cast<size_t>(hash_size > 20 ? 20 : hash_size));
}

extern "C" int dht_random_bytes(void *buf, size_t size)
{
    auto *p = static_cast<unsigned char *>(buf);
    for (size_t i = 0; i < size; ++i)
        p[i] = static_cast<unsigned char>(std::rand() & 0xff);
    return static_cast<int>(size);
}

#endif
