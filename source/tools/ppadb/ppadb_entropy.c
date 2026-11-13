/* PS Play Android Link: the entropy source for Mbed TLS 3.6 (MBEDTLS_ENTROPY_HARDWARE_ALT) */
#include <stddef.h>
void arc4random_buf(void *, size_t);
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void)data;
    arc4random_buf(output, len);
    *olen = len;
    return 0;
}
