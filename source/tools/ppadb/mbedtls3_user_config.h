/* PS Play Android Link (ppadb payload): Mbed TLS 3.6 options on top of the default config.
 * TLS 1.3 and keying-material export are on by default in 3.6.6 (both needed by ADB wireless pairing). */
#define MBEDTLS_NO_PLATFORM_ENTROPY   /* the console's arc4random_buf() instead */
#define MBEDTLS_ENTROPY_HARDWARE_ALT  /* -> mbedtls_hardware_poll() in ppadb_entropy.c */
#undef MBEDTLS_NET_C                  /* ppadb has its own sockets */
#undef MBEDTLS_TIMING_C
