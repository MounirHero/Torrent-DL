// miracast.c - the Miracast receiver of ppcast, over the EXISTING network (no Wi-Fi Direct), for PS Play (b97).
//
// Two published ways a source finds a receiver on the LAN instead of over Wi-Fi Direct use the same mDNS service type:
//   * Wi-Fi Display R2 "infrastructure" discovery (Wi-Fi Alliance): the primary sink is "_display._tcp";
//   * Microsoft MS-MICE ("Miracast over Infrastructure", Windows): "<name>._display._tcp.local" on TCP 7250, TXT
//     container_id=<GUID>; the source connects to :7250 and sends SOURCE_READY (its RTSP port), then the sink connects to
//     that RTSP port. (Windows also wants a Wi-Fi Direct IE first, which a LAN-only receiver cannot send.)
// This receiver advertises "PS5 (PS Play)" both ways and logs every device that LOOKS for _display._tcp: the log tells
// whether a phone searches the LAN at all, even when no session follows.
//
// Session (the Wi-Fi Display RTSP exchange, sink side): M1 OPTIONS from the source is answered, M2 OPTIONS sent, M3
// GET_PARAMETER answered with what PS Play plays (H.264 up to 1080p60, LPCM 48 kHz), M4 SET_PARAMETER accepted, M5 the
// SETUP trigger -> M6 SETUP, M7 PLAY, M16 keep-alives answered, a TEARDOWN trigger ends it. A connection on :7250 that
// starts with RTSP text (an R2 source) runs the same exchange on that socket.
// Media: RTP over UDP 19000 carrying MPEG-TS: the H.264 goes to PS Play as Annex B on 127.0.0.1:2158 (from a key frame;
// wfd_idr_request asks the source for one), the LPCM (big-endian, 4-byte private header) as PCM s16le 48 kHz stereo on
// :2160; the state lines go to PS Play's :2159 (READY / SEEN <ip> / CONNECTING <name> / CODEC h264 <w>x<h> / BYE / ERROR).
// Not yet: UIBC (the DualSense as the phone's mouse), HDCP (protected video stays black), AAC audio.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* memmem on glibc (the host tests); the PS5 libc has it anyway */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define MC_SINK_PORT 7250   /* MS-MICE / R2: the sink's TCP port (the _display._tcp SRV) */
#define MC_RTP_PORT 19000   /* our RTP port (wfd_client_rtp_ports) */
#define PP_MC_VIDEO 2158    /* H.264 Annex B to PS Play (we listen) */
#define PP_MC_STATE 2159    /* state lines to PS Play (PS Play listens) */
#define PP_MC_AUDIO 2160    /* PCM s16le 48 kHz stereo to PS Play (we listen) */

volatile int g_mc_enabled = 0;           /* main.c: "MIRACAST ON" / "MIRACAST OFF" from PS Play */
volatile int g_mc_end = 0;               /* main.c: "MIRACAST END" - PS Play closed the player: end this session */
static volatile int *g_run;
static char g_name[64] = "PS5 (PS Play)";   /* b100: Settings > Receivers > name (pp_load_net_name) */
/* b100: the name on the network from PS Play's Settings (/data/ps_play/config/net_name.txt), else "PS5 (PS Play)" */
static void pp_load_net_name(char *dst, size_t cap)
{
    snprintf(dst, cap, "%s", "PS5 (PS Play)");
    FILE *f = fopen("/data/ps_play/config/net_name.txt", "rb");
    if (!f) return;
    char b[128] = {0};
    if (fgets(b, sizeof b, f)) {
        size_t n = 0;
        for (const char *p = b; *p && n + 1 < cap && n < 40; ++p)
            if ((unsigned char)*p >= 32 && *p != '<' && *p != '>' && *p != '&' && *p != '"') dst[n++] = *p;
        while (n > 0 && dst[n - 1] == ' ') --n;
        if (n > 0) dst[n] = 0; else snprintf(dst, cap, "%s", "PS5 (PS Play)");
    }
    fclose(f);
}

static uint32_t g_ip;                    /* network order */
static char g_host[48], g_guid[40];

static void mlog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "miracast: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}
static int running(void) { return g_run && *g_run; }
static uint64_t now_ms(void) { struct timeval tv; gettimeofday(&tv, NULL); return (uint64_t)tv.tv_sec * 1000u + (uint64_t)tv.tv_usec / 1000u; }

// one line to PS Play's state port (PS Play listens; a short connection per line, like chromecast.c)
static void pp_state(const char *fmt, ...)
{
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line - 2, fmt, ap);
    va_end(ap);
    strcat(line, "\n");
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(PP_MC_STATE); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval tv = {1, 0};
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) send(s, line, strlen(line), MSG_NOSIGNAL);
    close(s);
}

// ---------------------------------------------------------------- a growing byte buffer
typedef struct { uint8_t *p; size_t n, cap; } mbuf_t;
static void mb_put(mbuf_t *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { size_t c = b->cap ? b->cap : 4096; while (c < b->n + n) c *= 2; uint8_t *q = (uint8_t *)realloc(b->p, c); if (!q) return; b->p = q; b->cap = c; }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void mb_free(mbuf_t *b) { free(b->p); b->p = NULL; b->n = b->cap = 0; }

// ---------------------------------------------------------------- mDNS: "PS5 (PS Play)._display._tcp.local" -> :7250
static void dn(mbuf_t *b, const char *name)   /* "a.b.local" -> [1]a[1]b[5]local[0] (the instance has no dot) */
{
    const char *p = name;
    while (*p) { const char *d = strchr(p, '.'); size_t l = d ? (size_t)(d - p) : strlen(p); uint8_t n = (uint8_t)l; mb_put(b, &n, 1); mb_put(b, p, l); if (!d) break; p = d + 1; }
    uint8_t z = 0; mb_put(b, &z, 1);
}
static void w16(mbuf_t *b, uint16_t v) { uint8_t t[2] = {(uint8_t)(v >> 8), (uint8_t)v}; mb_put(b, t, 2); }
static void w32(mbuf_t *b, uint32_t v) { uint8_t t[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; mb_put(b, t, 4); }
static void mdns_reply(mbuf_t *b)
{
    w16(b, 0); w16(b, 0x8400);                       /* id 0, response, authoritative */
    w16(b, 0); w16(b, 4); w16(b, 0); w16(b, 0);      /* 4 answers */
    uint8_t inst[80]; size_t il = strlen(g_name);
    /* the instance label carries spaces and parentheses: one label, written by hand */
    inst[0] = (uint8_t)il; memcpy(inst + 1, g_name, il);
    mbuf_t full = {0}; mb_put(&full, inst, il + 1); dn(&full, "_display._tcp.local");
    /* PTR _display._tcp.local -> instance */
    dn(b, "_display._tcp.local"); w16(b, 12); w16(b, 1); w32(b, 120); w16(b, (uint16_t)full.n); mb_put(b, full.p, full.n);
    /* SRV instance -> host:7250 */
    mb_put(b, full.p, full.n); w16(b, 33); w16(b, 0x8001); w32(b, 120);
    { mbuf_t t = {0}; w16(&t, 0); w16(&t, 0); w16(&t, MC_SINK_PORT); dn(&t, g_host); w16(b, (uint16_t)t.n); mb_put(b, t.p, t.n); mb_free(&t); }
    /* TXT container_id={GUID} (MS-MICE) */
    mb_put(b, full.p, full.n); w16(b, 16); w16(b, 0x8001); w32(b, 120);
    { char kv[80]; snprintf(kv, sizeof kv, "container_id=%s", g_guid); uint8_t l = (uint8_t)strlen(kv); w16(b, (uint16_t)(l + 1)); mb_put(b, &l, 1); mb_put(b, kv, l); }
    /* A host -> our IP */
    dn(b, g_host); w16(b, 1); w16(b, 0x8001); w32(b, 120); w16(b, 4); w32(b, ntohl(g_ip));
    mb_free(&full);
}
static int local_ip(uint32_t *ip)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_addr.s_addr = inet_addr("8.8.8.8"); a.sin_port = htons(53);
    connect(s, (struct sockaddr *)&a, sizeof a);
    socklen_t sl = sizeof a; getsockname(s, (struct sockaddr *)&a, &sl); close(s);
    *ip = a.sin_addr.s_addr;
    return *ip != 0;
}
static void *mdns_thread(void *arg)
{
    (void)arg;
    int s = socket(AF_INET, SOCK_DGRAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);   /* 5353 is shared with AirPlay's and Chromecast's responders */
#endif
    struct sockaddr_in la; memset(&la, 0, sizeof la);
    la.sin_family = AF_INET; la.sin_port = htons(5353); la.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&la, sizeof la) != 0) mlog("mDNS: bind 5353 failed (errno %d): announcing only", errno);
    struct ip_mreq mr; mr.imr_multiaddr.s_addr = inet_addr("224.0.0.251"); mr.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof mr);
    struct sockaddr_in mc; memset(&mc, 0, sizeof mc);
    mc.sin_family = AF_INET; mc.sin_port = htons(5353); mc.sin_addr.s_addr = inet_addr("224.0.0.251");
    mbuf_t reply = {0};
    mdns_reply(&reply);
    uint64_t last_ann = 0;
    int was_on = 0;
    struct { uint32_t ip; uint64_t t; } seen[16];
    memset(seen, 0, sizeof seen);
    while (running())
    {
        const int on = g_mc_enabled;
        if (on && !was_on) { for (int i = 0; i < 3; ++i) { sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc); usleep(200000); } last_ann = now_ms(); mlog("advertising \"%s\" as _display._tcp on :%d", g_name, MC_SINK_PORT); }
        was_on = on;
        fd_set set; FD_ZERO(&set); FD_SET(s, &set);
        struct timeval tv = {1, 0};
        if (select(s + 1, &set, NULL, NULL, &tv) > 0)
        {
            uint8_t q[2048];
            struct sockaddr_in from; socklen_t fl = sizeof from;
            const int n = (int)recvfrom(s, q, sizeof q, 0, (struct sockaddr *)&from, &fl);
            /* a query (QR bit clear) that names _display or displaysrc: someone looks for a Miracast receiver */
            if (n > 12 && !(q[2] & 0x80) && (memmem(q, (size_t)n, "\x08_display", 9) || memmem(q, (size_t)n, "displaysrc", 10)))
            {
                const uint32_t ip = from.sin_addr.s_addr;
                int k = -1, old = 0;
                for (int i = 0; i < 16; ++i) { if (seen[i].ip == ip) { k = i; break; } if (seen[i].t < seen[old].t) old = i; }
                if (k < 0 || now_ms() - seen[k].t > 30000)
                {
                    char ips[32]; inet_ntop(AF_INET, &from.sin_addr, ips, sizeof ips);
                    mlog("mDNS: %s is looking for a Miracast receiver (_display._tcp)%s", ips, on ? "" : " - receiver off, not answering");
                    if (on) pp_state("SEEN %s", ips);
                    if (k < 0) k = old;
                    seen[k].ip = ip; seen[k].t = now_ms();
                }
                if (on)
                {
                    sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc);                 /* multicast answer */
                    if (ntohs(from.sin_port) != 5353) sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&from, fl);   /* one-shot querier: unicast */
                }
            }
            else if (on && n > 12 && !(q[2] & 0x80) && memmem(q, (size_t)n, g_host, strcspn(g_host, ".")))
                sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc);   /* our host name (A) */
        }
        if (on && now_ms() - last_ann >= 20000) { sendto(s, reply.p, reply.n, 0, (struct sockaddr *)&mc, sizeof mc); last_ann = now_ms(); }
    }
    mb_free(&reply);
    close(s);
    return NULL;
}

// ---------------------------------------------------------------- PS Play's two media sockets (we listen on loopback)
static volatile int g_vfd = -1, g_afd = -1;
static volatile int g_want_idr = 0;
static void *media_listener(void *arg)
{
    const int port = (int)(intptr_t)arg;
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 2) != 0) { mlog("port %d busy", port); close(ls); return NULL; }
    while (running())
    {
        fd_set set; FD_ZERO(&set); FD_SET(ls, &set);
        struct timeval tv = {1, 0};
        if (select(ls + 1, &set, NULL, NULL, &tv) <= 0) continue;
        const int c = accept(ls, NULL, NULL);
        if (c < 0) continue;
        int big = 1 << 20;
        setsockopt(c, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        if (port == PP_MC_VIDEO) { const int o = g_vfd; g_vfd = c; if (o >= 0) close(o); g_want_idr = 1; mlog("PS Play's player connected (video)"); }
        else { const int o = g_afd; g_afd = c; if (o >= 0) close(o); mlog("PS Play's audio connected"); }
    }
    close(ls);
    return NULL;
}
static int send_all_nb(volatile int *fdp, const uint8_t *d, size_t n)   /* never blocks the media thread for long */
{
    const int fd = *fdp;
    if (fd < 0) return -1;
    size_t off = 0;
    uint64_t t0 = now_ms();
    while (off < n)
    {
        const ssize_t w = send(fd, d + off, n - off, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (w > 0) { off += (size_t)w; continue; }
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && now_ms() - t0 < 40) { usleep(1000); continue; }
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;   /* the player is behind: drop this one */
        close(fd); if (*fdp == fd) *fdp = -1;
        return -1;
    }
    return 1;
}

// ---------------------------------------------------------------- MPEG-TS demux: H.264 out as Annex B, LPCM out as s16le
typedef struct
{
    int pmt_pid, vpid, apid, atype;
    mbuf_t vpes, apes;
    mbuf_t sps, pps;
    int vstarted, told_codec, w, h;
    uint64_t idr_asked;
    unsigned long long vframes, aframes, lost;
    int seq_last;
    int aac_noted;
} demux_t;
static demux_t g_dx;

static void video_au(demux_t *dx, const uint8_t *p, size_t n)
{
    /* scan the NAL units: keep SPS / PPS, note an IDR */
    int has_idr = 0, has_sps = 0, has_pps = 0;
    for (size_t i = 0; i + 3 < n;)
    {
        size_t sc = 0;
        if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) sc = 3;
        else if (i + 4 < n && p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 0 && p[i + 3] == 1) sc = 4;
        if (!sc) { ++i; continue; }
        const size_t s = i + sc;
        size_t e = s;
        while (e + 3 < n && !(p[e] == 0 && p[e + 1] == 0 && (p[e + 2] == 1 || (p[e + 2] == 0 && p[e + 3] == 1)))) ++e;
        if (e + 3 >= n) e = n;
        const int t = p[s] & 0x1f;
        if (t == 5) has_idr = 1;
        if (t == 7) { has_sps = 1; dx->sps.n = 0; mb_put(&dx->sps, "\0\0\0\1", 4); mb_put(&dx->sps, p + s, e - s); }
        if (t == 8) { has_pps = 1; dx->pps.n = 0; mb_put(&dx->pps, "\0\0\0\1", 4); mb_put(&dx->pps, p + s, e - s); }
        i = e;
    }
    ++dx->vframes;
    if (has_idr && !dx->told_codec && dx->sps.n)
    {   /* the first key frame: PS Play opens its player on :2158 */
        dx->told_codec = 1;
        pp_state("CODEC h264 %dx%d", dx->w, dx->h);
        mlog("video: first key frame (%dx%d) - PS Play opens the player", dx->w, dx->h);
    }
    if (g_vfd < 0) { dx->vstarted = 0; return; }
    if (!dx->vstarted)
    {
        if (!has_idr) { if (now_ms() - dx->idr_asked > 1000) { g_want_idr = 1; dx->idr_asked = now_ms(); } return; }
        if (!has_sps && dx->sps.n) send_all_nb(&g_vfd, dx->sps.p, dx->sps.n);
        if (!has_pps && dx->pps.n) send_all_nb(&g_vfd, dx->pps.p, dx->pps.n);
        dx->vstarted = 1;
    }
    if (send_all_nb(&g_vfd, p, n) <= 0) dx->vstarted = 0;   /* dropped or closed: start again from a key frame */
}
static void audio_pes(demux_t *dx, const uint8_t *p, size_t n)
{
    if (dx->atype != 0x83) { if (!dx->aac_noted) { dx->aac_noted = 1; mlog("audio: stream type 0x%02x not played yet (only LPCM)", dx->atype); } return; }
    if (n > 4 && p[0] == 0xa0) { p += 4; n -= 4; }   /* the Wi-Fi Display LPCM private header */
    n &= ~(size_t)3;
    if (!n || g_afd < 0) return;
    static uint8_t le[16384];
    while (n)
    {
        const size_t k = n > sizeof le ? sizeof le : n;
        for (size_t i = 0; i < k; i += 2) { le[i] = p[i + 1]; le[i + 1] = p[i]; }
        send_all_nb(&g_afd, le, k);
        p += k; n -= k;
    }
    ++dx->aframes;
}
static void pes_done(demux_t *dx, mbuf_t *b, int video)
{
    if (b->n < 9 || b->p[0] || b->p[1] || b->p[2] != 1) { b->n = 0; return; }
    const size_t hl = 9u + b->p[8];
    if (hl < b->n) { if (video) video_au(dx, b->p + hl, b->n - hl); else audio_pes(dx, b->p + hl, b->n - hl); }
    b->n = 0;
}
static void ts_packet(demux_t *dx, const uint8_t *t)
{
    if (t[0] != 0x47) return;
    const int pid = ((t[1] & 0x1f) << 8) | t[2], pusi = t[1] & 0x40, afc = (t[3] >> 4) & 3;
    size_t off = 4;
    if (afc & 2) off += 1u + t[4];
    if (!(afc & 1) || off >= 188) return;
    const uint8_t *p = t + off;
    const size_t n = 188 - off;
    if (pid == 0 && pusi)
    {   /* PAT: the first program's PMT */
        const size_t pf = p[0];
        if (1 + pf + 8 > n) return;
        const uint8_t *s = p + 1 + pf;
        const int sl = ((s[1] & 0x0f) << 8) | s[2];
        for (int i = 8; i + 4 <= 3 + sl - 4 && (size_t)(1 + pf + i + 4) <= n; i += 4)
        {
            const int prog = (s[i] << 8) | s[i + 1], ppid = ((s[i + 2] & 0x1f) << 8) | s[i + 3];
            if (prog != 0) { if (dx->pmt_pid != ppid) mlog("TS: PMT on PID %d", ppid); dx->pmt_pid = ppid; break; }
        }
        return;
    }
    if (pid == dx->pmt_pid && pusi)
    {   /* PMT: the H.264 and the audio streams */
        const size_t pf = p[0];
        if (1 + pf + 12 > n) return;
        const uint8_t *s = p + 1 + pf;
        const int sl = ((s[1] & 0x0f) << 8) | s[2];
        const int pil = ((s[10] & 0x0f) << 8) | s[11];
        int i = 12 + pil;
        const int end = 3 + sl - 4;
        while (i + 5 <= end && (size_t)(1 + pf + i + 5) <= n)
        {
            const int st = s[i], epid = ((s[i + 1] & 0x1f) << 8) | s[i + 2], el = ((s[i + 3] & 0x0f) << 8) | s[i + 4];
            if (st == 0x1b && dx->vpid != epid) { dx->vpid = epid; mlog("TS: H.264 on PID %d", epid); }
            if ((st == 0x83 || st == 0x0f || st == 0x81 || st == 0x80) && dx->apid != epid) { dx->apid = epid; dx->atype = st; mlog("TS: audio type 0x%02x on PID %d", st, epid); }
            i += 5 + el;
        }
        return;
    }
    if (pid == dx->vpid && pid > 0) { if (pusi) pes_done(dx, &dx->vpes, 1); mb_put(&dx->vpes, p, n); }
    else if (pid == dx->apid && pid > 0) { if (pusi) pes_done(dx, &dx->apes, 0); mb_put(&dx->apes, p, n); }
}

// ---------------------------------------------------------------- RTP (MP2T, payload type 33) on UDP 19000
static volatile int g_rtp_run = 0;
static void *rtp_thread(void *arg)
{
    const int s = (int)(intptr_t)arg;
    demux_t *dx = &g_dx;
    uint8_t pkt[2048];
    uint64_t last_log = now_ms();
    while (g_rtp_run && running())
    {
        fd_set set; FD_ZERO(&set); FD_SET(s, &set);
        struct timeval tv = {0, 200000};
        if (select(s + 1, &set, NULL, NULL, &tv) <= 0) continue;
        const ssize_t r = recv(s, pkt, sizeof pkt, 0);
        if (r < 12 || (pkt[0] >> 6) != 2) continue;
        const int cc = pkt[0] & 0x0f, x = pkt[0] & 0x10, seq = (pkt[2] << 8) | pkt[3];
        size_t off = 12u + 4u * (size_t)cc;
        if (x && off + 4 <= (size_t)r) off += 4u + 4u * (size_t)((pkt[off + 2] << 8) | pkt[off + 3]);
        if (dx->seq_last >= 0 && ((dx->seq_last + 1) & 0xffff) != seq) dx->lost += (unsigned long long)((seq - dx->seq_last - 1) & 0xffff);
        dx->seq_last = seq;
        for (; off + 188 <= (size_t)r; off += 188) ts_packet(dx, pkt + off);
        if (now_ms() - last_log > 10000) { last_log = now_ms(); mlog("media: %llu video frames, %llu audio blocks, %llu RTP packets lost", dx->vframes, dx->aframes, dx->lost); }
    }
    return NULL;
}

// ---------------------------------------------------------------- RTSP (Wi-Fi Display, sink side)
typedef struct
{
    int fd, mice, cseq, playing, ended;
    char session[96], url[256], peer[32], name[96];
    int setup_cseq, play_cseq;
    mbuf_t in;
    int rtp_fd;
    pthread_t rtp_th;
    int rtp_on;
} rtsp_t;

static const int kCea[17][3] = {{640, 480, 60}, {720, 480, 60}, {720, 480, 60}, {720, 576, 50}, {720, 576, 50}, {1280, 720, 30}, {1280, 720, 60}, {1920, 1080, 30}, {1920, 1080, 60},
                                {1920, 1080, 60}, {1280, 720, 25}, {1280, 720, 50}, {1920, 1080, 25}, {1920, 1080, 50}, {1920, 1080, 50}, {1280, 720, 24}, {1920, 1080, 24}};

static int rtsp_send(rtsp_t *r, const char *msg)
{
    const size_t n = strlen(msg);
    if (send(r->fd, msg, n, MSG_NOSIGNAL) != (ssize_t)n) { mlog("RTSP: send failed (errno %d)", errno); r->ended = 1; return 0; }
    char first[120]; snprintf(first, sizeof first, "%.*s", (int)strcspn(msg, "\r\n"), msg);
    mlog("-> %s", first);
    return 1;
}
static void rtsp_reply(rtsp_t *r, int cseq, const char *extra, const char *body)
{
    char m[4096];
    if (body && *body) snprintf(m, sizeof m, "RTSP/1.0 200 OK\r\nCSeq: %d\r\n%sContent-Type: text/parameters\r\nContent-Length: %d\r\n\r\n%s", cseq, extra ? extra : "", (int)strlen(body), body);
    else snprintf(m, sizeof m, "RTSP/1.0 200 OK\r\nCSeq: %d\r\n%s\r\n", cseq, extra ? extra : "");
    rtsp_send(r, m);
}
static void rtsp_request(rtsp_t *r, const char *method, const char *url, const char *headers, const char *body)
{
    char m[1024];
    const int c = ++r->cseq;
    if (body) snprintf(m, sizeof m, "%s %s RTSP/1.0\r\nCSeq: %d\r\n%sContent-Type: text/parameters\r\nContent-Length: %d\r\n\r\n%s", method, url, c, headers ? headers : "", (int)strlen(body), body);
    else snprintf(m, sizeof m, "%s %s RTSP/1.0\r\nCSeq: %d\r\n%s\r\n", method, url, c, headers ? headers : "");
    if (!strcmp(method, "SETUP")) r->setup_cseq = c;
    if (!strcmp(method, "PLAY")) r->play_cseq = c;
    rtsp_send(r, m);
}
static const char *hdr(const char *head, const char *name, char *out, size_t on)
{   /* a header's value (case-insensitive name) */
    const size_t nl = strlen(name);
    for (const char *p = head; p && *p; p = strstr(p, "\r\n") ? strstr(p, "\r\n") + 2 : NULL)
        if (!strncasecmp(p, name, nl) && p[nl] == ':')
        {
            const char *v = p + nl + 1;
            while (*v == ' ') ++v;
            const size_t l = strcspn(v, "\r\n");
            snprintf(out, on, "%.*s", (int)(l < on ? l : on - 1), v);
            return out;
        }
    return NULL;
}
// M3: what PS Play plays - asked parameters only, "none" for what we do not know
static void m3_answer(rtsp_t *r, int cseq, const char *body)
{
    char out[2048] = "";
    const char *p = body;
    while (*p)
    {
        const size_t l = strcspn(p, "\r\n");
        if (l)
        {
            char k[96]; snprintf(k, sizeof k, "%.*s", (int)(l < sizeof k ? l : sizeof k - 1), p);
            const char *v = "none";
            if (!strcmp(k, "wfd_video_formats"))
                v = "40 00 02 10 000001E1 00000000 00000000 00 0000 0000 00 none none, 01 10 000001E1 00000000 00000000 00 0000 0000 00 none none";
            else if (!strcmp(k, "wfd_audio_codecs")) v = "LPCM 00000002 00";
            else if (!strcmp(k, "wfd_client_rtp_ports")) v = "RTP/AVP/UDP;unicast 19000 0 mode=play";
            else if (!strcmp(k, "wfd_connector_type")) v = "05";
            char line[400]; snprintf(line, sizeof line, "%s: %s\r\n", k, v);
            if (strlen(out) + strlen(line) < sizeof out) strcat(out, line);
        }
        p += l;
        while (*p == '\r' || *p == '\n') ++p;
    }
    int asked = 0;
    for (const char *q = out; (q = strchr(q, '\n')) != NULL; ++q) ++asked;
    mlog("M3: answered %d parameter(s)", asked);
    rtsp_reply(r, cseq, NULL, out);
}
static void m4_take(rtsp_t *r, const char *body)
{
    char v[400];
    const char *u = strstr(body, "wfd_presentation_URL:");
    if (u) { u += 21; while (*u == ' ') ++u; snprintf(r->url, sizeof r->url, "%.*s", (int)strcspn(u, " \r\n"), u); }
    const char *f = strstr(body, "wfd_video_formats:");
    if (f)
    {   /* native pref profile level CEA VESA HH ... - the chosen CEA bit gives the size */
        snprintf(v, sizeof v, "%.*s", (int)strcspn(f, "\r\n"), f + 18);
        unsigned nat = 0, pref = 0, prof = 0, lev = 0, cea = 0;
        if (sscanf(v, " %x %x %x %x %x", &nat, &pref, &prof, &lev, &cea) == 5)
            for (int b = 0; b < 17; ++b) if (cea & (1u << b)) { g_dx.w = kCea[b][0]; g_dx.h = kCea[b][1]; mlog("M4: video %dx%d %dp (profile %u, level 0x%x)", kCea[b][0], kCea[b][1], kCea[b][2], prof, lev); break; }
    }
    const char *a = strstr(body, "wfd_audio_codecs:");
    if (a) mlog("M4: audio%.*s", (int)strcspn(a + 17, "\r\n"), a + 17);
}
static int rtp_open(rtsp_t *r)
{
    if (r->rtp_on) return 1;
    const int s = socket(AF_INET, SOCK_DGRAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    int big = 4 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(MC_RTP_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0) { mlog("RTP: bind %d failed (errno %d)", MC_RTP_PORT, errno); close(s); return 0; }
    r->rtp_fd = s;
    g_rtp_run = 1;
    pthread_create(&r->rtp_th, NULL, rtp_thread, (void *)(intptr_t)s);
    r->rtp_on = 1;
    return 1;
}
// one message from the source (request or response), already split into head + body
static void rtsp_message(rtsp_t *r, const char *head, const char *body)
{
    char v[256];
    const int cseq = hdr(head, "CSeq", v, sizeof v) ? atoi(v) : 0;
    if (!strncmp(head, "RTSP/1.0", 8))
    {   /* a response to one of ours */
        const int code = atoi(head + 9);
        mlog("<- %d (CSeq %d)", code, cseq);
        if (code != 200) { if (cseq == r->setup_cseq || cseq == r->play_cseq) { mlog("the source refused %s", cseq == r->setup_cseq ? "SETUP" : "PLAY"); pp_state("ERROR the source refused the stream (%d)", code); r->ended = 1; } return; }
        if (cseq == r->setup_cseq)
        {
            if (hdr(head, "Session", v, sizeof v)) snprintf(r->session, sizeof r->session, "%.*s", (int)strcspn(v, ";"), v);
            char h[160]; snprintf(h, sizeof h, "Session: %s\r\n", r->session);
            rtsp_request(r, "PLAY", r->url, h, NULL);   /* M7 */
        }
        else if (cseq == r->play_cseq && !r->playing)
        {
            r->playing = 1;
            mlog("playing: %s (%s)", r->name, r->peer);
            pp_state("CONNECTED %s", r->name);
        }
        return;
    }
    char method[32] = "";
    sscanf(head, "%31s", method);
    mlog("<- %s (CSeq %d)%s", method, cseq, body && *body ? " +body" : "");
    if (!strcmp(method, "OPTIONS"))
    {   /* M1, then our M2 */
        rtsp_reply(r, cseq, "Public: org.wfa.wfd1.0, SET_PARAMETER, GET_PARAMETER\r\n", NULL);
        rtsp_request(r, "OPTIONS", "*", "Require: org.wfa.wfd1.0\r\n", NULL);
        pp_state("CONNECTING %s", r->name);
        return;
    }
    if (!strcmp(method, "GET_PARAMETER"))
    {
        if (body && *body) m3_answer(r, cseq, body);   /* M3 */
        else rtsp_reply(r, cseq, NULL, NULL);          /* M16 keep-alive */
        return;
    }
    if (!strcmp(method, "SET_PARAMETER"))
    {
        const char *tr = body ? strstr(body, "wfd_trigger_method:") : NULL;
        if (!tr)
        {   /* M4 */
            if (body) m4_take(r, body);
            rtsp_reply(r, cseq, NULL, NULL);
            return;
        }
        rtsp_reply(r, cseq, NULL, NULL);
        char what[32] = ""; sscanf(tr + 19, " %31s", what);
        mlog("trigger: %s", what);
        char h[200];
        if (!strcmp(what, "SETUP"))
        {   /* M5 -> M6 */
            if (!r->url[0]) snprintf(r->url, sizeof r->url, "rtsp://%s/wfd1.0/streamid=0", r->peer);
            if (!rtp_open(r)) { pp_state("ERROR RTP port %d busy", MC_RTP_PORT); r->ended = 1; return; }
            snprintf(h, sizeof h, "Transport: RTP/AVP/UDP;unicast;client_port=%d\r\n", MC_RTP_PORT);
            rtsp_request(r, "SETUP", r->url, h, NULL);
        }
        else if (!strcmp(what, "TEARDOWN"))
        {
            snprintf(h, sizeof h, "Session: %s\r\n", r->session);
            rtsp_request(r, "TEARDOWN", r->url, h, NULL);
            r->ended = 1;
        }
        else if (!strcmp(what, "PLAY") || !strcmp(what, "PAUSE"))
        {
            snprintf(h, sizeof h, "Session: %s\r\n", r->session);
            rtsp_request(r, what, r->url, h, NULL);
        }
        return;
    }
    if (!strcmp(method, "TEARDOWN")) { rtsp_reply(r, cseq, NULL, NULL); r->ended = 1; return; }
    rtsp_reply(r, cseq, NULL, NULL);   /* anything else: accepted */
}
// MS-MICE messages on :7250 while the session runs (STOP_PROJECTION ends it)
static int mice_read(int fd, uint8_t *msg, size_t cap, size_t *len)
{
    uint8_t h[2];
    if (recv(fd, h, 2, MSG_WAITALL) != 2) return 0;
    const size_t n = ((size_t)h[0] << 8) | h[1];
    if (n < 4 || n > cap) return 0;
    msg[0] = h[0]; msg[1] = h[1];
    if (recv(fd, msg + 2, n - 2, MSG_WAITALL) != (ssize_t)(n - 2)) return 0;
    *len = n;
    return 1;
}
static void rtsp_run(int fd, int mice, const char *peer, const char *name)
{
    rtsp_t r;
    memset(&r, 0, sizeof r);
    r.fd = fd; r.mice = mice; r.rtp_fd = -1;
    snprintf(r.peer, sizeof r.peer, "%s", peer);
    snprintf(r.name, sizeof r.name, "%s", name && *name ? name : peer);
    memset(&g_dx, 0, sizeof g_dx);
    g_mc_end = 0;
    g_dx.seq_last = -1; g_dx.w = 1920; g_dx.h = 1080;
    uint64_t last_rx = now_ms();
    while (running() && !r.ended)
    {
        fd_set set; FD_ZERO(&set); FD_SET(fd, &set);
        int mx = fd;
        if (mice >= 0) { FD_SET(mice, &set); if (mice > mx) mx = mice; }
        struct timeval tv = {0, 250000};
        const int sel = select(mx + 1, &set, NULL, NULL, &tv);
        if (g_want_idr && r.playing && r.session[0])
        {   /* PS Play's player just connected, or the stream must restart: ask the source for a key frame */
            g_want_idr = 0;
            char h[160]; snprintf(h, sizeof h, "Session: %s\r\n", r.session);
            rtsp_request(&r, "SET_PARAMETER", "rtsp://localhost/wfd1.0", h, "wfd_idr_request\r\n");
        }
        if (!g_mc_enabled) { mlog("receiver turned off by PS Play"); break; }
        if (g_mc_end)
        {   /* PS Play's player was closed: a clean TEARDOWN, the phone stops projecting */
            g_mc_end = 0;
            mlog("PS Play closed the player - ending the session");
            if (r.session[0]) { char h[160]; snprintf(h, sizeof h, "Session: %s\r\n", r.session); rtsp_request(&r, "TEARDOWN", r.url[0] ? r.url : "rtsp://localhost/wfd1.0", h, NULL); }
            break;
        }
        if (sel <= 0)
        {
            if (now_ms() - last_rx > 75000) { mlog("RTSP: nothing from the source for 75 s"); break; }
            continue;
        }
        if (mice >= 0 && FD_ISSET(mice, &set))
        {
            uint8_t m[4096]; size_t n = 0;
            if (!mice_read(mice, m, sizeof m, &n)) { mlog("MS-MICE: the source closed :7250"); break; }
            if (m[3] == 0x02) { mlog("MS-MICE: STOP_PROJECTION"); break; }
            mlog("MS-MICE: message 0x%02x during the session (ignored)", m[3]);
        }
        if (FD_ISSET(fd, &set))
        {
            char b[8192];
            const ssize_t k = recv(fd, b, sizeof b, 0);
            if (k <= 0) { mlog("RTSP: the source closed the connection"); break; }
            last_rx = now_ms();
            mb_put(&r.in, b, (size_t)k);
            for (;;)
            {   /* every complete message in the buffer */
                if (!r.in.n) break;
                mb_put(&r.in, "", 1); r.in.n--;   /* keep it NUL-terminated for strstr */
                char *s = (char *)r.in.p;
                char *e = strstr(s, "\r\n\r\n");
                if (!e) break;
                const size_t hl = (size_t)(e - s) + 4;
                char cl[32];
                *e = 0;
                const size_t blen = hdr(s, "Content-Length", cl, sizeof cl) ? (size_t)atoi(cl) : 0;
                *e = '\r';
                if (r.in.n < hl + blen) break;
                char *head = (char *)malloc(hl + 1), *body = (char *)malloc(blen + 1);
                memcpy(head, s, hl); head[hl] = 0;
                memcpy(body, s + hl, blen); body[blen] = 0;
                memmove(r.in.p, r.in.p + hl + blen, r.in.n - hl - blen);
                r.in.n -= hl + blen;
                rtsp_message(&r, head, body);
                free(head); free(body);
                if (r.ended) break;
            }
        }
    }
    g_rtp_run = 0;
    if (r.rtp_on) { pthread_join(r.rtp_th, NULL); close(r.rtp_fd); }
    mlog("session ended (%s): %llu video frames, %llu audio blocks, %llu RTP packets lost", r.name, g_dx.vframes, g_dx.aframes, g_dx.lost);
    mb_free(&r.in); mb_free(&g_dx.vpes); mb_free(&g_dx.apes); mb_free(&g_dx.sps); mb_free(&g_dx.pps);
    { const int v = g_vfd; g_vfd = -1; if (v >= 0) close(v); const int a = g_afd; g_afd = -1; if (a >= 0) close(a); }
    pp_state("BYE");
}

// ---------------------------------------------------------------- :7250 - one source at a time
static void utf16_or_8(const uint8_t *v, size_t n, char *out, size_t on)
{   /* the friendly name: UTF-16LE when every other byte is 0, else as is */
    int u16 = n >= 2 && !(n & 1);
    for (size_t i = 1; u16 && i < n; i += 2) if (v[i] != 0) u16 = 0;
    size_t o = 0;
    if (u16) for (size_t i = 0; i + 1 < n && o + 1 < on; i += 2) out[o++] = (char)(v[i] >= 32 && v[i] < 127 ? v[i] : '?');
    else for (size_t i = 0; i < n && o + 1 < on; ++i) out[o++] = (char)v[i];
    out[o] = 0;
}
static void session(int c, const char *peer)
{
    struct timeval tv = {15, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    uint8_t first[8];
    const ssize_t k = recv(c, first, sizeof first, MSG_PEEK);
    if (k <= 0) { mlog("%s connected to :7250 and sent nothing", peer); return; }
    struct timeval none = {0, 0}, wait30 = {30, 0};
    if (first[0] >= 'A' && first[0] <= 'Z')
    {   /* RTSP straight on this socket (a Wi-Fi Display R2 source) */
        mlog("%s speaks RTSP on :7250 (Wi-Fi Display R2)", peer);
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &none, sizeof none);
        rtsp_run(c, -1, peer, "");
        return;
    }
    uint8_t m[4096]; size_t n = 0;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &wait30, sizeof wait30);   /* SOURCE_READY within 30 s */
    while (running() && g_mc_enabled)
    {   /* MS-MICE */
        if (!mice_read(c, m, sizeof m, &n)) { mlog("MS-MICE: %s closed before SOURCE_READY", peer); return; }
        if (m[2] != 0x01) mlog("MS-MICE: version %d", m[2]);
        if (m[3] == 0x02) { mlog("MS-MICE: STOP_PROJECTION before the session"); return; }
        if (m[3] != 0x01) { mlog("MS-MICE: message 0x%02x needs a PIN or encryption (not supported) - closing", m[3]); pp_state("ERROR the source wants a PIN or encryption"); return; }
        char name[96] = ""; int rport = 7236;
        for (size_t i = 4; i + 3 <= n;)
        {
            const int t = m[i];
            const size_t l = ((size_t)m[i + 1] << 8) | m[i + 2];
            if (i + 3 + l > n) break;
            const uint8_t *v = m + i + 3;
            if (t == 0x00) utf16_or_8(v, l, name, sizeof name);
            if (t == 0x02 && l >= 2) rport = (v[0] << 8) | v[1];
            i += 3 + l;
        }
        mlog("MS-MICE: SOURCE_READY from \"%s\" (%s), RTSP port %d", name, peer, rport);
        int rs = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((uint16_t)rport); inet_pton(AF_INET, peer, &a.sin_addr);
        if (connect(rs, (struct sockaddr *)&a, sizeof a) != 0) { mlog("RTSP: cannot reach %s:%d (errno %d)", peer, rport, errno); close(rs); pp_state("ERROR cannot reach the source's RTSP port"); return; }
        int one = 1; setsockopt(rs, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &none, sizeof none);
        rtsp_run(rs, c, peer, name);
        close(rs);
        return;
    }
}
static void make_guid(void)
{
    unsigned char r[16];
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(r, 1, 16, f) != 16) { srand((unsigned)time(NULL)); for (int i = 0; i < 16; ++i) r[i] = (unsigned char)rand(); }
    if (f) fclose(f);
    r[6] = (r[6] & 0x0f) | 0x40; r[8] = (r[8] & 0x3f) | 0x80;
    snprintf(g_guid, sizeof g_guid, "{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    snprintf(g_host, sizeof g_host, "psplay-%02x%02x%02x.local", r[0], r[1], r[2]);
}

// ---------------------------------------------------------------- entry point (main.c starts this thread)
int miracast_run(volatile int *run)
{
    g_run = run;
    if (!local_ip(&g_ip)) { mlog("no LAN IP - Miracast off"); return 0; }
    make_guid();
    pthread_t md, lv, la;
    pp_load_net_name(g_name, sizeof g_name);   /* b100: the name from PS Play's Settings */
    pthread_create(&md, NULL, mdns_thread, NULL);
    pthread_create(&lv, NULL, media_listener, (void *)(intptr_t)PP_MC_VIDEO);
    pthread_create(&la, NULL, media_listener, (void *)(intptr_t)PP_MC_AUDIO);
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(MC_SINK_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 2) != 0) { mlog("bind :%d failed (errno %d)", MC_SINK_PORT, errno); close(ls); ls = -1; }
    else
    {
        char ip[32]; struct in_addr ia; ia.s_addr = g_ip; inet_ntop(AF_INET, &ia, ip, sizeof ip);
        mlog("receiver ready on %s:%d (host %s, container_id %s) - waiting for PS Play to turn it on", ip, MC_SINK_PORT, g_host, g_guid);
    }
    int was_on = 0;
    while (running())
    {
        if (g_mc_enabled != was_on) { was_on = g_mc_enabled; pp_state(was_on ? "READY" : "OFF"); }
        if (ls < 0) { sleep(1); continue; }
        fd_set set; FD_ZERO(&set); FD_SET(ls, &set);
        struct timeval tv = {1, 0};
        if (select(ls + 1, &set, NULL, NULL, &tv) <= 0) continue;
        struct sockaddr_in ca; socklen_t cl = sizeof ca;
        const int c = accept(ls, (struct sockaddr *)&ca, &cl);
        if (c < 0) continue;
        char peer[32]; inet_ntop(AF_INET, &ca.sin_addr, peer, sizeof peer);
        if (!g_mc_enabled) { mlog("%s connected to :7250 while the receiver is off - closed", peer); close(c); continue; }
        mlog("%s connected to :7250", peer);
        session(c, peer);
        close(c);
    }
    if (ls >= 0) close(ls);
    pthread_join(md, NULL); pthread_join(lv, NULL); pthread_join(la, NULL);
    return 0;
}
