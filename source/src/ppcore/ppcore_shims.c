/*
 * PS Play Native GL v7.13 - simboli richiesti dai moduli dell'ELF (libtransmission,
 * pp_dl_engine, pp_resolver, pp_tls, pp_arch) che l'app nativa non fornisce.
 *
 * 1. libc: l'SDK con cui era costruito l'ELF esportava newlocale/uselocale/freelocale,
 *    mkdtemp, getpwuid, getmntinfo, posix_fadvise/posix_fallocate, quotactl; le librerie
 *    di sistema dell'SDK attuale no. Implementazioni con semantica corretta: dove la
 *    funzione non puo' esistere si restituisce l'errore POSIX (mai un finto successo).
 * 2. mbedTLS: l'app compila mbedTLS senza MBEDTLS_ENTROPY_C e MBEDTLS_NET_C (il suo TLS
 *    usa un'altra entropia e i propri socket). pp_tls/pp_resolver li usano: entropia dal
 *    generatore del sistema (arc4random_buf), socket come net_sockets.c di mbedTLS 2.28.
 * 3. agganci verso l'app: impostazioni estrazione, suono di fine download, proxy
 *    Cloudflare (non portato), estrazione automatica (vedi sotto), pp_mkdir_p, i contatori
 *    di avanzamento che pp_arch.c aggiorna.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <locale.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <pwd.h>

#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "pp_arch.h"
#include "pp_autoextract.h"

void arc4random_buf(void *, size_t);

/* ------------------------------------------------------------------ 1. libc */

/* Il processo PS5 lavora sempre in locale "C": newlocale restituisce un handle valido
 * e uselocale lo accetta (libtransmission lo usa solo per forzare "C" nei numeri). */
static int g_c_locale_tag;
locale_t newlocale(int mask, const char *locale, locale_t base)
{
    (void)mask;
    (void)base;
    if (locale && locale[0] && strcmp(locale, "C") != 0 && strcmp(locale, "POSIX") != 0)
    {
        errno = ENOENT;
        return (locale_t)0;
    }
    return (locale_t)&g_c_locale_tag;
}
locale_t uselocale(locale_t l)
{
    (void)l;
    return (locale_t)&g_c_locale_tag;
}
int freelocale(locale_t l) /* FreeBSD: int */
{
    (void)l;
    return 0;
}

char *mkdtemp(char *tmpl)
{
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    size_t n = tmpl ? strlen(tmpl) : 0;
    if (n < 6 || strcmp(tmpl + n - 6, "XXXXXX") != 0)
    {
        errno = EINVAL;
        return NULL;
    }
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        unsigned char r[6];
        arc4random_buf(r, sizeof(r));
        for (int i = 0; i < 6; ++i)
            tmpl[n - 6 + i] = alphabet[r[i] % (sizeof(alphabet) - 1)];
        if (mkdir(tmpl, 0700) == 0)
            return tmpl;
        if (errno != EEXIST)
            return NULL;
    }
    errno = EEXIST;
    return NULL;
}

struct passwd *getpwuid(uid_t uid)
{
    (void)uid;
    errno = ENOENT; /* nessun database utenti nel processo */
    return NULL;
}

int getmntinfo(struct statfs **mntbufp, int mode)
{
    (void)mode;
    if (mntbufp)
        *mntbufp = NULL;
    return 0; /* nessun punto di mount elencabile: libtransmission ripiega su statvfs */
}

int posix_fadvise(int fd, off_t offset, off_t len, int advice)
{
    (void)fd;
    (void)offset;
    (void)len;
    (void)advice;
    return 0; /* un consiglio: ignorarlo e' un comportamento valido */
}

int posix_fallocate(int fd, off_t offset, off_t len)
{
    (void)fd;
    (void)offset;
    (void)len;
    return EOPNOTSUPP; /* libtransmission passa al file sparso */
}

int quotactl(const char *path, int cmd, int id, void *addr)
{
    (void)path;
    (void)cmd;
    (void)id;
    (void)addr;
    errno = EOPNOTSUPP;
    return -1;
}

/* ------------------------------------------------------------------ 2. mbedTLS */

void mbedtls_entropy_init(mbedtls_entropy_context *ctx)
{
    if (ctx)
        memset(ctx, 0, sizeof(*ctx));
}
void mbedtls_entropy_free(mbedtls_entropy_context *ctx)
{
    if (ctx)
        memset(ctx, 0, sizeof(*ctx));
}
int mbedtls_entropy_func(void *data, unsigned char *output, size_t len)
{
    (void)data;
    arc4random_buf(output, len);
    return 0;
}

void mbedtls_net_init(mbedtls_net_context *ctx)
{
    ctx->fd = -1;
}
void mbedtls_net_free(mbedtls_net_context *ctx)
{
    if (ctx->fd >= 0)
        close(ctx->fd);
    ctx->fd = -1;
}
int mbedtls_net_send(void *ctx, const unsigned char *buf, size_t len)
{
    const int fd = ((mbedtls_net_context *)ctx)->fd;
    if (fd < 0)
        return MBEDTLS_ERR_NET_INVALID_CONTEXT;
    const ssize_t r = write(fd, buf, len);
    if (r >= 0)
        return (int)r;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (errno == EPIPE || errno == ECONNRESET)
        return MBEDTLS_ERR_NET_CONN_RESET;
    return MBEDTLS_ERR_NET_SEND_FAILED;
}
int mbedtls_net_recv(void *ctx, unsigned char *buf, size_t len)
{
    const int fd = ((mbedtls_net_context *)ctx)->fd;
    if (fd < 0)
        return MBEDTLS_ERR_NET_INVALID_CONTEXT;
    const ssize_t r = read(fd, buf, len);
    if (r >= 0)
        return (int)r;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
        return MBEDTLS_ERR_SSL_WANT_READ;
    if (errno == EPIPE || errno == ECONNRESET)
        return MBEDTLS_ERR_NET_CONN_RESET;
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

/* ------------------------------------------------------------------ 3. agganci app */

/* avanzamento estrazione (pp_arch.c li aggiorna; nell'ELF li mostrava il file manager) */
volatile long long g_fm_op_done, g_fm_op_total, g_fm_op_start;
volatile int g_fm_progress;
char g_fm_op_cur[256];

/* 0 = estrai ed elimina l'archivio, 1 = estrai e conserva, 2 = non estrarre */
static atomic_int g_unzip_mode = 1;
static atomic_int g_done_sound = 0;
static int g_ax_keep = 1;

void ppcore_set_unzip_mode(int m)
{
    atomic_store(&g_unzip_mode, m < 0 ? 0 : (m > 2 ? 2 : m));
}
int pp_settings_unzip_mode(void)
{
    return atomic_load(&g_unzip_mode);
}
int pp_settings_chd_mode(void)
{
    return 1; /* chdman non esiste sulla PS5: i .chd restano come sono */
}
void play_done_sound(void)
{
    atomic_store(&g_done_sound, 1);
}
int ppcore_take_done_sound(void)
{
    return atomic_exchange(&g_done_sound, 0);
}

/* Il proxy Cloudflare dell'ELF (pp_cfproxy + DNS embedded + cattura) non e' portato:
 * nessun header di clearance, i siti dietro challenge restano non scaricabili. */
int pp_cfproxy_headers_for(const char *host, char *out, size_t cap)
{
    (void)host;
    if (out && cap)
        out[0] = 0;
    return 0;
}

int pp_mkdir_p(const char *path)
{
    if (!path || !*path)
        return -1;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; ++p)
        if (*p == '/')
        {
            *p = 0;
            mkdir(buf, 0777);
            *p = '/';
        }
    return (mkdir(buf, 0777) == 0 || errno == EEXIST) ? 0 : -1;
}

/* Estrazione automatica. Nell'ELF pp_autoextract.c lanciava unzip/7z/chdman con
 * run_cmd(), che sulla PS5 e' uno stub: NON estraeva mai nulla. Qui si usa pp_arch
 * dell'ELF (libarchive: zip, rar, 7z, tar, gz) direttamente nel processo. */
void pp_autoextract_set_keep(int keep)
{
    g_ax_keep = keep;
}
pp_ax_result pp_autoextract_process(const char *src, const char *dest_dir)
{
    if (!src || !*src)
        return PP_AX_ERR_ARGS;
    struct stat st;
    if (stat(src, &st) != 0 || st.st_size <= 0)
        return PP_AX_ERR_ARGS;
    if (!pp_arch_is_archive(src))
        return PP_AX_OK_RAW;
    char dest[1024];
    if (dest_dir && *dest_dir)
        snprintf(dest, sizeof(dest), "%s", dest_dir);
    else
    {
        snprintf(dest, sizeof(dest), "%s", src);
        char *sl = strrchr(dest, '/');
        if (sl)
            *sl = 0;
        else
            snprintf(dest, sizeof(dest), ".");
    }
    /* v9.90: tell a corrupt archive (libarchive cannot read the header) from a mid-way failure (disk full, etc.) */
    int readable = pp_arch_is_archive(src); /* re-check: reads the header */
    if (pp_arch_extract_here(src, dest) != 0)
    {
        if (!readable)
        {
            remove(src); /* corrupt: drop the archive */
            return PP_AX_ERR_EXTRACT;
        }
        return PP_AX_ERR_EXTRACT; /* readable but extraction failed partway: keep the archive to retry */
    }
    if (!g_ax_keep)
        remove(src); /* complete: keep the files, drop the archive */
    return PP_AX_OK_REMOVED;
}

/* ------------------------------------------------------------------ 4. libc per le librerie
 * PacBrew (libevent, libcurl, libarchive) richieste da libtransmission e da pp_arch. */
#include <fcntl.h>
#include <sys/time.h>
#include <time.h>
#include <net/if.h>

int futimes(int, const struct timeval[2]);
int lutimes(const char *, const struct timeval[2]);
int futimesat(int, const char *, const struct timeval[2]);

void arc4random_addrandom(unsigned char *dat, int datlen)
{
    (void)dat; /* il generatore di sistema non si alimenta dall'esterno */
    (void)datlen;
}

int pipe2(int fds[2], int flags)
{
    if (pipe(fds) != 0)
        return -1;
    for (int i = 0; i < 2; ++i)
    {
        if (flags & O_CLOEXEC)
            fcntl(fds[i], F_SETFD, FD_CLOEXEC);
        if (flags & O_NONBLOCK)
            fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL, 0) | O_NONBLOCK);
    }
    return 0;
}

unsigned int if_nametoindex(const char *name)
{
    (void)name;
    errno = ENXIO; /* nessuna enumerazione delle interfacce: 0 = "non trovata" */
    return 0;
}

int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t len, struct passwd **result)
{
    (void)uid;
    (void)pwd;
    (void)buf;
    (void)len;
    *result = NULL;
    return 0; /* POSIX: 0 con *result NULL = utente non trovato */
}

/* giorni dal 1970-01-01 (algoritmo days_from_civil di H. Hinnant) */
static long long days_from_civil(long long y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}
time_t timegm(struct tm *tm)
{
    long long y = tm->tm_year + 1900LL;
    long long mon = tm->tm_mon;
    y += mon / 12;
    mon %= 12;
    if (mon < 0)
    {
        mon += 12;
        --y;
    }
    const long long days = days_from_civil(y, (unsigned)mon + 1, 1) + tm->tm_mday - 1;
    return (time_t)(days * 86400LL + tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec);
}

/* timespec -> timeval, con UTIME_NOW / UTIME_OMIT (OMIT = valore attuale del file) */
static int ts_to_tv(const struct timespec ts[2], const struct stat *cur, struct timeval tv[2])
{
    struct timeval now;
    gettimeofday(&now, NULL);
    for (int i = 0; i < 2; ++i)
    {
        if (!ts || ts[i].tv_nsec == UTIME_NOW)
            tv[i] = now;
        else if (ts[i].tv_nsec == UTIME_OMIT)
        {
            if (!cur)
                return -1;
            const struct timespec *c = i == 0 ? &cur->st_atim : &cur->st_mtim;
            tv[i].tv_sec = c->tv_sec;
            tv[i].tv_usec = c->tv_nsec / 1000;
        }
        else
        {
            tv[i].tv_sec = ts[i].tv_sec;
            tv[i].tv_usec = ts[i].tv_nsec / 1000;
        }
    }
    return 0;
}
int futimens(int fd, const struct timespec ts[2])
{
    struct stat st;
    struct timeval tv[2];
    const int have = fstat(fd, &st) == 0;
    if (ts_to_tv(ts, have ? &st : NULL, tv) != 0)
        return -1;
    return futimes(fd, tv);
}
int utimensat(int dirfd, const char *path, const struct timespec ts[2], int flag)
{
    struct stat st;
    struct timeval tv[2];
    const int have = fstatat(dirfd, path, &st, flag & AT_SYMLINK_NOFOLLOW) == 0;
    if (ts_to_tv(ts, have ? &st : NULL, tv) != 0)
        return -1;
    if (dirfd != AT_FDCWD && path[0] != '/')
        return futimesat(dirfd, path, tv);
    return (flag & AT_SYMLINK_NOFOLLOW) ? lutimes(path, tv) : utimes(path, tv);
}

/* libarchive li usa solo per ricreare FIFO, device e attributi estesi contenuti negli
 * archivi: nel processo non sono permessi, la voce viene saltata con un avviso. */
int mkfifo(const char *path, mode_t mode)
{
    (void)path;
    (void)mode;
    errno = EPERM;
    return -1;
}
int mknod(const char *path, mode_t mode, dev_t dev)
{
    (void)path;
    (void)mode;
    (void)dev;
    errno = EPERM;
    return -1;
}
int extattr_set_fd(int fd, int ns, const char *name, const void *data, size_t n)
{
    (void)fd;
    (void)ns;
    (void)name;
    (void)data;
    (void)n;
    errno = EOPNOTSUPP;
    return -1;
}
int extattr_set_link(const char *path, int ns, const char *name, const void *data, size_t n)
{
    (void)path;
    (void)ns;
    (void)name;
    (void)data;
    (void)n;
    errno = EOPNOTSUPP;
    return -1;
}

/* ------------------------------------------------------------------ 5. zstd
 * libzstd (decompressione usata da libarchive) chiama questi ganci di tracciamento se
 * esistono: sono simboli deboli non risolti e il convertitore dell'eboot li rifiuta.
 * Contratto zstd (lib/common/zstd_trace.h): *_begin restituisce 0 = tracciamento spento,
 * e *_end non viene poi chiamata. */
unsigned long long ZSTD_trace_decompress_begin(const void *dctx)
{
    (void)dctx;
    return 0;
}
void ZSTD_trace_decompress_end(unsigned long long ctx, const void *trace)
{
    (void)ctx;
    (void)trace;
}

/* ------------------------------------------------------------------ 6. rete e casualita'
 * v7.16: queste funzioni esistono SOLO in libScePosixForWebKit, il modulo POSIX del
 * processo browser della PS5. Nel processo di un'app normale non e' inizializzato:
 * getaddrinfo saltava a un indirizzo non valido -> ogni richiesta (HTTPS e HTTP) andava in
 * crash prima ancora di connettersi (crash.log: rip=0x1bb, nessun breadcrumb dopo DNS).
 * L'ELF girava come payload dentro un processo di sistema dove il modulo e' pronto.
 * Qui sono definite nell'app sopra le API ufficiali: sceNetResolver (libSceNet) e
 * sceRandomGetRandomNumber (libSceRandom), entrambi moduli gia' caricati. Valgono per
 * tutto il codice dell'app: TLS nativo, motore download, resolver, WebUI, libcurl,
 * libevent, libtransmission. */
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <stdint.h>

int sceNetResolverCreate(const char *name, int memid, int flags);
int sceNetResolverStartNtoa(int rid, const char *hostname, struct in_addr *addr, int timeout, int retry,
                            int flags);
int sceNetResolverDestroy(int rid);
int sceNetPoolCreate(const char *name, int size, int flags);
void pp_log_write(const char *tag, const char *func, const char *fmt, ...);

#include <poll.h>
#include <pthread.h>
#include <sys/sysctl.h>
#include <time.h>

static int random_kernel(unsigned char *p, size_t k)
{
    int mib[2] = {CTL_KERN, KERN_ARND};
    size_t len = k;
    return sysctl(mib, 2, p, &len, NULL, 0) == 0 && len == k ? 0 : -1;
}

void arc4random_buf(void *buf, size_t n)
{
    static int warned;
    unsigned char *p = (unsigned char *)buf;
    while (n > 0)
    {
        const size_t k = n > 64 ? 64 : n;
        /* v7.19: kernel (KERN_ARND) prima di tutto; sceRandomGetRandomNumber mandava in crash */
        if (random_kernel(p, k) != 0)
        {
            FILE *f = fopen("/dev/urandom", "rb");
            const int ok = f && fread(p, 1, k, f) == k;
            if (f)
                fclose(f);
            if (!ok && !warned)
            {
                warned = 1;
                pp_log_write("net", __func__, "nessuna fonte di entropia disponibile (KERN_ARND e /dev/urandom)");
            }
            /* mai abort(): sulla PS5 e' SIGILL e chiude l'app */
        }
        p += k;
        n -= k;
    }
}
uint32_t arc4random(void)
{
    uint32_t v;
    arc4random_buf(&v, sizeof(v));
    return v;
}
uint32_t arc4random_uniform(uint32_t upper)
{
    if (upper < 2)
        return 0;
    const uint32_t min = (uint32_t)(-upper) % upper; /* niente bias di modulo */
    uint32_t r;
    do
        r = arc4random();
    while (r < min);
    return r % upper;
}

/* ---- DNS: resolver di sistema con pool, poi client UDP, con cache ---- */
static pthread_mutex_t g_dns_mx = PTHREAD_MUTEX_INITIALIZER;
static struct
{
    char host[128];
    struct in_addr a;
    time_t until;
    int ok; /* v7.18: anche i fallimenti (30 s) */
} g_dns_cache[64];
static unsigned g_dns_next;

/* 1 = risolto (out valido), -1 = fallito di recente, 0 = non in cache */
static int dns_cache_get(const char *host, struct in_addr *out)
{
    const time_t now = time(NULL);
    int hit = 0;
    pthread_mutex_lock(&g_dns_mx);
    for (unsigned i = 0; i < 64 && !hit; ++i)
        if (g_dns_cache[i].until > now && !strcasecmp(g_dns_cache[i].host, host))
        {
            *out = g_dns_cache[i].a;
            hit = g_dns_cache[i].ok ? 1 : -1;
        }
    pthread_mutex_unlock(&g_dns_mx);
    return hit;
}
static void dns_cache_put(const char *host, struct in_addr a, int ok)
{
    pthread_mutex_lock(&g_dns_mx);
    unsigned i = g_dns_next++ % 64;
    snprintf(g_dns_cache[i].host, sizeof(g_dns_cache[i].host), "%s", host);
    g_dns_cache[i].a = a;
    g_dns_cache[i].ok = ok;
    g_dns_cache[i].until = time(NULL) + (ok ? 300 : 30);
    pthread_mutex_unlock(&g_dns_mx);
}

/* gateway probabile della rete locale: indirizzo della console con l'ultimo byte a 1 */
static int dns_gateway(char *out, size_t cap)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    inet_pton(AF_INET, "1.1.1.1", &sa.sin_addr); /* nessun pacchetto: solo la scelta della rotta */
    struct sockaddr_in me;
    socklen_t len = sizeof(me);
    int rc = -1;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0 &&
        getsockname(fd, (struct sockaddr *)&me, &len) == 0 && me.sin_addr.s_addr != 0)
    {
        uint32_t ip = ntohl(me.sin_addr.s_addr);
        struct in_addr gw;
        gw.s_addr = htonl((ip & 0xFFFFFF00u) | 1u);
        rc = inet_ntop(AF_INET, &gw, out, (socklen_t)cap) ? 0 : -1;
    }
    close(fd);
    return rc;
}

/* salta un nome DNS (etichette o puntatore di compressione); -1 se malformato */
static int dns_skip_name(const unsigned char *m, int len, int off)
{
    while (off < len)
    {
        const unsigned char c = m[off];
        if (c == 0)
            return off + 1;
        if ((c & 0xC0) == 0xC0)
            return off + 2 <= len ? off + 2 : -1;
        off += 1 + c;
    }
    return -1;
}

static int dns_udp_one(const char *server, const char *host, struct in_addr *out)
{
    unsigned char q[512], r[1500];
    int n = 0;
    uint16_t id;
    arc4random_buf(&id, sizeof(id));
    q[n++] = (unsigned char)(id >> 8);
    q[n++] = (unsigned char)id;
    q[n++] = 0x01; /* RD */
    q[n++] = 0x00;
    q[n++] = 0; q[n++] = 1; /* QDCOUNT 1 */
    q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0; q[n++] = 0;
    for (const char *s = host; *s;)
    {
        const char *dot = strchr(s, '.');
        const size_t l = dot ? (size_t)(dot - s) : strlen(s);
        if (l == 0 || l > 63 || n + (int)l + 6 > (int)sizeof(q))
            return -1;
        q[n++] = (unsigned char)l;
        memcpy(q + n, s, l);
        n += (int)l;
        s += l + (dot ? 1 : 0);
        if (!dot)
            break;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1; /* QTYPE A */
    q[n++] = 0; q[n++] = 1; /* QCLASS IN */

    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); /* v7.18: attesa con poll */
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    inet_pton(AF_INET, server, &sa.sin_addr);
    int found = -1;
    struct pollfd pfd = {fd, POLLIN, 0};
    if (sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&sa, sizeof(sa)) == n && poll(&pfd, 1, 1500) > 0)
    {
        const ssize_t len = recv(fd, r, sizeof(r), 0);
        if (len >= 12 && r[0] == q[0] && r[1] == q[1] && (r[3] & 0x0F) == 0)
        {
            const int qd = (r[4] << 8) | r[5], an = (r[6] << 8) | r[7];
            int off = 12;
            for (int i = 0; i < qd && off > 0; ++i)
            {
                off = dns_skip_name(r, (int)len, off);
                if (off > 0)
                    off += 4;
            }
            for (int i = 0; i < an && off > 0 && off < len && found < 0; ++i)
            {
                off = dns_skip_name(r, (int)len, off);
                if (off < 0 || off + 10 > len)
                    break;
                const int type = (r[off] << 8) | r[off + 1];
                const int rdlen = (r[off + 8] << 8) | r[off + 9];
                off += 10;
                if (off + rdlen > len)
                    break;
                if (type == 1 && rdlen == 4) /* A (i CNAME si saltano) */
                {
                    memcpy(&out->s_addr, r + off, 4);
                    found = 0;
                }
                off += rdlen;
            }
        }
    }
    close(fd);
    return found;
}

static int ppnet_resolve(const char *host, struct in_addr *out)
{
    if (inet_pton(AF_INET, host, out) == 1)
        return 0;
    if (!strcmp(host, "localhost"))
    {
        out->s_addr = htonl(INADDR_LOOPBACK);
        return 0;
    }
    const int cached = dns_cache_get(host, out);
    if (cached)
        return cached > 0 ? 0 : -1;
    /* v7.18: il resolver di sistema con pool restava appeso senza limite: non si usa */
    char gw[32] = "";
    const char *servers[4] = {NULL, "1.1.1.1", "8.8.8.8", "9.9.9.9"};
    if (dns_gateway(gw, sizeof(gw)) == 0)
        servers[0] = gw;
    for (unsigned i = 0; i < 4; ++i)
        if (servers[i] && dns_udp_one(servers[i], host, out) == 0)
        {
            dns_cache_put(host, *out, 1);
            pp_log_write("net", __func__, "%s -> risolto via DNS %s", host, servers[i]);
            return 0;
        }
    struct in_addr none;
    none.s_addr = 0;
    dns_cache_put(host, none, 0);
    pp_log_write("net", __func__, "DNS fallito per %s (router %s e DNS pubblici senza risposta)", host,
                 gw[0] ? gw : "?");
    return -1;
}

static int ppnet_port(const char *service, int *port)
{
    *port = 0;
    if (!service || !*service)
        return 0;
    char *end = NULL;
    const long v = strtol(service, &end, 10);
    if (end && *end == 0 && v >= 0 && v <= 65535)
    {
        *port = (int)v;
        return 0;
    }
    if (!strcasecmp(service, "http"))
        *port = 80;
    else if (!strcasecmp(service, "https"))
        *port = 443;
    else if (!strcasecmp(service, "ftp"))
        *port = 21;
    else
        return -1;
    return 0;
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    if (!res)
        return EAI_FAIL;
    *res = NULL;
    if (!node && !service)
        return EAI_NONAME;
    const int fam = hints ? hints->ai_family : AF_UNSPEC;
    if (fam != AF_UNSPEC && fam != AF_INET)
        return EAI_FAMILY; /* solo IPv4, come la rete PS5 */
    int port = 0;
    if (ppnet_port(service, &port) != 0)
        return EAI_SERVICE;
    struct in_addr a;
    if (node)
    {
        if (ppnet_resolve(node, &a) != 0)
            return EAI_NONAME;
    }
    else
        a.s_addr = htonl((hints && (hints->ai_flags & AI_PASSIVE)) ? INADDR_ANY : INADDR_LOOPBACK);
    struct block
    {
        struct addrinfo ai;
        struct sockaddr_in sin;
    } *b = (struct block *)calloc(1, sizeof(*b));
    if (!b)
        return EAI_MEMORY;
    b->sin.sin_len = sizeof(b->sin);
    b->sin.sin_family = AF_INET;
    b->sin.sin_port = htons((uint16_t)port);
    b->sin.sin_addr = a;
    b->ai.ai_family = AF_INET;
    b->ai.ai_socktype = hints && hints->ai_socktype ? hints->ai_socktype : SOCK_STREAM;
    b->ai.ai_protocol = hints ? hints->ai_protocol : 0;
    b->ai.ai_addrlen = sizeof(b->sin);
    b->ai.ai_addr = (struct sockaddr *)&b->sin;
    *res = &b->ai;
    return 0;
}

void freeaddrinfo(struct addrinfo *ai)
{
    while (ai)
    {
        struct addrinfo *next = ai->ai_next;
        free(ai); /* addrinfo e sockaddr_in stanno nello stesso blocco */
        ai = next;
    }
}

const char *gai_strerror(int e)
{
    switch (e)
    {
    case EAI_NONAME:
        return "nome host non risolto";
    case EAI_FAMILY:
        return "famiglia di indirizzi non supportata";
    case EAI_SERVICE:
        return "servizio non supportato";
    case EAI_MEMORY:
        return "memoria esaurita";
    default:
        return "errore di risoluzione";
    }
}

struct hostent *gethostbyname(const char *name)
{
    static struct in_addr addr;
    static char *list[2];
    static struct hostent he;
    if (!name || ppnet_resolve(name, &addr) != 0)
        return NULL;
    list[0] = (char *)&addr;
    list[1] = NULL;
    he.h_name = (char *)name;
    he.h_aliases = NULL;
    he.h_addrtype = AF_INET;
    he.h_length = sizeof(addr);
    he.h_addr_list = list;
    return &he;
}

/* solo forma numerica (nessun DNS inverso): e' cio' che usano curl/libevent/transmission */
int getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, size_t hostlen, char *serv,
                size_t servlen, int flags) /* FreeBSD: lunghezze size_t */
{
    (void)flags;
    if (!sa || sa->sa_family != AF_INET || salen < (socklen_t)sizeof(struct sockaddr_in))
        return EAI_FAMILY;
    const struct sockaddr_in *sin = (const struct sockaddr_in *)sa;
    if (host && hostlen && !inet_ntop(AF_INET, &sin->sin_addr, host, (socklen_t)hostlen))
        return EAI_FAIL;
    if (serv && servlen)
        snprintf(serv, servlen, "%u", (unsigned)ntohs(sin->sin_port));
    return 0;
}

struct servent *getservbyname(const char *name, const char *proto)
{
    static struct servent se;
    static char *noalias[1] = {NULL};
    int port = 0;
    if (!name || ppnet_port(name, &port) != 0 || port == 0)
        return NULL;
    se.s_name = (char *)name;
    se.s_aliases = noalias;
    se.s_port = (int)htons((uint16_t)port);
    se.s_proto = (char *)(proto ? proto : "tcp");
    return &se;
}


/* ------------------------------------------------------------------ v8.43
 * strcasestr and fnmatch: in the SDK they exist only in libScePosixForWebKit (browser process,
 * not initialised in an app -> jump to an invalid address, crash of the browser-check resolve).
 * Defined here so the app does not import them. tools/check_imports.py keeps it that way. */
#include <ctype.h>
char *strcasestr(const char *hay, const char *needle)
{
    if (!hay || !needle) return NULL;
    if (!*needle) return (char *)hay;
    const size_t n = strlen(needle);
    for (; *hay; ++hay)
    {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == n) return (char *)hay;
    }
    return NULL;
}
/* glob match: '*', '?', '[...]' with ranges and '!'/'^'; flag 0x10 (FNM_CASEFOLD) ignores case.
 * Returns 0 on match, 1 (FNM_NOMATCH) otherwise. */
static int pp_fold(int c, int fold) { return fold ? tolower((unsigned char)c) : (unsigned char)c; }
int fnmatch(const char *pat, const char *str, int flags)
{
    const int fold = (flags & 0x10) != 0;
    const char *sp = NULL, *ss = NULL;
    while (*str)
    {
        if (*pat == '*') { sp = ++pat; ss = str; continue; }
        if (*pat == '?') { ++pat; ++str; continue; }
        if (*pat == '[')
        {
            const char *p = pat + 1;
            int neg = 0, ok = 0;
            if (*p == '!' || *p == '^') { neg = 1; ++p; }
            const int c = pp_fold(*str, fold);
            int first = 1;
            while (*p && (first || *p != ']'))
            {
                first = 0;
                int lo = pp_fold(*p, fold), hi = lo;
                if (p[1] == '-' && p[2] && p[2] != ']') { hi = pp_fold(p[2], fold); p += 2; }
                if (c >= lo && c <= hi) ok = 1;
                ++p;
            }
            if (*p == ']' && ok != neg) { pat = p + 1; ++str; continue; }
        }
        else if (*pat && pp_fold(*pat, fold) == pp_fold(*str, fold)) { ++pat; ++str; continue; }
        if (sp) { pat = sp; str = ++ss; continue; }
        return 1;
    }
    while (*pat == '*') ++pat;
    return *pat ? 1 : 0;
}


/* v8.49: getprotobyname, needed by libsmb2 (TCP_NODELAY). Not in any linked library on the PS5. */
#include <netdb.h>
struct protoent *getprotobyname(const char *name)
{
    static struct protoent tcp = {(char *)"tcp", NULL, 6}, udp = {(char *)"udp", NULL, 17};
    if (name && !strcmp(name, "tcp")) return &tcp;
    if (name && !strcmp(name, "udp")) return &udp;
    return NULL;
}


/* v8.52: needed by libnfs, not provided by any linked library on the PS5. The console has no
 * services or users database, so "not found" is the correct answer for both. */
#include <netdb.h>
#include <pwd.h>
struct servent *getservbyport(int port, const char *proto) { (void)port; (void)proto; return NULL; }
struct passwd *getpwnam(const char *name) { (void)name; return NULL; }


/* v8.57: wait4 is referenced by libvncclient's listen mode (not used by PS Play). Only libkernel_sys
 * provides it, and resolving it there added libkernel_sys.sprx to the modules the app needs at start.
 * This shim keeps the module list unchanged. */
#include <sys/types.h>
#include <errno.h>
struct rusage;
pid_t wait4(pid_t pid, int *status, int options, struct rusage *ru)
{ (void)pid; (void)status; (void)options; (void)ru; errno = ECHILD; return -1; }


/* v8.59: the all-zero IPv6 address, as in every libc (IN6ADDR_ANY_INIT). Used by moonlight-common-c/ENet;
 * on the PS5 only libSceNet exports it, which would add libSceNet.sprx to the modules needed at start. */
#include <netinet/in.h>
const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;

/* b51: Cairo (pulled in by the browser's 2D canvas in libppweb) needs mkostemp and tmpfile for its scratch files.
 * The PS5 dynamic libc exports neither; mkstemp is in the static libc but mkostemp (the flags variant) and tmpfile
 * are not resolved. Provide both here, writing under /data (the app's writable root). The canvas does not actually
 * create temp files on this path, but the symbols must resolve for the link. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
/* Our own mkstemp / mkostemp: the libc ones (mktemp.o) call _open / stat / lstat / mkdir, which live in
 * libkernel_sys.sprx - a module PS Play must not add at start. We fill the XXXXXX template ourselves and open with the
 * plain open() PS Play already imports (not libc's _open). */
extern unsigned int arc4random(void);
static int pp_fill_template(char *tmpl)
{
    size_t n = strlen(tmpl);
    if (n < 6) return -1;
    char *x = tmpl + n - 6;
    for (int i = 0; i < 6; ++i) { if (x[i] != 'X') return -1; }
    static const char set[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int i = 0; i < 6; ++i) x[i] = set[arc4random() % (sizeof set - 1)];
    return 0;
}
int mkostemp(char *tmpl, int flags)
{
    for (int tries = 0; tries < 128; ++tries)
    {
        char save[7];
        char *x = tmpl + strlen(tmpl) - 6;
        memcpy(save, x, 6); save[6] = 0;
        if (pp_fill_template(tmpl) != 0) return -1;
        int fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL | (flags & ~(O_RDWR | O_CREAT | O_EXCL)), 0600);
        if (fd >= 0) return fd;
        memcpy(x, save, 6);   /* restore the XXXXXX and try again */
    }
    return -1;
}
int mkstemp(char *tmpl) { return mkostemp(tmpl, 0); }
FILE *tmpfile(void)
{
    /* fopen only (fdopen would pull libkernel_sys.sprx, a module PS Play must not add at start). A unique path under the
     * writable cache, opened w+b then unlinked: the name is gone from the directory but the FILE stays usable until it
     * is closed, exactly as tmpfile() promises. */
    static unsigned long seq = 0;
    char path[80];
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/cache", 0777);
    for (int i = 0; i < 64; ++i)
    {
        snprintf(path, sizeof path, "/data/ps_play/cache/pp_tmp_%d_%lu.tmp", (int)getpid(), seq++ ^ (unsigned long)(uintptr_t)&path);
        FILE *f = fopen(path, "w+bx");   /* "x": fail if it already exists (C11; falls back below if unsupported) */
        if (!f) f = fopen(path, "w+b");
        if (!f) continue;
        unlink(path);
        return f;
    }
    return NULL;
}

/* b51: fontconfig (pulled in by Cairo, itself pulled in by the browser's 2D canvas in libppweb) references fstatfs,
 * which only libkernel_sys.sprx exports - a module PS Play must not add at start. Our canvas feeds Cairo the DejaVu
 * faces directly and never lets fontconfig scan the filesystem, so this is only ever called on a path that is not
 * taken. A stub that reports "not supported" keeps the symbol in libkernel-only territory and the module set unchanged. */
#include <errno.h>
struct statfs;
int fstatfs(int fd, struct statfs *buf)
{
    (void)fd; (void)buf;
    errno = ENOSYS;
    return -1;
}
