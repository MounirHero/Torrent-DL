/* ppdl - servizio di download in background di PS Play: agganci minimi del motore.
 * Il motore (src/ppcore/pp_dl_engine.c) viene dall'app; qui solo cio' che nell'app fornivano
 * glue e shim. Scelte del servizio: solo link diretti (le pagine di hosting le risolve l'app),
 * nessuna estrazione automatica, nessun suono. */
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "pp_autoextract.h"
#include "net/pp_http.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void arc4random_buf(void *, size_t);

/* ---- mbedTLS: entropia e socket (come nell'app) */
void mbedtls_entropy_init(mbedtls_entropy_context *c) { if (c) memset(c, 0, sizeof(*c)); }
void mbedtls_entropy_free(mbedtls_entropy_context *c) { if (c) memset(c, 0, sizeof(*c)); }
int mbedtls_entropy_func(void *d, unsigned char *out, size_t n) { (void)d; arc4random_buf(out, n); return 0; }
void mbedtls_net_init(mbedtls_net_context *c) { c->fd = -1; }
void mbedtls_net_free(mbedtls_net_context *c) { if (c->fd >= 0) close(c->fd); c->fd = -1; }
int mbedtls_net_send(void *ctx, const unsigned char *buf, size_t len)
{
    const int fd = ((mbedtls_net_context *)ctx)->fd;
    if (fd < 0) return MBEDTLS_ERR_NET_INVALID_CONTEXT;
    const ssize_t r = write(fd, buf, len);
    if (r >= 0) return (int)r;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (errno == EPIPE || errno == ECONNRESET) return MBEDTLS_ERR_NET_CONN_RESET;
    return MBEDTLS_ERR_NET_SEND_FAILED;
}
int mbedtls_net_recv(void *ctx, unsigned char *buf, size_t len)
{
    const int fd = ((mbedtls_net_context *)ctx)->fd;
    if (fd < 0) return MBEDTLS_ERR_NET_INVALID_CONTEXT;
    const ssize_t r = read(fd, buf, len);
    if (r >= 0) return (int)r;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    if (errno == EPIPE || errno == ECONNRESET) return MBEDTLS_ERR_NET_CONN_RESET;
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

/* ---- agganci dell'app: versioni del servizio */
int pp_settings_unzip_mode(void) { return 2; } /* 2 = non estrarre */
int pp_settings_chd_mode(void) { return 1; }   /* 1 = non convertire */
void pp_autoextract_set_keep(int keep) { (void)keep; }
pp_ax_result pp_autoextract_process(const char *src, const char *dest) { (void)src; (void)dest; return PP_AX_ERR_TOOL; }
void play_done_sound(void) {}
void pp_crumb(const char *s) { (void)s; }
int pp_cfproxy_headers_for(const char *host, char *out, size_t cap) { (void)host; if (out && cap) out[0] = 0; return 0; }
int pp_mkdir_p(const char *path)
{
    if (!path || !*path) return -1;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; ++p)
        if (*p == '/') { *p = 0; mkdir(buf, 0777); *p = '/'; }
    return (mkdir(buf, 0777) == 0 || errno == EEXIST) ? 0 : -1;
}
/* il risolutore delle pagine di hosting non si usa: l'app passa link diretti */
int pp_http_request(const char *method, const char *url, const char *extra_headers, const char *body,
                    pp_http_response *resp, char *err, size_t errsz)
{
    (void)method; (void)url; (void)extra_headers; (void)body;
    if (resp) memset(resp, 0, sizeof(*resp));
    if (err && errsz) snprintf(err, errsz, "risoluzione delle pagine non disponibile nel servizio");
    return -1;
}
void pp_http_response_free(pp_http_response *resp) { if (resp) { free(resp->body); free(resp->headers); resp->body = resp->headers = NULL; } }

/* ---- log del servizio */
#ifndef PPDL_LOG
#define PPDL_LOG "/data/ps_play/logs/ppdl.log"
#endif
static void ppdl_vlog(const char *page, const char *fn, char level, const char *fmt, va_list ap)
{
    FILE *f = fopen(PPDL_LOG, "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    fprintf(f, "%02d:%02d:%02d %c [%s] %s: ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, level, page ? page : "-", fn ? fn : "-");
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    fclose(f);
}
void pp_log_write(const char *page, const char *fn, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); ppdl_vlog(page, fn, 'I', fmt, ap); va_end(ap);
}
void pp_log_level(const char *page, const char *fn, char level, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); ppdl_vlog(page, fn, level, fmt, ap); va_end(ap);
}
void ppdl_log(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); ppdl_vlog("ppdl", "main", 'I', fmt, ap); va_end(ap);
}

/* v8.02: il motore download chiama il cookie-replay dell'app (v7.79). Nel servizio non c'e'
 * il browser da leggere: questi stub dicono "scanner non attivo" e il motore passa oltre. */
#include <stddef.h>
int pp_bck_running(void) { return 0; }
int pp_bck_resolve_url(const char *url, char *out, size_t cap)
{
    (void)url;
    if (out && cap) out[0] = 0;
    return -1;
}

/* v8.07: zstd compilato con il tracciamento attivo chiede questi due agganci, che altrove
 * (nell'app) sono forniti dal resto del collegamento: qui bastano due funzioni vuote. */
void ZSTD_trace_decompress_begin(void *ctx);
void ZSTD_trace_decompress_end(void *ctx, const void *trace);
void ZSTD_trace_decompress_begin(void *ctx) { (void)ctx; }
void ZSTD_trace_decompress_end(void *ctx, const void *trace) { (void)ctx; (void)trace; }
