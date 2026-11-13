#define _POSIX_C_SOURCE 200112L   /* getaddrinfo/struct addrinfo su toolchain strict */
#define _DEFAULT_SOURCE             /* estensioni BSD su glibc */
/*
 * pp_resolver.c — Resolver on-demand per PSPlay (click download -> link diretto)
 *
 * Flusso YetiShare/xfilesharing VALIDATO su filekeeper.net (384 link verificati):
 *   GET  /{code}                       -> cookie sessione + controllo captcha
 *   POST /{code} op=download2          -> 302 Location: https://tunnelN.dlproxy.uk/...
 * Il token dlproxy scade col TEMPO: il download deve partire SUBITO dopo la resolve.
 *
 * TLS: mbedTLS su PS5 (default). Per test su PC Linux: -DPP_USE_OPENSSL
 *
 * Uso (da un thread dedicato dell'ELF, NON sul thread UI):
 *   char direct[2048], err[256];
 *   pp_res_t r = pp_resolve(url, direct, sizeof direct, err, sizeof err);
 *   r == PP_RES_OK            -> passa 'direct' al download manager SUBITO
 *   r == PP_RES_CAPTCHA       -> mostra flusso guidato (browser utente)
 *   r == PP_RES_NEEDSBROWSER  -> host non YetiShare: flusso guidato
 *   r == PP_RES_ERROR         -> err contiene il dettaglio
 */
#include <stdio.h>
#include <string.h>
#include <pthread.h>
/* v7.13: nascosta da _POSIX_C_SOURCE su FreeBSD; senza prototipo il puntatore si troncava */
char *strcasestr(const char *, const char *);
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>

#ifdef PP_USE_OPENSSL
#include <openssl/ssl.h>
#include <openssl/err.h>
#else
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "net/pp_http.h"
#endif

typedef enum { PP_RES_OK = 0, PP_RES_CAPTCHA, PP_RES_NEEDSBROWSER, PP_RES_ERROR,
               PP_RES_DEAD } pp_res_t;   /* DEAD = mirror eliminato (404): salta al prossimo */

#define PP_HBUF   8192
#define PP_BBUF   262144
#define PP_IO_TO  4  /* v101.49: no freeze */   /* secondi per operazione socket */

/* ------------------------------------------------------------------ TLS */
typedef struct {
    int fd;
    bool tls;
#ifdef PP_USE_OPENSSL
    SSL *ssl;
    SSL_CTX *ctx;
#else
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
#endif
} pp_tls;

static int tls_global_done = 0;
#ifndef PP_USE_OPENSSL
static mbedtls_entropy_context s_entropy;
static mbedtls_ctr_drbg_context s_drbg;
static mbedtls_ssl_config s_conf;
#endif

#ifndef PP_USE_OPENSSL
/* v7.24: DRBG condiviso da tutte le sessioni -> serializzato (come pp_tls.c v101.111) */
static pthread_mutex_t s_rng_mtx = PTHREAD_MUTEX_INITIALIZER;
static int rng_locked(void *ctx, unsigned char *buf, size_t len)
{
    (void)ctx;
    pthread_mutex_lock(&s_rng_mtx);
    int rc = mbedtls_ctr_drbg_random(&s_drbg, buf, len);
    pthread_mutex_unlock(&s_rng_mtx);
    return rc;
}
#endif
static pthread_mutex_t s_init_mtx = PTHREAD_MUTEX_INITIALIZER;
static int tls_init_once_locked(void);
static int tls_init_once(void) {
    pthread_mutex_lock(&s_init_mtx); /* v7.24: init una volta sola anche da thread diversi */
    int rc = tls_init_once_locked();
    pthread_mutex_unlock(&s_init_mtx);
    return rc;
}
static int tls_init_once_locked(void) {
    if (tls_global_done) return 0;
#ifdef PP_USE_OPENSSL
    SSL_library_init();
    SSL_load_error_strings();
    OpenSSL_add_ssl_algorithms();
#else
    mbedtls_entropy_init(&s_entropy);
    mbedtls_ctr_drbg_init(&s_drbg);
    if (mbedtls_ctr_drbg_seed(&s_drbg, mbedtls_entropy_func, &s_entropy,
                              (const unsigned char *)"psplay", 6) != 0) return -1;
    mbedtls_ssl_config_init(&s_conf);
    if (mbedtls_ssl_config_defaults(&s_conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) return -1;
    mbedtls_ssl_conf_authmode(&s_conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&s_conf, rng_locked, NULL);
#endif
    tls_global_done = 1;
    return 0;
}

/* proxy CONNECT solo nel build di test (sandbox); su PS5 nessun proxy */
#ifdef PP_TEST
static int proxy_tunnel(int fd, const char *target_host) {
    char buf[512];
    int n = snprintf(buf, sizeof buf,
        "CONNECT %s:443 HTTP/1.1\r\nHost: %s:443\r\nProxy-Connection: keep-alive\r\n\r\n",
        target_host, target_host);
    if (send(fd, buf, (size_t)n, 0) != n) return -1;
    char resp[256]; size_t got = 0;
    while (got < sizeof resp - 1) {
        int r = recv(fd, resp + got, sizeof resp - 1 - got, 0);
        if (r <= 0) return -1;
        got += (size_t)r; resp[got] = 0;
        if (strstr(resp, "\r\n\r\n")) break;
    }
    return strstr(resp, " 200") ? 0 : -1;
}
#endif

static int tls_connect(pp_tls *t, const char *host) {
    memset(t, 0, sizeof *t);
    const char *target = host;
    char proxy[256] = "";
#ifdef PP_TEST
    const char *pe = getenv("https_proxy") ? getenv("https_proxy") : getenv("http_proxy");
    if (pe && strncmp(pe, "http://", 7) == 0) {
        snprintf(proxy, sizeof proxy, "%s", pe + 7);
        char *sl2 = strchr(proxy, '/'); if (sl2) *sl2 = 0;
        char *at = strchr(proxy, '@');
        if (at) { memmove(proxy, at + 1, strlen(at)); } /* ignora credenziali */
    }
#endif
    char port[8] = "443";
    if (proxy[0]) { char *colon = strchr(proxy, ':'); if (colon) { snprintf(port, sizeof port, "%s", colon + 1); *colon = 0; } target = proxy; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(target, port, &hints, &res) != 0 || !res) return -1;
    int fd = -1;
    for (struct addrinfo *p = res; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = { PP_IO_TO, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        /* v101.101: connect non bloccante con timeout PP_IO_TO — un host
           irraggiungibile non puo' piu' congelare il thread (~75s di retry SYN) */
        int fl = fcntl(fd, F_GETFL, 0);
        if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int cr = connect(fd, p->ai_addr, p->ai_addrlen);
        if (cr != 0 && errno == EINPROGRESS) {
            struct pollfd pfd = { fd, POLLOUT, 0 };
            if (poll(&pfd, 1, PP_IO_TO * 1000) > 0) {
                int soerr = 0; socklen_t sl = sizeof soerr;
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr == 0) cr = 0;
            }
        }
        if (fl >= 0) fcntl(fd, F_SETFL, fl);
        if (cr == 0) break;
        close(fd); fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;
#ifdef PP_TEST
    if (proxy[0] && proxy_tunnel(fd, host) != 0) { close(fd); return -1; }
#endif
    t->fd = fd; t->tls = true;
    if (tls_init_once() != 0) { close(fd); return -1; }
#ifdef PP_USE_OPENSSL
    t->ctx = SSL_CTX_new(TLS_client_method());
    if (!t->ctx) { close(fd); return -1; }
    t->ssl = SSL_new(t->ctx);
    if (!t->ssl) { SSL_CTX_free(t->ctx); close(fd); return -1; }
    SSL_set_fd(t->ssl, fd);
    SSL_set_tlsext_host_name(t->ssl, host);
    if (SSL_connect(t->ssl) != 1) {
#ifdef PP_TEST
        fprintf(stderr, "tls: %s\n", ERR_error_string(ERR_get_error(), NULL));
#endif
        SSL_free(t->ssl); SSL_CTX_free(t->ctx); close(fd); return -1;
    }
#else
    mbedtls_net_init(&t->net);
    t->net.fd = fd;
    mbedtls_ssl_init(&t->ssl);
    if (mbedtls_ssl_setup(&t->ssl, &s_conf) != 0 ||
        mbedtls_ssl_set_hostname(&t->ssl, host) != 0) goto fail;
    mbedtls_ssl_set_bio(&t->ssl, &t->net, mbedtls_net_send, mbedtls_net_recv, NULL);
    int r;
    /* v101.101: deadline handshake — con SO_RCVTIMEO attivo recv scade con EAGAIN,
       che mbedtls mappa in WANT_READ: senza tetto il loop non terminerebbe mai */
    time_t hs_deadline = time(NULL) + 15;
    while ((r = mbedtls_ssl_handshake(&t->ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) goto fail;
        if (time(NULL) >= hs_deadline) goto fail;
    }
    return 0;
fail:
    mbedtls_ssl_free(&t->ssl); mbedtls_net_free(&t->net); return -1;
#endif
    return 0;
}

static int tls_write(pp_tls *t, const char *buf, size_t len) {
#ifdef PP_USE_OPENSSL
    int n = SSL_write(t->ssl, buf, (int)len);
    return n > 0 ? 0 : -1;
#else
    size_t o = 0;
    while (o < len) {
        int n = mbedtls_ssl_write(&t->ssl, (const unsigned char *)buf + o, len - o);
        if (n <= 0) return -1;
        o += (size_t)n;
    }
    return 0;
#endif
}

static int tls_read(pp_tls *t, char *buf, size_t cap) {
#ifdef PP_USE_OPENSSL
    int n = SSL_read(t->ssl, buf, (int)cap);
    return n > 0 ? n : -1;
#else
    int n = mbedtls_ssl_read(&t->ssl, (unsigned char *)buf, cap);
    return n > 0 ? n : -1;
#endif
}

static void tls_close(pp_tls *t) {
#ifdef PP_USE_OPENSSL
    if (t->ssl) { SSL_shutdown(t->ssl); SSL_free(t->ssl); }
    if (t->ctx) SSL_CTX_free(t->ctx);
    if (t->fd >= 0) close(t->fd);
#else
    if (t->tls) mbedtls_ssl_close_notify(&t->ssl);
    mbedtls_ssl_free(&t->ssl);
    mbedtls_net_free(&t->net);
#endif
}

/* ---------------------------------------------------------- HTTP minimale */
typedef struct {
    int status;
    char headers[PP_HBUF];
    char *body;     /* malloc, o NULL */
    size_t body_len;
} pp_resp;

static int ci_starts(const char *s, const char *prefix) { /* case-insensitive prefix */
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return 0;
        s++; prefix++;
    }
    return 1;
}

/* cerca header "name:" (case-insensitive) in header block; copia valore in out */
static int hdr_get(const char *headers, const char *name, char *out, size_t cap) {
    size_t nl = strlen(name);
    const char *p = headers;
    while (p && *p) {
        const char *line_end = strstr(p, "\r\n");
        size_t ll = line_end ? (size_t)(line_end - p) : strlen(p);
        if (ll > nl + 1 && ci_starts(p, name) && p[nl] == ':') {
            const char *v = p + nl + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t vl = ll - (size_t)(v - p);
            if (vl >= cap) vl = cap - 1;
            memcpy(out, v, vl); out[vl] = 0;
            return 1;
        }
        if (!line_end) break;
        p = line_end + 2;
    }
    return 0;
}

static int http_req_once(const char *method, const char *host, const char *path,
                         const char *post_body, const char *extra_headers,
                         pp_resp *resp);
static void resp_free(pp_resp *r);
static void collect_cookies(const char *headers, char *out, size_t cap);

static void split_url(const char *url, char *host, size_t hcap, char *path, size_t pcap) {
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    const char *sl = strchr(p, '/');
    size_t hl = sl ? (size_t)(sl - p) : strlen(p);
    if (hl >= hcap) hl = hcap - 1;
    memcpy(host, p, hl); host[hl] = 0;
    snprintf(path, pcap, "%s", sl ? sl : "/");
}

/* cookies_out: cookie raccolti in TUTTI i salti (inclusi i 302 intermedi) */
static int http_req2(const char *method, const char *host, const char *path,
                     const char *post_body, const char *extra_headers,
                     pp_resp *resp, char *cookies_out, size_t cocap) {
    if (cookies_out && cocap) cookies_out[0] = 0;
    char h[256], pth[1024];
    snprintf(h, sizeof h, "%s", host);
    snprintf(pth, sizeof pth, "%s", path);
    int follow = (strcmp(method, "GET") == 0); /* i POST restano al chiamante */
    char cookies[1024] = "";
    char ehb[1600];
    const char *eh_use = extra_headers;
    for (int redir = 0; ; redir++) { /* SEMPRE almeno un tentativo */
        int rc = http_req_once(method, h, pth, post_body, eh_use, resp);
        if (rc != 0) return rc;
        /* merge cookie di questa risposta nella collezione complessiva */
        char step[1024];
        collect_cookies(resp->headers, step, sizeof step);
        if (step[0]) {
            if (cookies[0]) {
                if (strlen(cookies) + strlen(step) + 2 < sizeof cookies) {
                    strcat(cookies, "; ");
                    strcat(cookies, step);
                }
            } else snprintf(cookies, sizeof cookies, "%s", step);
            if (cookies_out && cocap) snprintf(cookies_out, cocap, "%s", cookies);
            snprintf(ehb, sizeof ehb, "%sCookie: %s\r\n",
                     extra_headers ? extra_headers : "", cookies);
            eh_use = ehb;
        }
        if (!follow || resp->status < 300 || resp->status >= 400 || redir >= 3) return 0;
        char loc[2048];
        if (!hdr_get(resp->headers, "Location", loc, sizeof loc) || !loc[0]) return 0;
        char nh[256], np[1024];
        if (strstr(loc, "://")) split_url(loc, nh, sizeof nh, np, sizeof np);
        else { snprintf(nh, sizeof nh, "%s", h); snprintf(np, sizeof np, "%s", loc[0] == '/' ? loc : "/"); }
        resp_free(resp);
        snprintf(h, sizeof h, "%s", nh);
        snprintf(pth, sizeof pth, "%s", np);
    }
    return 0;
}

static int http_req(const char *method, const char *host, const char *path,
                    const char *post_body, const char *extra_headers,
                    pp_resp *resp) {
    return http_req2(method, host, path, post_body, extra_headers, resp, NULL, 0);
}

static int http_req_once(const char *method, const char *host, const char *path,
                    const char *post_body, const char *extra_headers,
                    pp_resp *resp) {
    memset(resp, 0, sizeof *resp);
    resp->status = -1;
    pp_tls t;
    if (tls_connect(&t, host) != 0) return -1;

    char req[PP_HBUF + 2048];
    int rl;
    if (post_body) {
        rl = snprintf(req, sizeof req,
            "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/126.0\r\n"
            "Accept: text/html,application/xhtml+xml,*/*;q=0.8\r\nAccept-Language: en-US,en;q=0.9\r\n"
            "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %zu\r\n"
            "%sConnection: close\r\n\r\n%s",
            method, path, host, strlen(post_body), extra_headers ? extra_headers : "", post_body);
    } else {
        rl = snprintf(req, sizeof req,
            "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/126.0\r\n"
            "Accept: text/html,application/xhtml+xml,*/*;q=0.8\r\nAccept-Language: en-US,en;q=0.9\r\n"
            "%sConnection: close\r\n\r\n",
            method, path, host, extra_headers ? extra_headers : "");
    }
    if (rl <= 0 || (size_t)rl >= sizeof req) { tls_close(&t); return -1; }
#ifdef PP_TEST
    if (post_body) fprintf(stderr, "=== RAW REQUEST ===\n%s\n=== FINE ===\n", req);
#endif
    if (tls_write(&t, req, (size_t)rl) != 0) {
#ifdef PP_TEST
        fprintf(stderr, "write failed\n");
#endif
        tls_close(&t); return -1;
    }

    /* leggi header block */
    size_t total = 0; char *hend = NULL; int r;
    while (total < sizeof resp->headers - 1) {
        r = tls_read(&t, resp->headers + total, sizeof resp->headers - 1 - total);
        if (r <= 0) break;
        total += (size_t)r;
        resp->headers[total] = 0;
        hend = strstr(resp->headers, "\r\n\r\n");
        if (hend) break;
    }
    if (!hend) {
#ifdef PP_TEST
        fprintf(stderr, "header incompleti (total=%zu)\n", total);
#endif
        tls_close(&t); return -1;
    }
    sscanf(resp->headers, "HTTP/%*d.%*d %d", &resp->status);

    /* body opzionale */
    size_t hlen = (size_t)(hend + 4 - resp->headers);
    size_t already = total - hlen; /* body bytes gia letti con gli header */
    char cl_s[32];
    size_t want = 0;
    int has_len = hdr_get(resp->headers, "Content-Length", cl_s, sizeof cl_s);
    if (has_len) want = (size_t)strtoul(cl_s, NULL, 10);
    if (want > PP_BBUF - 1) want = PP_BBUF - 1;
    resp->body = malloc(want + 1);
    if (!resp->body) { tls_close(&t); return -1; }
    size_t copied = already < want ? already : want;
    if (copied) memcpy(resp->body, hend + 4, copied);
    size_t have = copied;
    while (have < want) {
        r = tls_read(&t, resp->body + have, want - have);
        if (r <= 0) break;
        have += (size_t)r;
    }
    resp->body[have] = 0;
    resp->body_len = have;
    tls_close(&t);
    return 0;
}

static void resp_free(pp_resp *r) { free(r->body); r->body = NULL; }

/* -------------------------------------------------------------- YetiShare */
static pp_res_t resolve_yetishare(const char *host, const char *code,
                                  char *direct, size_t dcap, char *err, size_t ecap) {
    char path[512]; snprintf(path, sizeof path, "/%s", code);
    pp_resp r;
    char cookie[1024] = "";

    if (http_req2("GET", host, path, NULL, NULL, &r, cookie, sizeof cookie) != 0) {
        snprintf(err, ecap, "GET failed");
        return PP_RES_ERROR;
    }
    if (r.status != 200) {
        int st = r.status;
        resp_free(&r);
        if (st == 404) { snprintf(err, ecap, "mirror eliminato (404)"); return PP_RES_DEAD; }
        snprintf(err, ecap, "GET %d", st);
        return PP_RES_ERROR;
    }
    if (r.body && strstr(r.body, "data-has-captcha=\"true\"")) {
        resp_free(&r);
        return PP_RES_CAPTCHA;
    }
    if (r.body && strstr(r.body, "data-has-password=\"true\"")) {
        resp_free(&r);
        snprintf(err, ecap, "file protetto da password");
        return PP_RES_ERROR;
    }
    resp_free(&r);

    char eh[768];
    snprintf(eh, sizeof eh, "%sCookie: %s\r\n", cookie[0] ? "" : "", cookie);
#ifdef PP_TEST
    fprintf(stderr, "COOKIE-OUT: %s\n", cookie[0] ? cookie : "(vuoto)");
#endif
    char post[1024];
    snprintf(post, sizeof post,
             "op=download2&id=%s&rand=&referer=&method_free=Free%%20download&down_direct=1", code);
    if (http_req("POST", host, path, post, eh, &r) != 0) {
        snprintf(err, ecap, "POST failed");
        return PP_RES_ERROR;
    }
#ifdef PP_TEST
    { char dl[200]; hdr_get(r.headers, "Location", dl, sizeof dl);
      fprintf(stderr, "POST1: %d loc=%s\n", r.status, dl);
      fprintf(stderr, "POST1 body head: %.300s\n", r.body ? r.body : "(vuoto)"); }
#endif
    if (r.status >= 300 && r.status < 400) {
        char loc[2048];
        if (hdr_get(r.headers, "Location", loc, sizeof loc) && strstr(loc, "dlproxy")) {
            snprintf(direct, dcap, "%s", loc);
            resp_free(&r);
            return PP_RES_OK;
        }
    }
    /* variante a 2 step (datavaults-style): download1 -> attesa -> download2 con rand */
    int post1_status = r.status;
    resp_free(&r);
    snprintf(post, sizeof post,
             "op=download1&usr_login=&id=%s&fname=&referer=&method_free=Free%%20Download&down_direct=1", code);
    if (http_req("POST", host, path, post, eh, &r) != 0) {
        snprintf(err, ecap, "POST1 failed (first try %d)", post1_status);
        return PP_RES_ERROR;
    }
    if (r.body && (strstr(r.body, "recaptcha") || strstr(r.body, "captcha"))) {
        resp_free(&r);
        return PP_RES_CAPTCHA;
    }
    char randv[128] = "";
    if (r.body) {
        char *rp = strstr(r.body, "name=\"rand\"");
        if (rp) {
            char *v = strstr(rp, "value=\"");
            if (v) { v += 7; size_t i = 0;
                while (v[i] && v[i] != '"' && i < sizeof randv - 1) { randv[i] = v[i]; i++; }
                randv[i] = 0; }
        }
    }
    resp_free(&r);
    sleep(20); /* countdown lato server */
    snprintf(post, sizeof post,
             "op=download2&id=%s&rand=%s&method_free=Free%%20Download&down_direct=1", code, randv);
    if (http_req("POST", host, path, post, eh, &r) != 0) {
        snprintf(err, ecap, "POST2 failed");
        return PP_RES_ERROR;
    }
    if (r.status >= 300 && r.status < 400) {
        char loc[2048];
        if (hdr_get(r.headers, "Location", loc, sizeof loc) && loc[0]) {
            snprintf(direct, dcap, "%s", loc);
            resp_free(&r);
            return PP_RES_OK;
        }
    }
    snprintf(err, ecap, "flusso non completato (POST2 %d)", r.status);
    resp_free(&r);
    return PP_RES_ERROR;
}


/* =========================================================== provider multi */
static int url_decode(const char *in, char *out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o < cap - 1; i++) {
        if (in[i] == '%' && isxdigit((unsigned char)in[i+1]) && isxdigit((unsigned char)in[i+2])) {
            char hx[3] = { in[i+1], in[i+2], 0 };
            out[o++] = (char)strtoul(hx, NULL, 16); i += 2;
        } else out[o++] = in[i];
    }
    out[o] = 0; return 1;
}

/* raccoglie TUTTI i Set-Cookie come "n1=v1; n2=v2" */
static void collect_cookies(const char *headers, char *out, size_t cap) {
    out[0] = 0; size_t used = 0;
    const char *p = headers;
    while (p && *p) {
        const char *le = strstr(p, "\r\n");
        size_t ll = le ? (size_t)(le - p) : strlen(p);
        if (ll > 11 && ci_starts(p, "Set-Cookie:")) {
            const char *v = p + 11;
            while (*v == ' ') v++;
            size_t vl = 0;
            while (vl < ll - (size_t)(v - p) && v[vl] && v[vl] != ';' && v[vl] != '\r') vl++;
            if (used + vl + 2 < cap) {
                memcpy(out + used, v, vl); used += vl;
                out[used++] = ';'; out[used++] = ' ';
            }
        }
        if (!le) break;
        p = le + 2;
    }
    if (used >= 2) out[used - 2] = 0; else out[0] = 0;
}

static int page_is_challenge(const char *body) {
    return body && (strstr(body, "Just a moment") || strstr(body, "challenge-platform") ||
                    strstr(body, "cf-chl") || strstr(body, "请稍候"));
}

/* cerca attr="value" dentro tag che contiene marker; copia value */
static int tag_attr(const char *html, const char *marker, const char *attr,
                    char *out, size_t cap) {
    const char *t = strstr(html, marker);
    if (!t) return 0;
    const char *tag_end = strchr(t, '>');
    char pat[64]; snprintf(pat, sizeof pat, "%s=\"", attr);
    const char *a = strstr(t, pat);
    if (!a || (tag_end && a > tag_end)) return 0;
    a += strlen(pat);
    const char *e = strchr(a, '"');
    if (!e) return 0;
    size_t l = (size_t)(e - a);
    if (l >= cap) l = cap - 1;
    memcpy(out, a, l); out[l] = 0;
    return 1;
}

/* ---------------------------------------------------------------- datanodes */
static pp_res_t resolve_datanodes(const char *host, const char *code,
                                  char *direct, size_t dcap, char *err, size_t ecap) {
    char path[256]; snprintf(path, sizeof path, "/%s", code);
    pp_resp r;
    char cookies[1024] = "";
    if (http_req2("GET", host, path, NULL, NULL, &r, cookies, sizeof cookies) != 0) { snprintf(err, ecap, "GET1 failed"); return PP_RES_ERROR; }
    if (page_is_challenge(r.body)) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
    resp_free(&r);

    char eh[1400];
    snprintf(eh, sizeof eh, "Referer: https://%s/download\r\nAccept: application/json, text/plain, */*\r\n%sCookie: %s\r\n",
             host, cookies[0] ? "" : "", cookies);
    if (http_req("GET", host, "/download", NULL, eh, &r) != 0) {
        snprintf(err, ecap, "GET /download failed"); return PP_RES_ERROR;
    }
    if (page_is_challenge(r.body)) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
#ifdef PP_TEST
    fprintf(stderr, "DN GET /download: %d, countdown presente: %s\n", r.status,
            (r.body && strstr(r.body, "download-countdown")) ? "SI" : "NO");
#endif
    char attrs[2048] = {0};
    const char *dc = r.body ? strstr(r.body, "<download-countdown") : NULL;
    if (dc) { size_t l = 0; while (dc[l] && dc[l] != '>' && l < sizeof attrs - 1) { attrs[l] = dc[l]; l++; } attrs[l] = 0; }
    char c_code[128], c_rand[128] = "", c_ref[256] = "", c_free[64] = "Free Download", c_cd[16] = "0";
    tag_attr(attrs, "download-countdown", "code", c_code, sizeof c_code);
    tag_attr(attrs, "download-countdown", "rand", c_rand, sizeof c_rand);
    tag_attr(attrs, "download-countdown", "referer", c_ref, sizeof c_ref);
    tag_attr(attrs, "download-countdown", "free-method", c_free, sizeof c_free);
    tag_attr(attrs, "download-countdown", "countdown", c_cd, sizeof c_cd);
    char c_capt[8] = "false", c_pwd[8] = "false";
    tag_attr(attrs, "download-countdown", "has-captcha", c_capt, sizeof c_capt);
    tag_attr(attrs, "download-countdown", "has-password", c_pwd, sizeof c_pwd);
    resp_free(&r);
    if (!c_code[0]) { snprintf(err, ecap, "download countdown not found"); return PP_RES_ERROR; }
    if (strcmp(c_capt, "true") == 0) return PP_RES_CAPTCHA;
    if (strcmp(c_pwd, "true") == 0) { snprintf(err, ecap, "password richiesta"); return PP_RES_ERROR; }
    int cd = atoi(c_cd);
    if (cd > 0 && cd <= 120) sleep((unsigned)cd + 1);

    char post[1024];
    snprintf(post, sizeof post,
             "op=download2&id=%s&rand=%s&referer=%s&method_free=%s&method_premium=&g_captch__a=1",
             c_code, c_rand, c_ref, c_free);
    char eh2[1400];
    snprintf(eh2, sizeof eh2,
             "Origin: https://%s\r\nReferer: https://%s/download\r\nAccept: application/json, text/plain, */*\r\n%sCookie: %s\r\n",
             host, host, cookies[0] ? "" : "", cookies);
    if (http_req("POST", host, "/download", post, eh2, &r) != 0) { snprintf(err, ecap, "POST failed"); return PP_RES_ERROR; }
#ifdef PP_TEST
    fprintf(stderr, "DN POST2: %d\nDN body: %.400s\n", r.status, r.body ? r.body : "(vuoto)");
#endif
    if (r.status >= 300 && r.status < 400) {
        char loc[2048];
        if (hdr_get(r.headers, "Location", loc, sizeof loc) && loc[0]) {
            snprintf(direct, dcap, "%s", loc); resp_free(&r); return PP_RES_OK;
        }
    }
    if (r.body) {
        const char *u = strstr(r.body, "\"url\"");
        if (u) {
            u = strchr(u, ':');
            if (u) { u++; while (*u == ' ' || *u == '\"') u++;
                char raw[2048]; size_t i = 0;
                while (u[i] && u[i] != '\"' && i < sizeof raw - 1) { raw[i] = u[i]; i++; }
                raw[i] = 0;
                if (url_decode(raw, direct, dcap)) { resp_free(&r); return PP_RES_OK; }
            }
        }
        if (strstr(r.body, "captcha")) { resp_free(&r); return PP_RES_CAPTCHA; }
    }
    snprintf(err, ecap, "datanodes POST %d", r.status);
    resp_free(&r);
    return PP_RES_ERROR;
}

/* --------------------------------------------------------------- vikingfile */
static pp_res_t resolve_vikingfile(const char *host, const char *code,
                                   char *direct, size_t dcap, char *err, size_t ecap) {
    char path[256]; snprintf(path, sizeof path, "/f/%s", code);
    pp_resp r;
    if (http_req("GET", host, path, NULL, NULL, &r) != 0) { snprintf(err, ecap, "GET failed"); return PP_RES_ERROR; }
    if (page_is_challenge(r.body)) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
    if (r.body && strstr(r.body, "cf-turnstile-response")) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
    char href[2048];
    if (r.body && tag_attr(r.body, "id=\"download-link\"", "href", href, sizeof href) && href[0]) {
        if (strstr(href, "://")) snprintf(direct, dcap, "%s", href);
        else if (href[0] == '/') snprintf(direct, dcap, "https://%s%s", host, href);
        else snprintf(direct, dcap, "https://%s/%s", host, href);
        resp_free(&r);
        return PP_RES_OK;
    }
    /* v101.124: fallback stile pegasus-resolver — <a class="...button..." href>
     * il cui testo contiene "download" ma non "usenet". */
    if (r.body) {
        const char *p = r.body;
        for (;;) {
            const char *c1 = strstr(p, "class=\"button");
            const char *c2 = strstr(p, "class=\"btn");
            const char *c = c1 && c2 ? (c1 < c2 ? c1 : c2) : (c1 ? c1 : c2);
            if (!c) break;
            const char *a = c; while (a > r.body && *a != '<') a--;
            const char *gt = strchr(c, '>');
            const char *ae = gt ? strstr(gt, "</a>") : NULL;
            if ((strncmp(a, "<a ", 3) != 0 && strncmp(a, "<a\t", 3) != 0) || !gt || !ae) { p = c + 6; continue; }
            char h2[2048] = "";
            const char *hf = strstr(a, "href=\"");
            if (hf && hf < gt) { hf += 6; size_t i = 0;
                while (hf[i] && hf[i] != '\"' && i < sizeof h2 - 1) { h2[i] = hf[i]; i++; } h2[i] = 0; }
            char txt[512]; size_t ti = 0;
            for (const char *t = gt + 1; t < ae && ti < sizeof txt - 1; t++)
                txt[ti++] = (char)tolower((unsigned char)*t);
            txt[ti] = 0;
            if (h2[0] && strstr(txt, "download") && !strstr(txt, "usenet")) {
                if (strstr(h2, "://")) snprintf(direct, dcap, "%s", h2);
                else if (h2[0] == '/') snprintf(direct, dcap, "https://%s%s", host, h2);
                else snprintf(direct, dcap, "https://%s/%s", host, h2);
                resp_free(&r);
                return PP_RES_OK;
            }
            p = ae + 4;
        }
    }
    resp_free(&r);
    return PP_RES_NEEDSBROWSER; /* href non ancora emesso (turnstile via JS) */
}

/* ----------------------------------------------------------------- akirabox */
static pp_res_t resolve_akirabox(const char *host, const char *path,
                                 char *direct, size_t dcap, char *err, size_t ecap) {
    pp_resp r;
    char cookies[1024] = "";
    if (http_req2("GET", host, path, NULL, NULL, &r, cookies, sizeof cookies) != 0) { snprintf(err, ecap, "GET failed"); return PP_RES_ERROR; }
    if (page_is_challenge(r.body)) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
    char href[2048], referer[1024] = "";
    int have = r.body && tag_attr(r.body, "id=\"download-button\"", "href", href, sizeof href) && href[0];
    if (r.body) {
        const char *fu = strstr(r.body, "fileUrl");
        if (fu) { fu = strchr(fu, '\"'); if (fu) fu = strchr(fu + 1, '\"'); if (fu) fu++;
            size_t i = 0; while (fu && fu[i] && fu[i] != '\"' && i < sizeof referer - 1) { referer[i] = fu[i]; i++; } referer[i] = 0; }
    }
    resp_free(&r);
    if (!have) return PP_RES_NEEDSBROWSER;
    char eh[1600];
    snprintf(eh, sizeof eh, "Referer: %s\r\n%sCookie: %s\r\n",
             referer[0] ? referer : "https://akirabox.to/", cookies[0] ? "" : "", cookies);
    if (http_req("GET", host, href, NULL, eh, &r) != 0) { snprintf(err, ecap, "GET file failed"); return PP_RES_ERROR; }
    if (r.status >= 300 && r.status < 400) {
        char loc[2048];
        if (hdr_get(r.headers, "Location", loc, sizeof loc) && loc[0]) {
            snprintf(direct, dcap, "%s", loc); resp_free(&r); return PP_RES_OK;
        }
    }
    if (r.status == 200) {
        if (href[0] == '/') snprintf(direct, dcap, "https://%s%s", host, href);
        else snprintf(direct, dcap, "https://%s/%s", host, href);
        resp_free(&r); return PP_RES_OK;
    }
    snprintf(err, ecap, "akirabox GET %d", r.status);
    resp_free(&r);
    return PP_RES_ERROR;
}

/* --------------------------------------------------------------- buzzheavier */
static pp_res_t resolve_buzzheavier(const char *host, const char *code,
                                    char *direct, size_t dcap, char *err, size_t ecap) {
    char path[256]; snprintf(path, sizeof path, "/%s", code);
    pp_resp r;
    if (http_req("GET", host, path, NULL, NULL, &r) != 0) { snprintf(err, ecap, "GET failed"); return PP_RES_ERROR; }
    if (page_is_challenge(r.body)) { resp_free(&r); return PP_RES_NEEDSBROWSER; }
    char hxget[1024];
    int have = r.body && tag_attr(r.body, "/download", "hx-get", hxget, sizeof hxget) && hxget[0];
    resp_free(&r);
    if (!have) return PP_RES_NEEDSBROWSER;
    char full[1200];
    if (strstr(hxget, "://")) snprintf(full, sizeof full, "%s", hxget);
    else if (hxget[0] == '/') snprintf(full, sizeof full, "https://%s%s", host, hxget);
    else snprintf(full, sizeof full, "https://%s/%s", host, hxget);
    char eh[900];
    snprintf(eh, sizeof eh, "Accept: */*\r\nHX-Request: true\r\nHX-Current-URL: https://%s%s\r\n", host, path);
    if (http_req("GET", host, strchr(full + 8, '/') ? strchr(full + 8, '/') : full, NULL, eh, &r) != 0) {
        snprintf(err, ecap, "GET hx failed"); return PP_RES_ERROR;
    }
    char redir[2048];
    if (hdr_get(r.headers, "HX-Redirect", redir, sizeof redir) && redir[0]) {
        snprintf(direct, dcap, "%s", redir); resp_free(&r); return PP_RES_OK;
    }
    resp_free(&r);
    return PP_RES_ERROR;
}



/* v101.113: host sconosciuto — prima di mandare l'utente al browser prova:
 * 1) estensione file nota nel path -> link diretto
 * 2) GET della pagina: se il server risponde con un binario (non HTML) e'
 *    gia' un link diretto; se risponde HTML con challenge -> browser.
 * Cosi' i link "diretti" di host non censiti partono subito. */
static pp_res_t resolve_generic(const char *url, const char *host, const char *path,
                                char *direct, size_t dcap, char *err, size_t ecap) {
    (void)err; (void)ecap;
    /* Google Drive: /file/d/<ID>/... -> endpoint download diretto */
    if (strstr(host, "drive.google.com") && !strncmp(path, "/file/d/", 8)) {
        const char *id = path + 8;
        const char *idend = strchr(id, '/');
        int idlen = idend ? (int)(idend - id) : (int)strlen(id);
        if (idlen > 0 && idlen < 128) {
            snprintf(direct, dcap,
                     "https://drive.usercontent.google.com/download?id=%.*s&export=download&confirm=t",
                     idlen, id);
            { extern void pp_log_write(const char*, const char*, const char*, ...);
              pp_log_write("resolver", __func__, "google drive id=%.*s -> DIRETTO", idlen, id); }
            return PP_RES_OK;
        }
    }
    /* v10.02: a host with an explicit port or a numeric address (a home server: Jellyfin, Plex, the media links the web
     * panel resolves) is a direct link. Before, "192.168.1.10:8096" went to DNS as a name, failed, and the download ended
     * as "needs the phone (captcha/Cloudflare)". */
    {
        int digits_dots = 1;
        for (const char *h = host; *h && *h != ':'; ++h) if (!(isdigit((unsigned char)*h) || *h == '.')) { digits_dots = 0; break; }
        if (strchr(host, ':') || digits_dots) {
            snprintf(direct, dcap, "%s", url);
            { extern void pp_log_write(const char*, const char*, const char*, ...);
              pp_log_write("resolver", __func__, "host %s (port / address) -> DIRETTO", host); }
            return PP_RES_OK;
        }
    }
    char pnoq[1024]; snprintf(pnoq, sizeof pnoq, "%s", path);
    { char *q = strchr(pnoq, '?'); if (q) *q = 0; }
    const char *dot = strrchr(pnoq, '.');
    if (dot && dot[1] && strchr(dot, '/') == NULL) {
        char ext[8] = {0}; int ei = 0;
        for (const char *e = dot + 1; *e && ei < 7; e++)
            ext[ei++] = (char)tolower((unsigned char)*e);
        static const char *ok_ext[] = { "pkg","zip","rar","7z","mp4","mkv","avi",
                                        "mp3","elf","iso","bin","gz","chd","json",
                                        "png","jpg","jpeg","gif","webp","bmp","m4v","mov","webm","ts","m4a","flac","ogg","wav","epub","pdf","cbz","cbr", NULL };
        for (int i = 0; ok_ext[i]; i++)
            if (!strcmp(ext, ok_ext[i])) {
                snprintf(direct, dcap, "%s", url);
                { extern void pp_log_write(const char*, const char*, const char*, ...);
                  pp_log_write("resolver", __func__, "host sconosciuto ma .%s nel path -> DIRETTO", ext); }
                return PP_RES_OK;
            }
    }
    pp_resp r;
    if (http_req("GET", host, path, NULL, NULL, &r) == 0 && r.status > 0) {
        char ct[128] = {0};
        hdr_get(r.headers, "Content-Type", ct, sizeof ct);
        int is_html = (!ct[0] || strcasestr(ct, "text/html") != NULL);
        { extern void pp_log_write(const char*, const char*, const char*, ...);
          pp_log_write("resolver", __func__, "probe %s -> status=%d ct=%.60s blen=%zu",
                       host, r.status, ct, r.body_len); }
        if (r.status >= 200 && r.status < 400 && !is_html) {
            snprintf(direct, dcap, "%s", url);
            resp_free(&r);
            return PP_RES_OK;
        }
        if (is_html && r.body && page_is_challenge(r.body)) {
            resp_free(&r);
            return PP_RES_NEEDSBROWSER;
        }
        resp_free(&r);
    }
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("resolver", __func__, "host sconosciuto %s -> NEEDSBROWSER", host); }
    return PP_RES_NEEDSBROWSER;
}

pp_res_t pp_resolve(const char *url, char *direct, size_t dcap, char *err, size_t ecap) {
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("resolver", __func__, "resolve url=%.200s", url ? url : "(null)"); }
    if (!url || !url[0]) { snprintf(err, ecap, "URL non valido"); return PP_RES_ERROR; }
    char host[256] = {0}, path[1024] = "/";
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    const char *sl = strchr(p, '/');
    size_t hl = sl ? (size_t)(sl - p) : strlen(p);
    if (hl == 0 || hl >= sizeof host) { snprintf(err, ecap, "URL non valido"); return PP_RES_ERROR; }
    memcpy(host, p, hl); host[hl] = 0;
    if (sl) snprintf(path, sizeof path, "%s", sl);
    while (path[0] == '/' && path[1] == '/') memmove(path, path + 1, strlen(path));

    const char *last = strrchr(path, '/');
    const char *code = last ? last + 1 : path;
    if (code[0] == 0) code = path + 1;

    if (strstr(host, "filekeeper.net") || strstr(host, "datavaults.co"))
        return resolve_yetishare(host, code, direct, dcap, err, ecap);
    if (strstr(host, "datanodes.to"))
        return resolve_datanodes(host, code, direct, dcap, err, ecap);
    if (strstr(host, "vikingfile.com") || strstr(host, "vik1ngfile.site"))
        return resolve_vikingfile(host, code, direct, dcap, err, ecap);
    if (strstr(host, "akirabox.com") || strstr(host, "akirabox.to"))
        return resolve_akirabox(host, path, direct, dcap, err, ecap);
    if (strstr(host, "buzzheavier.com"))
        return resolve_buzzheavier(host, code, direct, dcap, err, ecap);
    return resolve_generic(url, host, path, direct, dcap, err, ecap);
}

/* ============================================== SINGOLA PRESSIONE (multi-mirror) */
typedef enum { PP_GAME_OK = 0, PP_GAME_ALL_FAILED, PP_GAME_BROWSER_NEEDED } pp_game_res_t;

/* Prova ogni mirror del gioco IN ORDINE fino al primo link diretto.
 * links[] = URL mirror dal catalogo (es. Akia/Viki/Data/Filek/Vault del gioco).
 * Su OK: direct pronto all'uso + used_idx = mirror usato (download SUBITO: token a tempo).
 * Su BROWSER_NEEDED: browser_url = primo mirror che richiede il flusso guidato
 * (captcha/Cloudflare) — la webui lo apre in una tab dell'utente.
 * Mirror DEAD/ERROR vengono saltati automaticamente. */
pp_game_res_t pp_resolve_game(const char **links, int n, int *used_idx,
                              char *browser_url, size_t bcap,
                              char *direct, size_t dcap, char *err, size_t ecap) {
    char last_err[256] = "";
    if (browser_url && bcap) browser_url[0] = 0;
    for (int i = 0; i < n; i++) {
        pp_res_t r = pp_resolve(links[i], direct, dcap, err, ecap);
        if (r == PP_RES_OK) { if (used_idx) *used_idx = i; return PP_GAME_OK; }
        if (r == PP_RES_NEEDSBROWSER || r == PP_RES_CAPTCHA) {
            if (browser_url && bcap && !browser_url[0]) snprintf(browser_url, bcap, "%s", links[i]);
            /* continua: un mirror successivo potrebbe risolversi in HTTP puro */
        }
        snprintf(last_err, sizeof last_err, "%s", err[0] ? err : "failed");
        sleep(1); /* pausa di cortesia tra mirror */
    }
    snprintf(err, ecap, "%s", last_err);
    if (browser_url && bcap && browser_url[0]) return PP_GAME_BROWSER_NEEDED;
    return PP_GAME_ALL_FAILED;
}


/* ============================================================ INTEGRAZIONE ELF
 * Route handler completo, self-contained: parsing minimo del body JSON
 * {"links":["url1","url2",...]} + risposta JSON. Zero dipendenze esterne.
 * Richiama pp_resolve_game in un thread dedicato (la variante datavaults
 * contiene sleep(20)). Copia pp_api_resolve nel server HTTP di PSPlay. */

#define PP_MAX_LINKS 12
static int pp_json_extract_links(char *body, const char **links, int max_links) {
    int n = 0;
    char *p = body ? strstr(body, "\"links\"") : NULL;
    if (!p) return 0;
    p = strchr(p, '[');
    if (!p) return 0;
    p++;
    while (*p && *p != ']' && n < max_links) {
        while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\t') p++;
        if (*p != '"') break;
        p++;
        links[n++] = p;
        char *e = strchr(p, '"');
        if (!e) { n--; break; }
        *e = 0;
        p = e + 1;
    }
    return n;
}

int pp_api_resolve(char *body_json, size_t body_cap, char *out, size_t ocap) {
    (void)body_cap;
    const char *links[PP_MAX_LINKS];
    int n = pp_json_extract_links(body_json, links, PP_MAX_LINKS);
    if (n <= 0) return snprintf(out, ocap, "{\"status\":\"error\",\"error\":\"links mancanti\"}");
    char direct[2048] = {0}, burl[2048] = {0}, err[256] = {0};
    int used = -1;
    pp_game_res_t g = pp_resolve_game(links, n, &used, burl, sizeof burl,
                                      direct, sizeof direct, err, sizeof err);
    if (g == PP_GAME_OK)
        return snprintf(out, ocap, "{\"status\":\"ok\",\"mirror\":%d,\"direct\":\"%s\"}", used, direct);
    if (g == PP_GAME_BROWSER_NEEDED)
        return snprintf(out, ocap, "{\"status\":\"needs_browser\",\"url\":\"%s\"}", burl);
    return snprintf(out, ocap, "{\"status\":\"all_failed\",\"error\":\"%s\"}", err);
}

/* ================================================================== TEST */
#ifdef PP_TEST
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s <url> [url2 ...]\n", argv[0]); return 2; }
    char direct[2048] = {0}, err[256] = {0}, burl[2048] = {0};
    if (argc == 2) { /* singolo */
        pp_res_t r = pp_resolve(argv[1], direct, sizeof direct, err, sizeof err);
        printf("url:       %s\nrisultato: %d\n", argv[1], r);
        if (r == PP_RES_OK) printf("DIRECT: %s\n", direct);
        else printf("errore:   %s\n", err);
        return r == PP_RES_OK ? 0 : 1;
    }
    /* multi-mirror: singola pressione con fallback */
    int used = -1;
    pp_game_res_t g = pp_resolve_game((const char **)&argv[1], argc - 1, &used,
                                      burl, sizeof burl, direct, sizeof direct, err, sizeof err);
    printf("mirror provati: %d\n", argc - 1);
    if (g == PP_GAME_OK) { printf("RISULTATO: OK sul mirror #%d\nDIRECT: %s\n", used, direct); return 0; }
    if (g == PP_GAME_BROWSER_NEEDED) { printf("RISULTATO: serve browser -> %s\n", burl); return 3; }
    printf("RISULTATO: tutti falliti (%s)\n", err);
    return 1;
}
#endif

/* pp_fetch: HTTP GET in memoria via pp_http_request (v100.94) */
pp_res_t pp_fetch(const char *url, char **out_body, size_t *out_len,
                  char *ctype, size_t ctcap) {
    pp_http_response resp;
    char err[128];
    if (pp_http_request("GET", url, NULL, NULL, &resp, err, sizeof(err)) != 1) {
        return PP_RES_ERROR;
    }
    if (resp.status != 200) { pp_http_response_free(&resp); return PP_RES_ERROR; }
    if (ctype && ctcap > 0) ctype[0] = 0;
    *out_body = resp.body;
    if (out_len) *out_len = resp.body_len;
    resp.body = NULL;
    pp_http_response_free(&resp);
    return PP_RES_OK;
}
