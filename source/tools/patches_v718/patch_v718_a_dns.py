# v7.18: DNS senza attese infinite (log console v7.17: dopo la v7.17 nessuna richiesta di rete
# termina piu', ne' riuscita ne' fallita; le pagine si impallano).
# Con il pool di memoria sceNetResolverStartNtoa non fallisce piu' subito ma resta in attesa
# senza limite. Il resolver di sistema non si usa piu': solo il client UDP (provato sul PC),
# con attesa limitata da poll() (non da SO_RCVTIMEO), server: gateway della rete locale
# (router di casa, x.x.x.1), poi 1.1.1.1, 8.8.8.8, 9.9.9.9; 1,5 s ciascuno.
# Cache: nomi risolti 5 minuti, fallimenti 30 secondi (un host morto non rallenta tutto).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/ppcore_shims.c')
s = io.open(p, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:60], s.count(old))
    s = s.replace(old, new)

# cache con esito (ok / fallito)
rep('''    struct in_addr a;
    time_t until;
} g_dns_cache[64];''', '''    struct in_addr a;
    time_t until;
    int ok; /* v7.18: anche i fallimenti (30 s) */
} g_dns_cache[64];''')
rep('''static int dns_cache_get(const char *host, struct in_addr *out)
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
}''', '''/* 1 = risolto (out valido), -1 = fallito di recente, 0 = non in cache */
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
}''')

# attesa con poll
rep('''    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));''', '''    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); /* v7.18: attesa con poll */''')
rep('''    if (sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&sa, sizeof(sa)) == n)
    {
        const ssize_t len = recv(fd, r, sizeof(r), 0);''', '''    struct pollfd pfd = {fd, POLLIN, 0};
    if (sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&sa, sizeof(sa)) == n && poll(&pfd, 1, 1500) > 0)
    {
        const ssize_t len = recv(fd, r, sizeof(r), 0);''')

# risoluzione: niente resolver di sistema
rep('''    if (dns_cache_get(host, out))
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
    return -1;''', '''    const int cached = dns_cache_get(host, out);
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
    return -1;''')
rep('''static int g_dns_pool = -1;
''', '')
# dns_system non piu' usata: rimossa
a = s.find('static int dns_system(const char *host, struct in_addr *out, int *rc_out)')
b = s.find('/* salta un nome DNS')
assert a > 0 and b > a
s = s[:a] + s[b:]
rep('''#include <pthread.h>
#include <sys/sysctl.h>''', '''#include <poll.h>
#include <pthread.h>
#include <sys/sysctl.h>''')
io.open(p, 'w', encoding='utf-8').write(s)

# lock TLS: la connessione prima del lock (una rete lenta non blocca le altre richieste)
t = os.path.join(ROOT, 'src/psplay/tls.hpp')
ts = io.open(t, encoding='utf-8').read()
old1 = '''    static pthread_mutex_t kTlsMu = PTHREAD_MUTEX_INITIALIZER;
    const std::uint64_t tw = ::psplay::log::now_ms();'''
new1 = '''    static pthread_mutex_t kTlsMu = PTHREAD_MUTEX_INITIALIZER;
    // v7.18: DNS e connessione FUORI dal lock (prima una rete lenta bloccava ogni HTTPS)
    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    const std::uint64_t tw = ::psplay::log::now_ms();'''
old2 = '''    body.clear();
    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    int tls_stage = 0;'''
new2 = '''    body.clear();
    int tls_stage = 0;'''
assert ts.count(old1) == 1 and ts.count(old2) == 1
ts = ts.replace(old1, new1).replace(old2, new2)
io.open(t, 'w', encoding='utf-8').write(ts)
print('patch_v718_a_dns: ok')
