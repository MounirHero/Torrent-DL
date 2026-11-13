#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "mbedtls/config.h"
#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"

static mbedtls_entropy_context  g_ent;
static mbedtls_ctr_drbg_context g_drbg;
static mbedtls_ssl_config       g_conf;
static int g_tls_ready = 0;

/* v101.111: il DRBG e' UNO SOLO per tutto il processo e mbedTLS qui e'
 * compilato SENZA supporto threading. Connessioni TLS concorrenti (il
 * browser di sistema apre molte connessioni parallele sul proxy tunnel)
 * chiamavano mbedtls_ctr_drbg_random in contemporanea sullo stesso
 * contesto -> stato interno corrotto -> memory corruption -> KERNEL PANIC
 * appena WebKit caricava la pagina. Il callback RNG va serializzato;
 * copre sia l'handshake sia l'IV dei record CBC in ssl_write. */
static pthread_mutex_t g_rng_mtx = PTHREAD_MUTEX_INITIALIZER;
static int pp_rng_locked(void *ctx, unsigned char *buf, size_t len)
{
    (void)ctx;
    pthread_mutex_lock(&g_rng_mtx);
    int rc = mbedtls_ctr_drbg_random(&g_drbg, buf, len);
    pthread_mutex_unlock(&g_rng_mtx);
    return rc;
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
    (void)data;
    arc4random_buf(output, len);
    *olen = len;
    return 0;
}

static int pp_tls_init_once(void) {
    if (g_tls_ready) return 0;
    mbedtls_entropy_init(&g_ent);
    mbedtls_ctr_drbg_init(&g_drbg);
    if (mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_ent,
                              (const unsigned char *)"psplay-tls", 10) != 0)
        return -1;
    mbedtls_ssl_config_init(&g_conf);
    if (mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return -1;
    /* v101.98: verifica certificati se e' presente un CA bundle
     * (droppabile in /data/ps_play/certs/cacert.pem o usb0), altrimenti
     * VERIFY_NONE come prima (payload senza CA store di sistema). */
    static mbedtls_x509_crt g_ca;
    static int g_ca_tried = 0;
    if (!g_ca_tried) {
        g_ca_tried = 1;
        mbedtls_x509_crt_init(&g_ca);
        static const char *ca_paths[] = {
            "/data/ps_play/certs/cacert.pem",
            "/data/ps_play/cacert.pem",
            "/mnt/usb0/cacert.pem",
            NULL
        };
        for (int i = 0; ca_paths[i]; i++) {
            /* v101.99: niente mbedtls_x509_crt_parse_file — la libmbedtls
             * dell'SDK e' compilata senza FS_IO (simbolo assente al link).
             * Leggiamo il PEM noi e parsiamo da memoria. */
            FILE *f = fopen(ca_paths[i], "rb");
            if (!f) continue;
            fseek(f, 0, SEEK_END);
            long fsz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (fsz > 0 && fsz <= 512 * 1024) {
                unsigned char *pem = (unsigned char *)malloc((size_t)fsz + 1);
                if (pem) {
                    if (fread(pem, 1, (size_t)fsz, f) == (size_t)fsz) {
                        pem[fsz] = 0;
                        if (mbedtls_x509_crt_parse(&g_ca, pem, (size_t)fsz + 1) == 0) {
                            mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
                            mbedtls_ssl_conf_ca_chain(&g_conf, &g_ca, NULL);
                            free(pem);
                            fclose(f);
                            break;
                        }
                    }
                    free(pem);
                }
            }
            fclose(f);
        }
        if (g_ca.version == 0 && g_ca.next == NULL && g_ca.raw.p == NULL)
            mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_NONE);
    }
    mbedtls_ssl_conf_rng(&g_conf, pp_rng_locked, NULL); /* v101.111: lock */
    g_tls_ready = 1;
    return 0;
}

static int pp_tls_send_cb(void *ctx, const unsigned char *buf, size_t len) {
    int fd = *(int *)ctx;
    ssize_t n = send(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return (int)n;
}
static int pp_tls_recv_cb(void *ctx, unsigned char *buf, size_t len) {
    int fd = *(int *)ctx;
    ssize_t n = recv(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_READ;
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    if (n == 0) return MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    return (int)n;
}

/* Ultimo codice errore mbedtls (per diagnostica) */
static int g_tls_last_err = 0;
int pp_tls_last_error(void) { return g_tls_last_err; }

/* NB: fdp DEVE puntare a storage stabile che sopravvive a tutta la
 * connessione (es. variabile del caller), non a un parametro di questa
 * funzione: le callback bio lo dereferenzano anche dopo il return. */
int pp_tls_handshake(int *fdp, mbedtls_ssl_context *ssl, const char *host) {
    if (pp_tls_init_once() != 0) return -1;
    g_tls_last_err = 0;
    mbedtls_ssl_init(ssl);
    int rc = mbedtls_ssl_setup(ssl, &g_conf);
    if (rc != 0) { g_tls_last_err = rc; mbedtls_ssl_free(ssl); return -2; }
    /* timeout I/O per non restare appesi per sempre su socket bloccante */
    struct timeval tv; tv.tv_sec = 3; tv.tv_usec = 0;
    setsockopt(*fdp, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(*fdp, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    mbedtls_ssl_set_bio(ssl, fdp, pp_tls_send_cb, pp_tls_recv_cb, NULL);
    if (host && host[0]) mbedtls_ssl_set_hostname(ssl, host);
    /* Deadline complessiva: su socket bloccante con SO_RCVTIMEO ogni retry
     * WANT_READ puo' costare fino a 20 s; senza tetto il loop non finisce
     * mai e l'app resta congelata (schermo nero) invece di mostrare un
     * errore. 12 s totali bastano per handshake su reti lente. */
    int r;
    int want_retries = 0;
    for (;;) {
        r = mbedtls_ssl_handshake(ssl);
        if (r == 0) break;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (++want_retries > 6) {   /* ~6 timeout da 2 s / rete morta */
                g_tls_last_err = MBEDTLS_ERR_SSL_TIMEOUT;
                mbedtls_ssl_free(ssl);
                return -3;
            }
            continue;
        }
        g_tls_last_err = r;
        mbedtls_ssl_free(ssl);
        return -3;
    }
    return 0;
}

void pp_tls_end(mbedtls_ssl_context *ssl) {
    mbedtls_ssl_close_notify(ssl);
    mbedtls_ssl_free(ssl);
}

static mbedtls_ssl_context *g_active_ssl = NULL;
void pp_tls_set_active(mbedtls_ssl_context *s) { g_active_ssl = s; }

ssize_t pp_tls_send(int fd, const void *buf, size_t len, int flags) {
    (void)flags;
    if (!g_active_ssl) return send(fd, buf, len, 0);
    int r = mbedtls_ssl_write(g_active_ssl, (const unsigned char *)buf, len);
    if (r < 0) { errno = EIO; return -1; }
    return r;
}
ssize_t pp_tls_recv(int fd, void *buf, size_t len, int flags) {
    (void)flags;
    if (!g_active_ssl) return recv(fd, buf, len, 0);
    int r = mbedtls_ssl_read(g_active_ssl, (unsigned char *)buf, len);
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
    if (r < 0) { errno = EIO; return -1; }
    return r;
}
int pp_tls_active(void) { return g_active_ssl != NULL; }
