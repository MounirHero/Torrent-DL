/*
 * ptdld_dns.c - Torrent & DL's service: which DNS server looks names up (Settings > DNS).
 *
 * Some providers answer "no such site" for torrent trackers and indexers from their own DNS servers. With a public
 * DNS (Cloudflare 1.1.1.1, Google 8.8.8.8, Quad9 9.9.9.9) those names resolve again, which can mean more trackers and
 * so more peers. It does not change how fast data comes once connected.
 *
 * Every name lookup of the service goes through getaddrinfo(): downloads by link, libtransmission's trackers (curl,
 * libevent), the search sources. The link step wraps it (-Wl,--wrap=getaddrinfo): with a server chosen, a name is
 * asked to that server (a small DNS query over UDP, the answer kept for its TTL, up to 10 minutes), then handed to the
 * real getaddrinfo as a numeric address so the result is the system's own. Whatever goes wrong (no answer, a refusal,
 * a name without an IPv4 address) falls back to the system's DNS; a server that keeps not answering is left aside for
 * five minutes.
 */
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

int __real_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);

static volatile int g_dns = 1;   /* 0 = the network's own, 1 = Cloudflare, 2 = Google, 3 = Quad9 */
static const char *kServers[4][2] = {{NULL, NULL}, {"1.1.1.1", "1.0.0.1"}, {"8.8.8.8", "8.8.4.4"}, {"9.9.9.9", "149.112.112.112"}};
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static int g_fails;
static time_t g_off_until;

#define CACHE_N 64
static struct { char name[256]; struct in_addr ip; time_t until; } g_cache[CACHE_N];
static int g_cache_next;

void ptdl_dns_set(int which)
{
    pthread_mutex_lock(&g_mx);
    g_dns = which < 0 || which > 3 ? 0 : which;
    g_fails = 0; g_off_until = 0;
    memset(g_cache, 0, sizeof g_cache);
    pthread_mutex_unlock(&g_mx);
}
int ptdl_dns_get(void) { return g_dns; }

/* one A query to server; 0 and *ip (and *ttl) when it answered with an address */
static int dns_query(const char *server, const char *name, struct in_addr *ip, unsigned *ttl)
{
    unsigned char q[300], r[1500];
    size_t ql = 12;
    const unsigned short id = (unsigned short)(rand() ^ (int)time(NULL));
    memset(q, 0, 12);
    q[0] = (unsigned char)(id >> 8); q[1] = (unsigned char)id; q[2] = 0x01; q[5] = 1;   /* recursion desired, 1 question */
    for (const char *l = name; *l; )
    {
        const char *dot = strchr(l, '.');
        const size_t n = dot ? (size_t)(dot - l) : strlen(l);
        if (n == 0 || n > 63 || ql + n + 6 > sizeof q) return -1;
        q[ql++] = (unsigned char)n; memcpy(q + ql, l, n); ql += n;
        l = dot ? dot + 1 : l + n;
    }
    q[ql++] = 0; q[ql++] = 0; q[ql++] = 1; q[ql++] = 0; q[ql++] = 1;   /* A, IN */
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(53);
    if (inet_pton(AF_INET, server, &a.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0), rc = -1;
    if (fd < 0) return -1;
    if (sendto(fd, q, ql, 0, (struct sockaddr *)&a, sizeof a) == (ssize_t)ql)
    {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 1500) > 0)
        {
            const ssize_t n = recv(fd, r, sizeof r, 0);
            if (n > 12 && r[0] == q[0] && r[1] == q[1] && (r[3] & 0x0F) == 0)
            {
                int an = r[6] << 8 | r[7];
                size_t o = ql;   /* the question comes back as it was asked */
                while (an-- > 0 && o < (size_t)n)
                {
                    while (o < (size_t)n && r[o] && (r[o] & 0xC0) != 0xC0) o += (size_t)r[o] + 1;   /* the name */
                    o += o < (size_t)n && r[o] ? 2 : 1;
                    if (o + 10 > (size_t)n) break;
                    const int type = r[o] << 8 | r[o + 1];
                    const unsigned t = (unsigned)r[o + 4] << 24 | (unsigned)r[o + 5] << 16 | (unsigned)r[o + 6] << 8 | r[o + 7];
                    const int len = r[o + 8] << 8 | r[o + 9];
                    o += 10;
                    if (type == 1 && len == 4 && o + 4 <= (size_t)n) { memcpy(ip, r + o, 4); *ttl = t; rc = 0; break; }
                    o += (size_t)len;   /* a CNAME on the way: the address comes after it */
                }
            }
        }
    }
    close(fd);
    return rc;
}

/* name -> an IPv4 address from the chosen server (or the cache). 0 = found */
static int lookup(const char *name, struct in_addr *ip)
{
    const time_t now = time(NULL);
    int which;
    pthread_mutex_lock(&g_mx);
    which = g_dns;
    if (which <= 0 || now < g_off_until) { pthread_mutex_unlock(&g_mx); return -1; }
    for (int i = 0; i < CACHE_N; ++i)
        if (g_cache[i].until > now && !strcasecmp(g_cache[i].name, name)) { *ip = g_cache[i].ip; pthread_mutex_unlock(&g_mx); return 0; }
    pthread_mutex_unlock(&g_mx);
    unsigned ttl = 300;
    int rc = dns_query(kServers[which][0], name, ip, &ttl);
    if (rc != 0) rc = dns_query(kServers[which][1], name, ip, &ttl);
    pthread_mutex_lock(&g_mx);
    if (rc == 0)
    {
        g_fails = 0;
        snprintf(g_cache[g_cache_next].name, sizeof g_cache[0].name, "%s", name);
        g_cache[g_cache_next].ip = *ip;
        g_cache[g_cache_next].until = now + (ttl < 30 ? 30 : ttl > 600 ? 600 : (time_t)ttl);
        g_cache_next = (g_cache_next + 1) % CACHE_N;
    }
    else if (++g_fails >= 3) { g_off_until = now + 300; g_fails = 0; }   /* not answering: the network's own for a while */
    pthread_mutex_unlock(&g_mx);
    return rc;
}

int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    struct in_addr ip;
    if (!node || !*node || g_dns <= 0 || !strchr(node, '.') || strchr(node, ':') || inet_pton(AF_INET, node, &ip) == 1 ||
        (hints && (hints->ai_family == AF_INET6 || (hints->ai_flags & AI_NUMERICHOST))))
        return __real_getaddrinfo(node, service, hints, res);
    if (lookup(node, &ip) != 0) return __real_getaddrinfo(node, service, hints, res);
    char num[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &ip, num, sizeof num);
    struct addrinfo h;
    memset(&h, 0, sizeof h);
    if (hints) h = *hints;
    h.ai_family = AF_INET;
    h.ai_flags = (h.ai_flags & ~AI_CANONNAME) | AI_NUMERICHOST;
    const int rc = __real_getaddrinfo(num, service, &h, res);
    return rc == 0 ? 0 : __real_getaddrinfo(node, service, hints, res);
}
