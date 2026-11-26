/*
 * ptdld_portmap.c - Torrent & DL's service: opens the torrent port on the router (UPnP IGD, or NAT-PMP).
 *
 * Behind a router the other peers cannot reach the PS5: only the peers it connects to itself take part, which is
 * about half of the swarm. Most home routers open a port when a device on the network asks: UPnP (an SSDP search on
 * the local network, the router's description, a SOAP "AddPortMapping" for TCP and UDP) or NAT-PMP (two small UDP
 * messages to the router on port 5351). The port is asked again every half hour and whenever the console's address
 * changes (a router that restarted forgets it). Nothing here is needed for downloads to work: if the router answers
 * neither, torrents go on as before, with the outgoing connections only.
 *
 * ptdl_portmap_start(port) starts it; ptdl_portmap_status() says how it went, for the app (PORTMAP) and the log.
 */
#include <arpa/inet.h>
#include <errno.h>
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

void ppdl_log(const char *fmt, ...);

static int g_port;
static char g_status[160] = "Router: not asked yet";
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

static void set_status(const char *s)
{
    pthread_mutex_lock(&g_mx);
    snprintf(g_status, sizeof g_status, "%s", s);
    pthread_mutex_unlock(&g_mx);
}
void ptdl_portmap_status(char *out, size_t cap)
{
    pthread_mutex_lock(&g_mx);
    snprintf(out, cap, "%s", g_status);
    pthread_mutex_unlock(&g_mx);
}

/* this console's address on the local network (the route a UDP "connect" picks; nothing is sent) */
static int my_ip(struct in_addr *out)
{
    struct sockaddr_in a, me;
    socklen_t ml = sizeof me;
    int fd = socket(AF_INET, SOCK_DGRAM, 0), ok = 0;
    if (fd < 0) return 0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(53); a.sin_addr.s_addr = htonl(0x08080808u);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(fd, (struct sockaddr *)&me, &ml) == 0 && me.sin_addr.s_addr)
    { *out = me.sin_addr; ok = 1; }
    close(fd);
    return ok;
}

/* ---- NAT-PMP (RFC 6886) ------------------------------------------------------------------------------------------- */
/* op 1 = UDP, 2 = TCP; 0 = mapped */
static int natpmp_map(struct in_addr gw, int op, int port, int lifetime)
{
    unsigned char q[12] = {0, (unsigned char)op, 0, 0, (unsigned char)(port >> 8), (unsigned char)port,
                           (unsigned char)(port >> 8), (unsigned char)port,
                           (unsigned char)(lifetime >> 24), (unsigned char)(lifetime >> 16), (unsigned char)(lifetime >> 8), (unsigned char)lifetime};
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_DGRAM, 0), rc = -1;
    if (fd < 0) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(5351); a.sin_addr = gw;
    for (int wait = 250; wait <= 1000 && rc < 0; wait *= 2)
    {
        if (sendto(fd, q, sizeof q, 0, (struct sockaddr *)&a, sizeof a) != (ssize_t)sizeof q) break;
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, wait) <= 0) continue;
        unsigned char r[16];
        ssize_t n = recv(fd, r, sizeof r, 0);
        if (n >= 16 && r[0] == 0 && r[1] == 128 + op) rc = (r[2] << 8 | r[3]) == 0 ? 0 : -2;
    }
    close(fd);
    return rc;
}

/* ---- UPnP IGD ---------------------------------------------------------------------------------------------------- */
/* a plain HTTP request to the router; the answer (headers and body) in out. The status code, or -1. */
static int http_local(const char *host, int port, const char *req, size_t reqlen, char *out, size_t cap)
{
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_STREAM, 0), status = -1;
    size_t got = 0;
    if (fd < 0) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) { close(fd); return -1; }
    struct timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0 && send(fd, req, reqlen, 0) == (ssize_t)reqlen)
    {
        ssize_t n;
        while (got + 1 < cap && (n = recv(fd, out + got, cap - 1 - got, 0)) > 0) got += (size_t)n;
        out[got] = 0;
        if (got > 12) sscanf(out, "HTTP/%*s %d", &status);
    }
    close(fd);
    return status;
}
/* "http://192.168.1.1:5000/desc.xml" -> host, port, path */
static int split_url(const char *url, char *host, size_t hc, int *port, char *path, size_t pc)
{
    if (strncasecmp(url, "http://", 7)) return -1;
    const char *h = url + 7, *sl = strchr(h, '/'), *co = strchr(h, ':');
    size_t hl = sl ? (size_t)(sl - h) : strlen(h);
    *port = 80;
    if (co && (!sl || co < sl)) { *port = atoi(co + 1); hl = (size_t)(co - h); }
    if (hl == 0 || hl >= hc) return -1;
    memcpy(host, h, hl); host[hl] = 0;
    snprintf(path, pc, "%s", sl ? sl : "/");
    return 0;
}
/* the text of <tag>...</tag> at or after p, before end */
static int xml_tag(const char *p, const char *end, const char *tag, char *out, size_t cap)
{
    char open[64], close_[64];
    snprintf(open, sizeof open, "<%s>", tag); snprintf(close_, sizeof close_, "</%s>", tag);
    const char *a = strstr(p, open);
    if (!a || (end && a >= end)) return 0;
    a += strlen(open);
    const char *b = strstr(a, close_);
    if (!b || (end && b > end) || (size_t)(b - a) >= cap) return 0;
    memcpy(out, a, (size_t)(b - a)); out[b - a] = 0;
    while (*out == ' ' || *out == '\n' || *out == '\r' || *out == '\t') memmove(out, out + 1, strlen(out));
    return 1;
}

typedef struct { char host[64]; int port; char path[256]; char type[128]; } igd_t;

/* SSDP search, then the description of the first router that answers: its WAN connection service. 1 = found */
static int upnp_find(igd_t *igd, struct in_addr *gw_out)
{
    static const char *kSt[] = {"urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:service:WANIPConnection:1",
                                "urn:schemas-upnp-org:device:InternetGatewayDevice:2"};
    int fd = socket(AF_INET, SOCK_DGRAM, 0), found = 0;
    if (fd < 0) return 0;
    unsigned char ttl = 2;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in m;
    memset(&m, 0, sizeof m);
    m.sin_family = AF_INET; m.sin_port = htons(1900); m.sin_addr.s_addr = inet_addr("239.255.255.250");
    for (int i = 0; i < 3; ++i)
    {
        char q[300];
        int n = snprintf(q, sizeof q, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: %s\r\n\r\n", kSt[i]);
        sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&m, sizeof m);
    }
    char loc[300] = "";
    const time_t until = time(NULL) + 3;
    while (!loc[0] && time(NULL) <= until)
    {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 500) <= 0) continue;
        char r[1500];
        struct sockaddr_in from; socklen_t fl = sizeof from;
        ssize_t n = recvfrom(fd, r, sizeof r - 1, 0, (struct sockaddr *)&from, &fl);
        if (n <= 0) continue;
        r[n] = 0;
        for (char *l = r; l && *l; )
        {
            char *nl = strstr(l, "\r\n");
            if (nl) *nl = 0;
            if (!strncasecmp(l, "LOCATION:", 9)) { const char *v = l + 9; while (*v == ' ') v++; snprintf(loc, sizeof loc, "%s", v); *gw_out = from.sin_addr; }
            l = nl ? nl + 2 : NULL;
        }
    }
    close(fd);
    if (!loc[0]) return 0;
    char host[64], path[256];
    int port;
    if (split_url(loc, host, sizeof host, &port, path, sizeof path)) return 0;
    char req[512], *xml = malloc(65536);
    if (!xml) return 0;
    int rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, host, port);
    if (http_local(host, port, req, (size_t)rl, xml, 65536) == 200)
    {
        static const char *kSvc[] = {"urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1",
                                     "urn:schemas-upnp-org:service:WANPPPConnection:1"};
        for (int i = 0; i < 3 && !found; ++i)
        {
            const char *t = strstr(xml, kSvc[i]);
            if (!t) continue;
            const char *end = strstr(t, "</service>");
            char ctl[256];
            if (!xml_tag(t, end, "controlURL", ctl, sizeof ctl)) continue;
            snprintf(igd->type, sizeof igd->type, "%s", kSvc[i]);
            if (!strncasecmp(ctl, "http://", 7)) { if (split_url(ctl, igd->host, sizeof igd->host, &igd->port, igd->path, sizeof igd->path)) continue; }
            else { snprintf(igd->host, sizeof igd->host, "%s", host); igd->port = port; snprintf(igd->path, sizeof igd->path, "%s%s", ctl[0] == '/' ? "" : "/", ctl); }
            found = 1;
        }
    }
    free(xml);
    return found;
}
static int upnp_map(const igd_t *igd, const char *proto, int port, const char *me)
{
    char body[1200], req[1800], *ans = malloc(8192);
    if (!ans) return -1;
    int bl = snprintf(body, sizeof body,
        "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:AddPortMapping xmlns:u=\"%s\"><NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>%s</NewProtocol>"
        "<NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
        "<NewPortMappingDescription>Torrent DL</NewPortMappingDescription><NewLeaseDuration>0</NewLeaseDuration></u:AddPortMapping></s:Body></s:Envelope>\r\n",
        igd->type, port, proto, port, me);
    int rl = snprintf(req, sizeof req, "POST %s HTTP/1.1\r\nHost: %s:%d\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                      "SOAPAction: \"%s#AddPortMapping\"\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
                      igd->path, igd->host, igd->port, igd->type, bl, body);
    const int st = http_local(igd->host, igd->port, req, (size_t)rl, ans, 8192);
    if (st != 200)
    {
        char code[16] = "";
        xml_tag(ans, NULL, "errorCode", code, sizeof code);
        ppdl_log("portmap: UPnP %s %d refused (HTTP %d%s%s)", proto, port, st, code[0] ? ", error " : "", code);
    }
    free(ans);
    return st == 200 ? 0 : -1;
}

/* one round: NAT-PMP first (two short messages), else UPnP. Returns 1 when the port is open on the router. */
static int portmap_once(void)
{
    struct in_addr me, gw;
    char mes[32], gws[32], st[160];
    if (!my_ip(&me)) { set_status("Router: no network"); return 0; }
    inet_ntop(AF_INET, &me, mes, sizeof mes);
    igd_t igd;
    memset(&igd, 0, sizeof igd);
    gw.s_addr = 0;
    const int have_igd = upnp_find(&igd, &gw);
    /* NAT-PMP goes to the router: the one that answered the search, else the usual .1 of this network */
    if (!gw.s_addr) gw.s_addr = (me.s_addr & htonl(0xFFFFFF00u)) | htonl(1);
    inet_ntop(AF_INET, &gw, gws, sizeof gws);
    if (natpmp_map(gw, 2, g_port, 7200) == 0 && natpmp_map(gw, 1, g_port, 7200) == 0)
    {
        snprintf(st, sizeof st, "Router: port %d open (NAT-PMP)", g_port);
        set_status(st); ppdl_log("portmap: %s via %s for %s", st, gws, mes);
        return 1;
    }
    if (have_igd && upnp_map(&igd, "TCP", g_port, mes) == 0)
    {
        const int udp = upnp_map(&igd, "UDP", g_port, mes) == 0;
        snprintf(st, sizeof st, "Router: port %d open (UPnP%s)", g_port, udp ? "" : ", TCP only");
        set_status(st); ppdl_log("portmap: %s via %s:%d for %s", st, igd.host, igd.port, mes);
        return 1;
    }
    snprintf(st, sizeof st, have_igd ? "Router: it refused to open port %d (UPnP)" : "Router: port %d not opened (no UPnP or NAT-PMP answer)", g_port);
    set_status(st); ppdl_log("portmap: %s", st);
    return 0;
}

static void *portmap_main(void *arg)
{
    (void)arg;
    sleep(5);   /* the service first */
    struct in_addr last; last.s_addr = 0;
    time_t next = 0;
    for (;;)
    {
        struct in_addr now; now.s_addr = 0;
        my_ip(&now);
        if (time(NULL) >= next || now.s_addr != last.s_addr)
        {
            const int ok = now.s_addr ? portmap_once() : 0;
            if (!now.s_addr) set_status("Router: no network");
            last = now;
            next = time(NULL) + (ok ? 1800 : 600);   /* again in half an hour; sooner when it did not work */
        }
        sleep(20);
    }
    return NULL;
}

void ptdl_portmap_start(int port)
{
    pthread_t t;
    g_port = port;
    if (pthread_create(&t, NULL, portmap_main, NULL) == 0) pthread_detach(t);
}
