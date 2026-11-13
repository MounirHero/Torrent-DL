# v7.17: DNS ed entropia (log console v7.16)
#  - DNS: ogni risoluzione falliva in 0 ms ("dns: host (8)") -> Stremio, IPTV, loghi, torrent,
#    catalogo payload senza rete. sceNetResolverCreate vuole un pool di memoria di rete
#    (sceNetPoolCreate): con memid 0 fallisce. Ora: pool creato una volta, e se il resolver
#    di sistema fallisce comunque, client DNS UDP minimale (query A, RFC 1035) verso
#    1.1.1.1 / 8.8.8.8 / 9.9.9.9. Cache di 64 nomi per 5 minuti. Ogni fallimento va nel log
#    con il codice del resolver.
#  - entropia: arc4random_buf chiamava abort() se sceRandomGetRandomNumber falliva; sulla
#    PS5 abort e' un'istruzione illegale -> SIGILL aprendo uno stream HTTPS con ffmpeg
#    (crash.log v7.16). Ora: sceRandom -> sysctl KERN_ARND (kernel) -> /dev/urandom; mai abort.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/ppcore_shims.c')
s = io.open(p, encoding='utf-8').read()

def cut(start, end, new):
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:50], s.count(start), end[:50], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]

cut('''int sceNetResolverCreate(const char *name, int memid, int flags);''', '''uint32_t arc4random(void)''',
r'''int sceNetResolverCreate(const char *name, int memid, int flags);
int sceNetResolverStartNtoa(int rid, const char *hostname, struct in_addr *addr, int timeout, int retry,
                            int flags);
int sceNetResolverDestroy(int rid);
int sceNetPoolCreate(const char *name, int size, int flags);
int sceRandomGetRandomNumber(void *buf, size_t size);
void pp_log_write(const char *tag, const char *func, const char *fmt, ...);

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
        const size_t k = n > 64 ? 64 : n; /* sceRandom: massimo 64 byte per chiamata */
        int rc = sceRandomGetRandomNumber(p, k);
        if (rc != 0 && random_kernel(p, k) != 0)
        {
            FILE *f = fopen("/dev/urandom", "rb");
            const int ok = f && fread(p, 1, k, f) == k;
            if (f)
                fclose(f);
            if (!ok && !warned)
            {
                warned = 1;
                pp_log_write("net", __func__, "nessuna fonte di entropia disponibile (sceRandom rc=%d)", rc);
            }
            /* mai abort(): sulla PS5 e' SIGILL e chiude l'app */
        }
        p += k;
        n -= k;
    }
}
''')

cut('''static int ppnet_resolve(const char *host, struct in_addr *out)''', '''static int ppnet_port(const char *service, int *port)''',
r'''/* ---- DNS: resolver di sistema con pool, poi client UDP, con cache ---- */
static pthread_mutex_t g_dns_mx = PTHREAD_MUTEX_INITIALIZER;
static int g_dns_pool = -1;
static struct
{
    char host[128];
    struct in_addr a;
    time_t until;
} g_dns_cache[64];
static unsigned g_dns_next;

static int dns_cache_get(const char *host, struct in_addr *out)
{
    const time_t now = time(NULL);
    int hit = 0;
    pthread_mutex_lock(&g_dns_mx);
    for (unsigned i = 0; i < 64 && !hit; ++i)
        if (g_dns_cache[i].until > now && !strcasecmp(g_dns_cache[i].host, host))
        {
            *out = g_dns_cache[i].a;
            hit = 1;
        }
    pthread_mutex_unlock(&g_dns_mx);
    return hit;
}
static void dns_cache_put(const char *host, struct in_addr a)
{
    pthread_mutex_lock(&g_dns_mx);
    unsigned i = g_dns_next++ % 64;
    snprintf(g_dns_cache[i].host, sizeof(g_dns_cache[i].host), "%s", host);
    g_dns_cache[i].a = a;
    g_dns_cache[i].until = time(NULL) + 300;
    pthread_mutex_unlock(&g_dns_mx);
}

static int dns_system(const char *host, struct in_addr *out, int *rc_out)
{
    pthread_mutex_lock(&g_dns_mx);
    if (g_dns_pool < 0)
        g_dns_pool = sceNetPoolCreate("psplay_dns", 16 * 1024, 0);
    const int pool = g_dns_pool;
    pthread_mutex_unlock(&g_dns_mx);
    if (pool < 0)
    {
        *rc_out = pool;
        return -1;
    }
    const int rid = sceNetResolverCreate("psplay_dns", pool, 0);
    if (rid < 0)
    {
        *rc_out = rid;
        return -1;
    }
    const int rc = sceNetResolverStartNtoa(rid, host, out, 0, 0, 0);
    sceNetResolverDestroy(rid);
    *rc_out = rc;
    return rc < 0 ? -1 : 0;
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
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    inet_pton(AF_INET, server, &sa.sin_addr);
    int found = -1;
    if (sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&sa, sizeof(sa)) == n)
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
    if (dns_cache_get(host, out))
        return 0;
    int sys_rc = 0;
    if (dns_system(host, out, &sys_rc) == 0)
    {
        dns_cache_put(host, *out);
        return 0;
    }
    static const char *kServers[] = {"1.1.1.1", "8.8.8.8", "9.9.9.9"};
    for (unsigned i = 0; i < 3; ++i)
        if (dns_udp_one(kServers[i], host, out) == 0)
        {
            dns_cache_put(host, *out);
            pp_log_write("net", __func__, "%s risolto via DNS %s (resolver di sistema rc=0x%x)", host,
                         kServers[i], (unsigned)sys_rc);
            return 0;
        }
    pp_log_write("net", __func__, "DNS fallito per %s (resolver di sistema rc=0x%x, DNS pubblici senza risposta)",
                 host, (unsigned)sys_rc);
    return -1;
}

''')
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v717_a_dns_random: ok')
