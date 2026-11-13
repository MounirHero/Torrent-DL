/*
 * pp_capture.c — browser-assisted capture "1:1 Pegasus style" (v101.116)
 *
 * Architettura:
 *   - nanodns override: dominio mirror -> 127.0.0.1 (come prima)
 *   - listener :443 — relay TCP RAW con sniff SNI dal ClientHello: il
 *     browser di sistema fa TLS END-TO-END col sito vero (fingerprint
 *     WebKit reale -> niente loop Cloudflare "riprova piu' tardi",
 *     niente pagine rotte: e' il browser a renderizzare tutto).
 *   - listener :80 — relay HTTP con CATTURA: le richieste GET verso file
 *     (.pkg/.iso/.zip/.rar/.7z/.chd/.bin/.elf) vengono catturate e messe
 *     in coda download (pp_dl_add); tutto il resto passa al sito vero.
 *   - la risoluzione DNS del relay bypassa nanodns (query UDP diretta a
 *     1.1.1.1 / 8.8.8.8) perche' il dominio e' overriddato a 127.0.0.1.
 *
 * C99, pthread, socket POSIX. Nessun fork()/system() (kernel panic su Orbis).
 */
#include "pp_capture.h"
#include "pp_nanodns.h"   /* v101.123: DNS embedded stile Pegasus */

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <sys/types.h>
#ifndef PP_PC_TEST
#include <sys/sysctl.h>
#endif
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

static pthread_t      s_thread80;
static pthread_t      s_thread443;
static volatile int   s_running = 0;
static volatile int   s_stop    = 0;
static int            s_sock80  = -1;
static int            s_sock443 = -1;
static char           s_captured[PP_CAPTURE_URL_MAX];
static char           s_dir[512];
static char           s_title[160];
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;

static void cap_log(const char *fmt, ...)
{
    char msg[900];
    va_list ap; va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("capture", "capture", "%s", msg);
    extern int pp_mkdirs_for(const char *); pp_mkdirs_for(PP_CAPTURE_LOG);
    FILE *lf = fopen(PP_CAPTURE_LOG, "a");
    if (lf) { fprintf(lf, "%llu %s\n", (unsigned long long)time(NULL), msg); fclose(lf); }
}

/* ---------------------------------------------------------------- ini -- */
static int __attribute__((unused)) ini_update_overrides(const char *path,
                                const char *const *domains, int n)
{
    FILE *in = fopen(path, "r");
    FILE *out = fopen("/tmp/pp_capture.ini.tmp", "w");
    if (!out) return -1;
    if (!in) {
        fprintf(out, "[general]\ndebug=0\nbind=127.0.0.1\n\n[upstream]\nserver=1.1.1.1\nserver=8.8.8.8\n\n[overrides]\n");
        for (int i = 0; i < n; i++)
            fprintf(out, "%s=127.0.0.1\n", domains[i]);
        fclose(out);
        return rename("/tmp/pp_capture.ini.tmp", path);
    }
    char line[1024]; int in_overrides = 0;
    while (fgets(line, sizeof line, in)) {
        if (line[0] == '[') {
            in_overrides = strncmp(line, "[overrides]", 11) == 0;
            if (!in_overrides && strncmp(line, "[exceptions]", 12) == 0) {
                for (int i = 0; i < n; i++)
                    fprintf(out, "%s=127.0.0.1\n", domains[i]);
            }
            fputs(line, out);
            continue;
        }
        if (in_overrides) {
            int ours = 0;
            for (int i = 0; i < n; i++)
                if (strncmp(line, domains[i], strlen(domains[i])) == 0 &&
                    line[strlen(domains[i])] == '=') { ours = 1; break; }
            if (ours) continue;
        }
        fputs(line, out);
    }
    fclose(in);
    if (in_overrides)
        for (int i = 0; i < n; i++)
            fprintf(out, "%s=127.0.0.1\n", domains[i]);
    fclose(out);
    return rename("/tmp/pp_capture.ini.tmp", path);
}

/* ---------------------------------------------------- DNS diretto (UDP) -- */
/* Query A-record verso 1.1.1.1 / 8.8.8.8 — bypassa nanodns (il dominio del
 * mirror e' overriddato a 127.0.0.1, getaddrinfo non puo' risolverlo). */
static int dns_direct(const char *host, struct in_addr *out)
{
    static const char *srvs[2] = { "1.1.1.1", "8.8.8.8" };
    unsigned char q[512];
    for (int s = 0; s < 2; s++) {
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) continue;
        struct timeval tv = { 3, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

        memset(q, 0, sizeof q);
        unsigned short id = (unsigned short)(time(NULL) ^ getpid());
        q[0] = id >> 8; q[1] = id & 0xff;
        q[2] = 0x01; /* RD */
        q[5] = 0x01; /* QDCOUNT=1 */
        int p = 12;
        const char *h = host;
        int ok = 1;
        while (*h) {
            const char *dot = strchr(h, '.');
            int len = dot ? (int)(dot - h) : (int)strlen(h);
            if (len <= 0 || len > 63 || p + len + 8 >= (int)sizeof q) { ok = 0; break; }
            q[p++] = (unsigned char)len;
            memcpy(q + p, h, len); p += len;
            h = dot ? dot + 1 : h + len;
        }
        if (!ok) { close(fd); return -1; }
        q[p++] = 0;
        q[p++] = 0; q[p++] = 1;   /* QTYPE A */
        q[p++] = 0; q[p++] = 1;   /* QCLASS IN */

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons(53);
        inet_pton(AF_INET, srvs[s], &sa.sin_addr);
        if (sendto(fd, q, p, 0, (struct sockaddr *)&sa, sizeof sa) < 0) { close(fd); continue; }

        unsigned char r[1024];
        ssize_t rn = recv(fd, r, sizeof r, 0);
        close(fd);
        if (rn < 12) continue;
        if ((r[0] << 8 | r[1]) != id) continue;
        if ((r[3] & 0x0f) != 0) continue;          /* RCODE != NOERROR */
        int qd = (r[4] << 8) | r[5];
        int an = (r[6] << 8) | r[7];
        int o = 12;
        /* salta le question */
        for (int i = 0; i < qd; i++) {
            while (o < rn && r[o]) {
                if ((r[o] & 0xc0) == 0xc0) { o++; break; }
                o += r[o] + 1;
            }
            o += 5;
        }
        /* answers */
        for (int i = 0; i < an && o + 12 <= rn; i++) {
            while (o < rn && r[o]) {
                if ((r[o] & 0xc0) == 0xc0) { o += 2; goto namedone; }
                o += r[o] + 1;
            }
            o++;
        namedone:
            if (o + 10 > rn) break;
            int type = (r[o+2] << 8) | r[o+3];
            int rdlen = (r[o+8] << 8) | r[o+9];
            o += 10;
            if (type == 1 && rdlen == 4 && o + 4 <= rn) {
                memcpy(&out->s_addr, r + o, 4);
                return 0;
            }
            o += rdlen;
        }
    }
    return -1;
}

/* ------------------------------------------------------------- helpers -- */
static int write_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n <= 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += n; len -= (size_t)n;
    }
    return 0;
}

static int connect_ip(struct in_addr ip, int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    sa.sin_addr = ip;
    /* connect con timeout 10s (non-blocking + poll) */
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = { fd, POLLOUT, 0 };
        if (poll(&pfd, 1, 10000) > 0) {
            int soerr = 0; socklen_t sl = sizeof soerr;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            if (soerr == 0) rc = 0;
        }
    }
    fcntl(fd, F_SETFL, fl);
    if (rc != 0) { close(fd); return -1; }
    return fd;
}

/* splice bidirezionale fino a chiusura */
static void pump_pair(int a, int b)
{
    char buf[16384];
    for (;;) {
        struct pollfd p[2] = { { a, POLLIN, 0 }, { b, POLLIN, 0 } };
        if (poll(p, 2, 300000) <= 0) break;   /* idle 5 min -> chiusura */
        int done = 0;
        for (int i = 0; i < 2; i++) {
            int from = i == 0 ? a : b, to = i == 0 ? b : a;
            if (p[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t n = read(from, buf, sizeof buf);
                if (n <= 0) { done = 1; break; }
                if (write_all(to, buf, (size_t)n) < 0) { done = 1; break; }
            }
        }
        if (done) break;
    }
}

static int path_is_file(const char *path)
{
    static const char *exts[] = { ".pkg", ".iso", ".zip", ".rar", ".7z",
        ".chd", ".bin", ".elf", ".pup", NULL };
    const char *q = strchr(path, '?');
    size_t len = q ? (size_t)(q - path) : strlen(path);
    if (len < 4) return 0;
    for (int i = 0; exts[i]; i++) {
        size_t el = strlen(exts[i]);
        if (len >= el && !strncasecmp(path + len - el, exts[i], el)) return 1;
    }
    return 0;
}

static void log_capture(const char *host, const char *path)
{
    extern int pp_mkdirs_for(const char *); pp_mkdirs_for(PP_CAPTURE_LOG);
    FILE *f = fopen(PP_CAPTURE_LOG, "a");
    if (!f) return;
    fprintf(f, "%llu http://%s%s\n",
            (unsigned long long)time(NULL), host, path);
    fclose(f);
}

static void on_captured(const char *url)
{
    pthread_mutex_lock(&s_mtx);
    snprintf(s_captured, sizeof s_captured, "%s", url);
    char dir[512], title[160];
    snprintf(dir, sizeof dir, "%s", s_dir);
    snprintf(title, sizeof title, "%s", s_title);
    pthread_mutex_unlock(&s_mtx);
    cap_log("CATTURATO: %s (dir=%s title=%s)", url, dir, title);
    (void)dir; (void)title;
    /* l'accodamento lo fa loop_main via pp_capture_poll() — evitiamo doppioni */
}

/* ------------------------------------------------- TLS SNI (ClientHello) */
static int sni_from_clienthello(const unsigned char *b, size_t n,
                                char *out, size_t outsz)
{
    /* record: type(1) ver(2) len(2) | handshake: type(1) len(3) ver(2) rand(32) */
    if (n < 5 + 4 + 2 + 32 || b[0] != 0x16 || b[5] != 0x01) return -1;
    size_t p = 5 + 4 + 2 + 32;
    if (p + 1 > n) return -1;
    p += 1 + b[p];                       /* session id */
    if (p + 2 > n) return -1;
    size_t cs = ((size_t)b[p] << 8) | b[p+1]; p += 2 + cs;   /* cipher suites */
    if (p + 1 > n) return -1;
    p += 1 + b[p];                       /* compression */
    if (p + 2 > n) return -1;
    size_t el = ((size_t)b[p] << 8) | b[p+1]; p += 2;        /* extensions */
    size_t end = p + el; if (end > n) end = n;
    while (p + 4 <= end) {
        unsigned type = ((unsigned)b[p] << 8) | b[p+1];
        size_t l = ((size_t)b[p+2] << 8) | b[p+3];
        p += 4;
        if (p + l > end) break;
        if (type == 0 && l >= 5) {       /* server_name */
            size_t q = p + 2;            /* list len */
            if (q + 3 <= p + l && b[q] == 0) {
                size_t hl = ((size_t)b[q+1] << 8) | b[q+2];
                if (hl > 0 && hl < outsz && q + 3 + hl <= p + l) {
                    memcpy(out, b + q + 3, hl);
                    out[hl] = 0;
                    return 0;
                }
            }
        }
        p += l;
    }
    return -1;
}

/* ------------------------------------------------------------ relay :443 */
static void relay443_conn(int c)
{
    struct timeval tv = { 10, 0 };
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    unsigned char hello[4096];
    ssize_t n = recv(c, hello, sizeof hello, MSG_PEEK);
    if (n < 64) { close(c); return; }
    char sni[256];
    if (sni_from_clienthello(hello, (size_t)n, sni, sizeof sni) != 0) {
        cap_log("diag: 443 ClientHello senza SNI (%d byte), chiuso", (int)n);
        close(c); return;
    }
    struct in_addr ip;
    if (dns_direct(sni, &ip) != 0) {
        cap_log("443: DNS diretto fallito per %s", sni);
        close(c); return;
    }
    int u = connect_ip(ip, 443);
    if (u < 0) {
        cap_log("443: connect upstream fallita per %s", sni);
        close(c); return;
    }
    cap_log("diag: 443 host=%s -> relay ok (TLS end-to-end dal browser)", sni);
    tv.tv_sec = 0; tv.tv_usec = 0;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    pump_pair(c, u);
    close(u); close(c);
}

static void relay80_conn(int c);

/* thread per connessione — il browser apre connessioni parallele */
struct relay_args { int fd; int is443; };
static void *conn_thread(void *arg)
{
    struct relay_args *ra = (struct relay_args *)arg;
    if (ra->is443) relay443_conn(ra->fd);
    else relay80_conn(ra->fd);
    free(ra);
    return NULL;
}
static void spawn_conn(int c, int is443)
{
    struct relay_args *ra = (struct relay_args *)malloc(sizeof *ra);
    if (!ra) { close(c); return; }
    ra->fd = c; ra->is443 = is443;
    pthread_attr_t at; pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 128 * 1024);
    pthread_t t;
    if (pthread_create(&t, &at, conn_thread, ra) == 0) pthread_detach(t);
    else { close(c); free(ra); }
    pthread_attr_destroy(&at);
}

static void *listener443_main(void *arg)
{
    (void)arg;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(443);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    s_sock443 = socket(AF_INET, SOCK_STREAM, 0);
    if (s_sock443 < 0) goto done;
    int one = 1;
    setsockopt(s_sock443, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s_sock443, (struct sockaddr *)&addr, sizeof addr) < 0) goto done;
    if (listen(s_sock443, 16) < 0) goto done;
    while (!s_stop) {
        struct timeval tv = { 2, 0 };
        fd_set rf; FD_ZERO(&rf); FD_SET(s_sock443, &rf);
        if (select(s_sock443 + 1, &rf, NULL, NULL, &tv) <= 0) continue;
        int c = accept(s_sock443, NULL, NULL);
        if (c < 0) continue;
        spawn_conn(c, 1);
    }
done:
    if (s_sock443 >= 0) { close(s_sock443); s_sock443 = -1; }
    return NULL;
}

/* ------------------------------------------------------------- relay :80 */
static void relay80_conn(int c)
{
    struct timeval tv = { 10, 0 };
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char buf[8192];
    int total = 0;
    /* leggi header completi (fino a CRLFCRLF) */
    while (total < (int)sizeof(buf) - 1) {
        ssize_t n = read(c, buf + total, sizeof(buf) - 1 - total);
        if (n <= 0) { close(c); return; }
        total += (int)n;
        buf[total] = 0;
        if (strstr(buf, "\r\n\r\n")) break;
    }
    char method[8] = "", path[PP_CAPTURE_URL_MAX] = "", host[256] = "";
    if (sscanf(buf, "%7s %2047s", method, path) != 2) { close(c); return; }
    char *h = strcasestr(buf, "\r\nHost:");
    if (h) sscanf(h + 7, " %255s", host);
    if (!host[0]) { close(c); return; }
    char *colon = strchr(host, ':'); if (colon) *colon = 0;

    /* v7.23 diagnosi: annota ogni richiesta che passa dal relay :80 */
    {
        char pshort[120];
        snprintf(pshort, sizeof pshort, "%.119s", path);
        cap_log("diag: 80 %s http://%s%s%s", method, host, pshort,
                (!strcasecmp(method, "GET") && path_is_file(path)) ? "  <== FILE" : "");
    }
    if (!strcasecmp(method, "GET") && path_is_file(path)) {
        char url[PP_CAPTURE_URL_MAX];
        snprintf(url, sizeof url, "http://%s%s", host, path);
        log_capture(host, path);
        on_captured(url);
        const char *resp =
            "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
            "Content-Length: 130\r\nConnection: close\r\n\r\n"
            "<html><body style='background:#111;color:#0f0;font-size:32px'>"
            "Link captured by PS Play.<br>Return to the app.</body></html>";
        write_all(c, resp, strlen(resp));
        close(c);
        return;
    }

    /* relay verso il sito vero */
    struct in_addr ip;
    if (dns_direct(host, &ip) != 0) { close(c); return; }
    int u = connect_ip(ip, 80);
    if (u < 0) { close(c); return; }
    if (write_all(u, buf, (size_t)total) < 0) { close(u); close(c); return; }
    tv.tv_sec = 0; tv.tv_usec = 0;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    pump_pair(c, u);
    close(u); close(c);
}

static void *listener80_main(void *arg)
{
    (void)arg;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PP_CAPTURE_LISTEN_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    s_sock80 = socket(AF_INET, SOCK_STREAM, 0);
    if (s_sock80 < 0) goto done;
    int one = 1;
    setsockopt(s_sock80, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s_sock80, (struct sockaddr *)&addr, sizeof addr) < 0) goto done;
    if (listen(s_sock80, 16) < 0) goto done;

    struct timeval tv = { 2, 0 };
    while (!s_stop) {
        fd_set rf; FD_ZERO(&rf); FD_SET(s_sock80, &rf);
        if (select(s_sock80 + 1, &rf, NULL, NULL, &tv) <= 0) continue;
        int c = accept(s_sock80, NULL, NULL);
        if (c < 0) continue;
        struct sockaddr_in ca; socklen_t cl = sizeof ca;
        getpeername(c, (struct sockaddr *)&ca, &cl);
        if (ca.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) { close(c); continue; }
        spawn_conn(c, 0);
    }
done:
    if (s_sock80 >= 0) { close(s_sock80); s_sock80 = -1; }
    return NULL;
}

/* --------------------------------------------------------------- api --- */
const char *pp_capture_target_dir(void) { return s_dir; }
const char *pp_capture_target_title(void) { return s_title; }

void pp_capture_set_target(const char *dir, const char *title)
{
    pthread_mutex_lock(&s_mtx);
    snprintf(s_dir, sizeof s_dir, "%s", dir ? dir : "");
    snprintf(s_title, sizeof s_title, "%s", title ? title : "");
    pthread_mutex_unlock(&s_mtx);
}

int pp_capture_start(const char *const *domains, int n_domains)
{
    if (n_domains < 1 || n_domains > PP_CAPTURE_MAX_DOMAINS) return -1;
    if (s_running) pp_capture_stop();

    /* v101.123: DNS EMBEDDED stile Pegasus DL — niente piu' spawn di
     * nanodns.elf via elfldr:9021 (era il punto di rottura: spawn fallito
     * -> errore immediato senza analisi e browser mai aperto). Thread UDP
     * :53 in-process, override in RAM. Se la 53 e' occupata da un nanodns
     * esterno ensure() ritorna 1: non fatale (comportamento Pegasus). */
    pp_nanodns_set_overrides(domains, n_domains);
    if (pp_nanodns_ensure() < 0)
        return -4;

    s_stop = 0; s_captured[0] = 0;
    if (pthread_create(&s_thread80, NULL, listener80_main, NULL) != 0)
        return -5;
    if (pthread_create(&s_thread443, NULL, listener443_main, NULL) != 0) {
        s_stop = 1;
        pthread_join(s_thread80, NULL);
        return -6;
    }
    s_running = 1;
    cap_log("capture+relay avviato (%d domini)", n_domains);
    return 0;
}

const char *pp_capture_poll(void)
{
    static char out[PP_CAPTURE_URL_MAX];
    pthread_mutex_lock(&s_mtx);
    if (s_captured[0]) { strncpy(out, s_captured, sizeof out); out[sizeof out - 1] = 0; }
    else out[0] = 0;
    pthread_mutex_unlock(&s_mtx);
    return out[0] ? out : NULL;
}

void pp_capture_stop(void)
{
    pp_nanodns_clear_overrides();   /* v101.123 */
    s_stop = 1;
    if (s_sock80 >= 0) shutdown(s_sock80, SHUT_RDWR);
    if (s_sock443 >= 0) shutdown(s_sock443, SHUT_RDWR);
    if (s_running) {
        /* v101.134: MAI join qui — i listener escono da soli entro 2s
         * (select con timeout + s_stop); un join sincrono poteva bloccare
         * per sempre il chiamante (pp_cfproxy_start restava appeso e il
         * resolver "non faceva nulla"). Detach + chiusura socket: select si
         * sveglia subito con errore e il thread termina. */
        pthread_detach(s_thread80);
        pthread_detach(s_thread443);
        int f8 = s_sock80, f4 = s_sock443;   /* -1 PRIMA del close: il listener */
        s_sock80 = -1; s_sock443 = -1;       /* al done: non richiude lo stesso fd */
        if (f8 >= 0) close(f8);
        if (f4 >= 0) close(f4);
    }
    s_running = 0;
}

int pp_capture_running(void) { return s_running; }

/* v101.123: apertura browser di sistema STILE PEGASUS DL (reverse-engineered
 * da pegasus_dl.elf, funzione launch_browser_uri):
 *   1. validazione URI (non vuoto, <0x1000, niente char <0x20 o 0x7f)
 *   2. mutex + user-service guard: sceUserServiceInitialize() e GetLoginUserIdList()
 *      devono rispondere OK prima del launch (Pegasus fallisce qui se non pronto)
 *   3. sceSystemServiceLaunchWebBrowser(uri, NULL) — stessi identici argomenti
 *   4. errore loggato col codice numerico esatto (mai piu' "errore e basta")
 * Ritorna 0 ok, <0 validazione/user-service, >0 codice errore Sce. */
int pp_sysbrowser_open(const char *url)
{
    extern int sceSystemServiceLaunchWebBrowser(const char *uri, void *reserved) __attribute__((weak)); /* v9.25 */
    extern int sceUserServiceInitialize(void *param);
    extern int sceUserServiceGetLoginUserIdList(int *userIds);
    static pthread_mutex_t s_bmtx = PTHREAD_MUTEX_INITIALIZER;
    static int s_usvc_ready = 0;

    if (!url || !url[0]) return -1;
    size_t ul = strlen(url);
    if (ul > 0xfff) return -2;
    for (size_t i = 0; i < ul; i++)
        if ((unsigned char)url[i] < 0x20 || (unsigned char)url[i] == 0x7f)
            return -3;

    pthread_mutex_lock(&s_bmtx);
    if (!s_usvc_ready) {
        sceUserServiceInitialize(NULL);  /* gia' chiamata al boot: "already init" va bene */
        int users[4] = {0};
        if (sceUserServiceGetLoginUserIdList(users) == 0)
            s_usvc_ready = 1;
    }
    pthread_mutex_unlock(&s_bmtx);
    if (!s_usvc_ready) {
        cap_log("sysbrowser: user service NON pronto, launch impossibile");
        return -4;
    }

    /* v10.03 (log #70: -6 every time): the weak import was never bound - the function is found at run time instead, in
     * the system service module (as PS Play's game launcher finds sceSystemServiceLaunchApp) */
    int (*launch_wb)(const char *, void *) = sceSystemServiceLaunchWebBrowser;
    if (!launch_wb) {
        extern int sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, void *, int *);
        extern int sceKernelDlsym(int, const char *, void **);
        const int h = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, NULL, 0, NULL, NULL);
        if (h >= 0) sceKernelDlsym(h, "sceSystemServiceLaunchWebBrowser", (void **)&launch_wb);
        cap_log("sysbrowser: libSceSystemService handle 0x%x, LaunchWebBrowser %s", h, launch_wb ? "found" : "missing");
    }
    if (!launch_wb) {
        int (*by_uri)(const char *, void *, int) = NULL;
        extern int sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, void *, int *);
        extern int sceKernelDlsym(int, const char *, void **);
        const int h2 = sceKernelLoadStartModule("/system/common/lib/libSceShellCoreUtil.sprx", 0, NULL, 0, NULL, NULL);
        if (h2 >= 0) sceKernelDlsym(h2, "sceShellCoreUtilLaunchByUri", (void **)&by_uri);
        if (by_uri) { const int r3 = by_uri(url, NULL, 0); cap_log("sysbrowser: LaunchByUri -> 0x%x", r3); return r3; }
        cap_log("sysbrowser: no way to open the system browser on this firmware");
        return -6;
    }
    int r = launch_wb(url, NULL);
    if (r != 0) {
        int sceShellCoreUtilLaunchByUri(const char *uri, void *a, int b) __attribute__((weak)); /* v9.25 */
        if (!sceShellCoreUtilLaunchByUri) return r;
        int r2 = sceShellCoreUtilLaunchByUri(url, NULL, 0);
        cap_log("sysbrowser: LaunchWebBrowser err 0x%x, LaunchByUri err 0x%x", r, r2);
        if (r2 != 0) return r;
    }
    return 0;
}

/* Apre il browser di sistema sull'URL REALE del mirror (il traffico passa
 * dal relay locale via nanodns — il browser fa TLS end-to-end). */
void pp_capture_launch_browser(const char *url)
{
    pp_sysbrowser_open(url);
    FILE *bf = fopen("/data/ps_play/.webui_browser_url", "wb");
    if (bf) { fputs(url, bf); fclose(bf); }
}

/* kill nanoDNS — v101.111: MAI system()/fork() su Orbis: non esiste una
 * shell e fork() manda in KERNEL PANIC la console. Si enumerano i processi
 * via sysctl(KERN_PROC) e si uccide nanodns con kill(2). */
int pp_capture_kill_nanodns(void)
{
    int mib[4] = { 1, 14, 8, 0 };   /* CTL_KERN, KERN_PROC, ... (come hbldr) */
    size_t bufsz = 0;
    if (sysctl(mib, 4, NULL, &bufsz, NULL, 0) != 0 || bufsz == 0)
        return 0;
    uint8_t *buf = (uint8_t *)malloc(bufsz);
    if (!buf) return 0;
    if (sysctl(mib, 4, buf, &bufsz, NULL, 0) != 0) { free(buf); return 0; }
    pid_t self = getpid();
    for (uint8_t *p = buf; p < buf + bufsz; ) {
        int ksz = *(int *)p;
        if (ksz < 100) break;
        pid_t pid = *(pid_t *)(p + 72);          /* ki_pid */
        uint8_t *e = p + ksz;
        if (e > buf + bufsz) e = buf + bufsz;
        if (p + 447 < e) {
            const char *tn = (const char *)(p + 447); /* ki_tdname */
            size_t tl = (size_t)(e - (p + 447)), nl = 0;
            while (nl < tl && tn[nl]) nl++;
            int hit = 0;
            for (size_t i = 0; i + 7 <= nl; i++)
                if (memcmp(tn + i, "nanodns", 7) == 0) { hit = 1; break; }
            if (pid > 0 && pid != self && hit)
                kill(pid, SIGKILL);
        }
        p += ksz;
    }
    free(buf);
    return 0;
}
int pp_capture_spawn_payload(const char *elf_path){extern int pp_payload_send(const char*,int,const char*);return pp_payload_send("127.0.0.1",9021,elf_path);}
