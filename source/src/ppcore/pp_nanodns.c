/*
 * pp_nanodns.c — DNS responder embedded (v101.123, stile Pegasus DL)
 *
 * nanoDNS 0.4 di Pegasus e' embedded nel payload e autostartato: qui
 * facciamo lo stesso. Niente ELF esterni, niente elfldr:9021, niente ini.
 *
 * C99, pthread, socket POSIX. Nessun fork()/system() (kernel panic su Orbis).
 */
#include "pp_nanodns.h"

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>

static pthread_t        s_thread;
static volatile int     s_running = 0;
static volatile int     s_stop    = 0;
static volatile int     s_bind_rc = -99;   /* risultato bind: 0 ok, errno altro */
static int              s_sock    = -1;
static pthread_mutex_t  s_mtx     = PTHREAD_MUTEX_INITIALIZER;
static char             s_ovr[PP_NANODNS_MAX_DOMAINS][128];
static int              s_ovr_n   = 0;

static void nd_log(const char *fmt, ...)
{
    char msg[700];
    va_list ap; va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("nanodns", "nanodns", "%s", msg);
}

/* --------------------------------------------------------- override --- */
static int ovr_match(const char *name) /* name gia' lowercase, senza punto finale */
{
    pthread_mutex_lock(&s_mtx);
    int hit = 0;
    for (int i = 0; i < s_ovr_n && !hit; i++) {
        size_t dl = strlen(s_ovr[i]), nl = strlen(name);
        if (dl == 0 || nl < dl) continue;
        if (strcasecmp(name + (nl - dl), s_ovr[i]) != 0) continue;
        if (nl == dl || name[nl - dl - 1] == '.') hit = 1;   /* esatto o sottodominio */
    }
    pthread_mutex_unlock(&s_mtx);
    return hit;
}

/* ------------------------------------------------------- DNS helpers -- */
/* Estrae il qname (etichette) in out (max outsz). Ritorna offset dopo qname
 * (posizione di qtype) o -1 se pacchetto malformato. */
static int dns_read_qname(const unsigned char *pkt, int len, char *out, int outsz)
{
    int p = 12, o = 0;
    if (len < 13) return -1;
    for (;;) {
        if (p >= len) return -1;
        unsigned int l = pkt[p];
        if ((l & 0xC0) == 0xC0) { p += 2; break; }      /* puntatore: fine nome */
        if (l == 0) { p++; break; }
        if (l > 63 || p + 1 + (int)l > len) return -1;
        if (o && o < outsz - 1) out[o++] = '.';
        for (unsigned int i = 0; i < l && o < outsz - 1; i++)
            out[o++] = (char)tolower(pkt[p + 1 + i]);
        p += 1 + (int)l;
    }
    out[o] = 0;
    return p;   /* offset di qtype */
}

/* Risposta A sintetica: 127.0.0.1 (o NOERROR vuota per AAAA -> forza IPv4) */
static int dns_answer_override(const unsigned char *q, int qlen, int qend,
                               unsigned short qtype, unsigned char *out, int outsz)
{
    if (qlen + 16 > outsz) return -1;
    memcpy(out, q, qlen);
    out[2] = 0x81; out[3] = 0x80;             /* QR|RD, RA, RCODE=0 */
    if (qtype == 1) {                          /* A -> 127.0.0.1 */
        out[6] = 0; out[7] = 1;                /* ANCOUNT=1 */
        int p = qend;
        out[p++] = 0xC0; out[p++] = 0x0C;      /* name ptr alla question */
        out[p++] = 0; out[p++] = 1;            /* TYPE A */
        out[p++] = 0; out[p++] = 1;            /* CLASS IN */
        out[p++] = 0; out[p++] = 0; out[p++] = 0; out[p++] = 30;  /* TTL 30s */
        out[p++] = 0; out[p++] = 4;            /* RDLENGTH */
        out[p++] = 127; out[p++] = 0; out[p++] = 0; out[p++] = 1;
        return p;
    }
    /* AAAA (o altro) su dominio overriddato: NOERROR senza risposte */
    out[6] = 0; out[7] = 0;
    return qlen;
}

/* Forward trasparente a upstream; ritorna lunghezza risposta o -1 */
static int dns_forward(const unsigned char *q, int qlen, unsigned char *out, int outsz)
{
    static const char *srvs[2] = { "1.1.1.1", "8.8.8.8" };
    for (int s = 0; s < 2; s++) {
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) continue;
        struct timeval tv = { 2, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(53);
        inet_pton(AF_INET, srvs[s], &a.sin_addr);
        int rc = -1;
        if (sendto(fd, q, qlen, 0, (struct sockaddr *)&a, sizeof a) == qlen) {
            fd_set rf; FD_ZERO(&rf); FD_SET(fd, &rf);
            if (select(fd + 1, &rf, NULL, NULL, &tv) > 0)
                rc = (int)recv(fd, out, outsz, 0);
        }
        close(fd);
        if (rc > 0) return rc;
    }
    return -1;
}

/* ------------------------------------------------------------- thread - */
static void *nanodns_main(void *arg)
{
    (void)arg;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { s_bind_rc = errno ? errno : -1; return NULL; }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        s_bind_rc = errno ? errno : -1;
        close(fd);
        return NULL;
    }
    s_sock = fd;
    s_bind_rc = 0;
    nd_log("embedded DNS attivo su :53 (%d override)", s_ovr_n);

    unsigned char pkt[1500], resp[1500];
    while (!s_stop) {
        fd_set rf; FD_ZERO(&rf); FD_SET(fd, &rf);
        struct timeval tv = { 1, 0 };
        if (select(fd + 1, &rf, NULL, NULL, &tv) <= 0) continue;
        struct sockaddr_in ca; socklen_t cl = sizeof ca;
        int n = (int)recvfrom(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&ca, &cl);
        if (n < 13) continue;
        /* solo query standard con QDCOUNT=1 */
        if ((pkt[2] & 0x80) || pkt[4] != 0 || pkt[5] != 1) continue;

        char name[256];
        int qend = dns_read_qname(pkt, n, name, sizeof name);
        if (qend < 0 || qend + 4 > n) continue;
        unsigned short qtype = (unsigned short)((pkt[qend] << 8) | pkt[qend + 1]);

        int rn;
        if ((qtype == 1 || qtype == 28) && ovr_match(name)) {
            rn = dns_answer_override(pkt, n, qend + 4, qtype, resp, sizeof resp);
        } else {
            rn = dns_forward(pkt, n, resp, sizeof resp);
        }
        if (rn > 0)
            sendto(fd, resp, rn, 0, (struct sockaddr *)&ca, cl);
    }
    close(fd);
    s_sock = -1;
    return NULL;
}

/* ---------------------------------------------------------------- api - */
int pp_nanodns_ensure(void)
{
    if (s_running) return (s_bind_rc == 0) ? 0 : 1;
    s_stop = 0;
    s_bind_rc = -99;
    if (pthread_create(&s_thread, NULL, nanodns_main, NULL) != 0)
        return -1;
    s_running = 1;
    for (int i = 0; i < 50 && s_bind_rc == -99; i++)   /* attendi esito bind (<=500ms) */
        usleep(10 * 1000);
    if (s_bind_rc == 0) return 0;
    if (s_bind_rc == EADDRINUSE) {
        nd_log("porta 53 occupata: presunto nanodns esterno, continuo");
        return 1;   /* come Pegasus: nanodns gia' attivo -> non fatale */
    }
    nd_log("ERRORE bind :53 rc=%d", s_bind_rc);
    return -1;
}

int pp_nanodns_running(void) { return s_running && s_bind_rc == 0; }

void pp_nanodns_set_overrides(const char *const *domains, int n)
{
    pthread_mutex_lock(&s_mtx);
    if (n > PP_NANODNS_MAX_DOMAINS) n = PP_NANODNS_MAX_DOMAINS;
    s_ovr_n = 0;
    for (int i = 0; i < n; i++) {
        if (!domains[i] || !domains[i][0]) continue;
        int o = 0;
        for (const char *c = domains[i]; *c && o < 120; c++)
            if (*c != ' ') s_ovr[s_ovr_n][o++] = (char)tolower((unsigned char)*c);
        s_ovr[s_ovr_n][o] = 0;
        if (o > 0) s_ovr_n++;
    }
    pthread_mutex_unlock(&s_mtx);
    nd_log("override impostati: %d domini", s_ovr_n);
}

void pp_nanodns_clear_overrides(void)
{
    pthread_mutex_lock(&s_mtx);
    s_ovr_n = 0;
    pthread_mutex_unlock(&s_mtx);
}

void pp_nanodns_stop(void)
{
    if (!s_running) return;
    s_stop = 1;
    if (s_sock >= 0) shutdown(s_sock, SHUT_RDWR);
    pthread_join(s_thread, NULL);
    s_running = 0;
}
