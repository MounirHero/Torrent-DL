/*
 * pp_browser_cookie.c — scanner cookie WebKit + auth-replay (v7.79)
 *
 * Funziona sulla PS5 con jailbreak: mdbg_memop (syscall 573) legge la memoria
 * di un altro processo con i privilegi del payload. Su PC (PP_BCK_PC_TEST) lo
 * scanner e' un no-op e pp_bck_resolve_url fa una richiesta normale.
 */
#include "pp_browser_cookie.h"
#include "pp_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <ctype.h>
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#ifndef PP_BCK_PC_TEST
#include <sys/sysctl.h>
#endif
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <poll.h>

#define BCK_LOG(fmt, ...)  pp_log_level("bck", __func__, 'I', fmt, ##__VA_ARGS__)
#define BCK_WARN(fmt, ...) pp_log_level("bck", __func__, 'W', fmt, ##__VA_ARGS__)

/* TLS dall'app (pp_tls.c + mbedtls) */
#include "mbedtls/ssl.h"
extern int  pp_tls_handshake(int *fdp, mbedtls_ssl_context *ssl, const char *host);
extern void pp_tls_end(mbedtls_ssl_context *ssl);

#define COOKIE_MAX 2048
#define UA_MAX     512

static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       s_thr;
static volatile int    s_run = 0, s_stop = 0;
static char s_cf_clearance[COOKIE_MAX];
static char s_cf_bm[COOKIE_MAX];
static char s_cookie_hdr[COOKIE_MAX * 2];
static char s_user_agent[UA_MAX];
static pp_bck_stats_t s_stats;

/* -------------------------------------------------------------- mdbg --- */
#ifndef PP_BCK_PC_TEST
/* v1.005: the scan reads another process's memory with mdbg_copyout. When this file is built into the bckscan
 * payload (PP_BCK_SDK_MDBG, which links -lkernel_sys), use the SDK's OFFICIAL, tested mdbg_copyout from <ps5/mdbg.h>
 * instead of a hand-rolled syscall 573 - the hand-rolled one was the most likely reason reads silently failed. In the
 * app build (no kernel_sys) the raw syscall stays as a fallback. */
#ifdef PP_BCK_SDK_MDBG
#include <ps5/mdbg.h>
static int mdbg_copyout_ex(int pid, unsigned long addr, void *dst, unsigned long len)
{
    return mdbg_copyout((pid_t)pid, (intptr_t)addr, dst, (size_t)len);
}
#else
static int mdbg_copyout_ex(int pid, unsigned long addr, void *dst, unsigned long len)
{
    struct { int pid; int pad; unsigned long addr; unsigned long len; void *dst; }
        args = { pid, 0, addr, len, dst };
    extern long __crt_syscall(long nr, ...);
    return (int)__crt_syscall(573, 9 /*MEMOP*/, &args, sizeof(args), 2 /*COPYOUT*/);
}
#endif

static int s_cand[8]; static int s_ncand; /* v1.004: every web process of the system browser */
static int find_webkit_pid(void)
{
    s_ncand = 0;
    int mib[4] = { 1, 14, 8 /*KERN_PROC_ALL*/, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return -1;
    uint8_t *buf = (uint8_t *)malloc(sz + 4096);
    if (!buf) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return -1; }
    static const char *targets[] = { "SceWebProcessM", "SceWebContent", "SceNetFront", "WebContent", NULL };
    static int dumped = 0;
    int best = -1, loose = -1;
    char dump[2048]; size_t dl = 0; dump[0] = 0;
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        for (int fi = 0; fi < 2; fi++) {
            int off = fi == 0 ? 447 : 595;
            if (p + off + 20 > buf + sz) break;
            char nm[20]; memcpy(nm, p + off, 19); nm[19] = 0;
            for (int ti = 0; targets[ti]; ti++)
                if (strncmp(nm, targets[ti], strlen(targets[ti])) == 0)
                {
                    if (best < 0) best = (int)pid;
                    int dup = 0; for (int q = 0; q < s_ncand; q++) if (s_cand[q] == (int)pid) dup = 1;
                    if (!dup && s_ncand < 8 && (int)pid != getpid()) s_cand[s_ncand++] = (int)pid;
                    break;
                }
            /* v8.04: riconoscimento largo: "web" nel nome, escluso PS Play. v1.004: escludi anche northstar / il nostro
             * motore (log #71: prendeva il processo web di PS Play invece del browser di sistema) e preferisci i nomi Sce* */
            char lw[20]; for (int k = 0; k < 20; k++) lw[k] = (char)((nm[k] >= 'A' && nm[k] <= 'Z') ? nm[k] + 32 : nm[k]);
            if (loose < 0 && strstr(lw, "web") && !strstr(lw, "psplay") && !strstr(lw, "eboot") &&
                !strstr(lw, "northstar") && !strstr(lw, "nsb") && (int)pid != getpid())
                loose = (int)pid;
            if (!dumped && nm[0] >= 32 && dl + 40 < sizeof(dump))
                dl += (size_t)snprintf(dump + dl, sizeof(dump) - dl, "%d:%s%s ", (int)pid, fi ? "t=" : "", nm);
        }
        p += ksz;
    }
    free(buf);
    if (best < 0) best = loose;
    if (s_ncand == 0 && best >= 0) s_cand[s_ncand++] = best;
    if (best < 0 && !dumped) { dumped = 1; BCK_LOG("processi (pid:nome, t=thread): %s", dump); }
    return best;
}

#define KERN_PROC_VMMAP 32
typedef struct { unsigned long start, end; int prot; } vm_region_t;

static vm_region_t *get_vm_regions(int pid, int *count)
{
    int mib[4] = { 1, 14, KERN_PROC_VMMAP, pid };
    size_t sz = 0; *count = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return NULL;
    sz = sz * 4 / 3 + 65536;
    uint8_t *raw = (uint8_t *)malloc(sz);
    if (!raw) return NULL;
    if (sysctl(mib, 4, raw, &sz, NULL, 0) != 0) { free(raw); return NULL; }
    int cap = 512, n = 0;
    vm_region_t *regs = (vm_region_t *)malloc(sizeof(vm_region_t) * cap);
    if (!regs) { free(raw); return NULL; }
    for (size_t off = 0; off + 72 < sz; ) {
        uint32_t esz = *(uint32_t *)(raw + off);
        if (esz < 72 || off + esz > sz) break;
        /* v1.004 (log #72: "no useful region" on every pass): FreeBSD struct kinfo_vmentry is
         * {int structsize; int type; uint64 start @8; uint64 end @16; uint64 offset @24; uint64 fileid @32;
         *  uint32 fsid @40; int flags @44; int resident @48; int private_resident @52; int protection @56; ...}
         * - start/end were read at 0/8 (size+type as the start), so no region ever passed the check */
        unsigned long s = *(unsigned long *)(raw + off + 8);
        unsigned long e = *(unsigned long *)(raw + off + 16);
        int prot = *(int *)(raw + off + 56);
        /* v8.46: any sized region - mdbg_copyout can read pages that prot & 1 does not cover */
        if (e > s && e - s <= 512UL * 1024 * 1024) {
            if (n >= cap) { cap *= 2; regs = (vm_region_t *)realloc(regs, sizeof(vm_region_t) * cap); if (!regs) { free(raw); return NULL; } }
            regs[n].start = s; regs[n].end = e; regs[n].prot = prot; n++;
        }
        off += esz;
    }
    free(raw); *count = n; return regs;
}
#endif /* !PP_BCK_PC_TEST */

/* --------------------------------------------------------- estrazione -- */
static int extract_value(const char *buf, size_t blen, const char *prefix, size_t plen,
                         const char *delims, char *out, size_t cap)
{
    const char *p = buf, *end = buf + blen;
    while (p + plen < end) {
        p = (const char *)memchr(p, prefix[0], (size_t)(end - p));
        if (!p || p + plen >= end) break;
        if (memcmp(p, prefix, plen) == 0) {
            const char *v = p + plen; size_t vl = 0;
            while (v + vl < end && vl < cap - 1) {
                char c = v[vl];
                if (!c || c == '\r' || c == '\n') break;
                int d = 0; for (const char *q = delims; *q; q++) if (c == *q) { d = 1; break; }
                if (d) break;
                vl++;
            }
            if (vl > 4 && vl < cap - 1) { memcpy(out, v, vl); out[vl] = 0; return 1; }
        }
        p++;
    }
    return 0;
}

static void rebuild_cookie_header(void)
{
    char tmp[COOKIE_MAX * 2]; tmp[0] = 0;
    if (s_cf_clearance[0]) snprintf(tmp + strlen(tmp), sizeof(tmp) - strlen(tmp), "cf_clearance=%s", s_cf_clearance);
    if (s_cf_bm[0]) snprintf(tmp + strlen(tmp), sizeof(tmp) - strlen(tmp), "%s__cf_bm=%s", tmp[0] ? "; " : "", s_cf_bm);
    snprintf(s_cookie_hdr, sizeof(s_cookie_hdr), "%s", tmp);
}

/* v8.45: download links seen in the browser's memory. The first pass is the baseline (links already
 * there before you press Download); a link that shows up later is the one to download. */
static int url_ends_with_file_ext(const char *url);
static char s_link[2048];
static unsigned s_base[1024];
static int s_base_n = 0;
static unsigned long long s_pass_now = 0;
static unsigned url_hash(const char *p, size_t n)
{
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= (unsigned char)p[i]; h *= 16777619u; }
    return h;
}
static void scan_links(const char *buf, size_t len)
{
    static const char kAllowed[] = "-._~:/?#[]@!$&()*+,;=%";
    for (size_t i = 0; i + 12 < len; ++i)
    {
        if (buf[i] != 'h' || memcmp(buf + i, "https://", 8) != 0) continue;
        size_t j = i + 8;
        while (j < len && j - i < 2000 && (isalnum((unsigned char)buf[j]) || strchr(kAllowed, buf[j]))) ++j;
        const size_t n = j - i;
        if (n < 16) { i = j; continue; }
        char url[2048];
        memcpy(url, buf + i, n);
        url[n] = 0;
        if (url_ends_with_file_ext(url))
        {
            const unsigned h = url_hash(url, n);
            int seen = 0;
            for (int k = 0; k < s_base_n; ++k) if (s_base[k] == h) { seen = 1; break; }
            if (s_pass_now <= 1) { if (!seen && s_base_n < 1024) s_base[s_base_n++] = h; }
            else if (!seen && !s_link[0])
            {
                pthread_mutex_lock(&s_mtx);
                snprintf(s_link, sizeof(s_link), "%s", url);
                pthread_mutex_unlock(&s_mtx);
                BCK_LOG("link trovato: %.200s", url);
            }
        }
        i = j;
    }
}
int pp_bck_get_link(char *o, size_t c)
{
    pthread_mutex_lock(&s_mtx);
    const int k = s_link[0] != 0;
    if (k) snprintf(o, c, "%s", s_link);
    pthread_mutex_unlock(&s_mtx);
    return k;
}
static int scan_chunk(const char *buf, size_t len, int *changed)
{
    scan_links(buf, len); /* v8.45 */
    char tmp[COOKIE_MAX]; int found = 0;
    if (!s_cf_clearance[0] && extract_value(buf, len, "cf_clearance=", 13, ";\r\n \t\"'", tmp, sizeof(tmp))) {
        pthread_mutex_lock(&s_mtx);
        strncpy(s_cf_clearance, tmp, sizeof(s_cf_clearance) - 1);
        rebuild_cookie_header(); s_stats.has_cf_clearance = 1;
        pthread_mutex_unlock(&s_mtx);
        BCK_LOG("cf_clearance trovato (len=%zu)", strlen(tmp));
        *changed = found = 1;
    }
    if (!s_cf_bm[0] && extract_value(buf, len, "__cf_bm=", 8, ";\r\n \t\"'", tmp, sizeof(tmp))) {
        pthread_mutex_lock(&s_mtx);
        strncpy(s_cf_bm, tmp, sizeof(s_cf_bm) - 1);
        rebuild_cookie_header(); s_stats.has_cf_bm = 1;
        pthread_mutex_unlock(&s_mtx);
        *changed = found = 1;
    }
    if (!s_user_agent[0] &&
        extract_value(buf, len, "Mozilla/5.0 (PlayStation; PlayStation 5", 39, "\r\n\"'", tmp, sizeof(tmp))) {
        char ua[UA_MAX];
        snprintf(ua, sizeof(ua), "Mozilla/5.0 (PlayStation; PlayStation 5%s", tmp);
        pthread_mutex_lock(&s_mtx);
        strncpy(s_user_agent, ua, sizeof(s_user_agent) - 1); s_stats.has_user_agent = 1;
        pthread_mutex_unlock(&s_mtx);
        BCK_LOG("User-Agent trovato: %.80s", ua);
        *changed = found = 1;
    }
    return found;
}

/* ---------------------------------------------------------- thread ----- */
static void *scan_thread(void *arg)
{
    (void)arg;
    BCK_LOG("scanner avviato");
#ifdef PP_BCK_PC_TEST
    while (!s_stop) sleep(1);
#else
    static const size_t CHUNK = 512 * 1024;
    char *buf = (char *)malloc(CHUNK);
    if (!buf) { BCK_WARN("malloc fallito"); s_run = 0; return NULL; }
    unsigned long long pass = 0;
    int pid = -1, retries = 0, refresh = 0;
    while (!s_stop) {
        /* v1.004: every web process of the browser, refreshed every 10 passes (it starts new ones per page) */
        if (pid < 0 || ++refresh % 10 == 0) {
            pid = find_webkit_pid();
            if (pid < 0) { if (retries++ % 20 == 0) BCK_LOG("WebKit non trovato (retry)"); sleep(2); continue; }
            if (refresh <= 1 || refresh % 50 == 0) {
                char lst[96] = {0}; size_t ll = 0;
                for (int q = 0; q < s_ncand && ll + 8 < sizeof lst; q++) ll += (size_t)snprintf(lst + ll, sizeof lst - ll, "%d ", s_cand[q]);
                BCK_LOG("WebKit pid: %s", lst);
            }
            retries = 0;
        }
        pass++;
        s_pass_now = pass;
        unsigned long long bytes = 0, failed = 0, hits = 0; int changed = 0, regs_total = 0;
        for (int q = 0; q < s_ncand && !s_stop; q++) {
            const int cp = s_cand[q];
            int rc = 0; vm_region_t *regs = get_vm_regions(cp, &rc);
            if (!regs) { static int warned = 0; if (!warned) { warned = 1; BCK_WARN("mappa di memoria non leggibile (pid %d)", cp); } continue; }
            regs_total += rc;
            for (int ri = 0; ri < rc && !s_stop; ri++) {
                unsigned long a = regs[ri].start, e = regs[ri].end;
                while (a < e && !s_stop) {
                    size_t todo = (size_t)(e - a); if (todo > CHUNK) todo = CHUNK;
                    if (mdbg_copyout_ex(cp, a, buf, todo) == 0) {
                        bytes += todo; int ch = 0; if (scan_chunk(buf, todo, &ch)) hits++; if (ch) changed = 1;
                    } else failed++;
                    a += todo;
                    if ((bytes & 0x7FFFFF) == 0) usleep(1000); // v1.005: yield ~every 8 MB so the mdbg scan doesn't starve the system (lag fix)
                }
            }
            free(regs);
        }
        pthread_mutex_lock(&s_mtx);
        s_stats.passes = pass; s_stats.bytes_scanned += bytes; s_stats.failed_reads += failed; s_stats.hits += hits;
        pthread_mutex_unlock(&s_mtx);
        if (pass <= 3 || pass % 10 == 0 || changed)
            BCK_LOG("pass=%llu cand=%d regs=%d letti=%lluK falliti=%llu cf=%d bm=%d ua=%d link=%d", // v1.005: "cand" = candidate count (was mislabeled "pid")
                    pass, s_ncand, regs_total, bytes / 1024, failed, s_cf_clearance[0] != 0, s_cf_bm[0] != 0,
                    s_user_agent[0] != 0, s_link[0] != 0);
        // v1.005 (user: the app lags a lot after using the filehost resolver). Scanning ~190 MB of WebKit memory with
        // mdbg in a tight loop starves the system. Pace it: once everything is found, back right off (10 s); while
        // searching, 1.5 s between passes instead of 0.5 s; and yield between chunks (below) so other processes run.
        if (s_cf_clearance[0] && s_user_agent[0] && s_link[0]) sleep(10); else sleep(1), usleep(500000);
    }
    free(buf);
#endif
    BCK_LOG("scanner fermato"); s_run = 0; return NULL;
}

void pp_bck_start(void)
{
    s_link[0] = 0; s_base_n = 0; s_pass_now = 0; /* v8.45: new baseline for every check */
    if (s_run) return;
    s_stop = 0; s_run = 1;
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 * 1024);
    if (pthread_create(&s_thr, &a, scan_thread, NULL) != 0) s_run = 0;
    pthread_attr_destroy(&a);
}
void pp_bck_stop(void) { s_stop = 1; if (s_run) pthread_join(s_thr, NULL); s_run = 0; }

/* v1.005: close the system web browser once the download link has been captured. The browser UI runs as a separate
 * app process (SceWebBrowserUA / NPXS40087 variants). We ask the system service to terminate it; elevated, this works
 * because bckscan holds the debug authid. Returns the number of processes asked to close. */
int pp_bck_close_browser(void)
{
    /* the cleanest route: sceSystemServiceLaunchWebBrowser has no "close", so terminate the browser app by its app id.
     * Load the system-service kill entry dynamically (not always in the stub). */
    int closed = 0;
    void *h = 0;
    extern int sceKernelDlsym(int, const char *, void **);
    extern int sceSystemServiceGetAppIdOfRunningBigApp(void);
    /* the browser is not a "big app"; instead send SIGKILL to the WebContent/Browser processes we already locate. */
    int mib[4] = { 1, 14, 8, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return 0;
    uint8_t *buf = (uint8_t *)malloc(sz + 4096);
    if (!buf) return 0;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return 0; }
    static const char *browser_names[] = { "SceWebBrowserUA", "NPXS40087", "SceAdminBrowser", "WebBrowser", NULL };
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        for (int fi = 0; fi < 2; fi++) {
            int off = fi == 0 ? 447 : 595;
            if (p + off + 20 > buf + sz) break;
            char nm[20]; memcpy(nm, p + off, 19); nm[19] = 0;
            for (int ti = 0; browser_names[ti]; ti++)
                if (strncmp(nm, browser_names[ti], strlen(browser_names[ti])) == 0 && (int)pid != getpid())
                { if (kill((pid_t)pid, 9 /*SIGKILL*/) == 0) closed++; break; }
        }
        p += ksz;
    }
    free(buf);
    (void)h; (void)sceKernelDlsym;
    return closed;
}
int  pp_bck_running(void) { return s_run; }

int pp_bck_get_cf_clearance(char *o, size_t c){ pthread_mutex_lock(&s_mtx); int k=s_cf_clearance[0]!=0; if(k)snprintf(o,c,"%s",s_cf_clearance); pthread_mutex_unlock(&s_mtx); return k; }
int pp_bck_get_cf_bm(char *o, size_t c){ pthread_mutex_lock(&s_mtx); int k=s_cf_bm[0]!=0; if(k)snprintf(o,c,"%s",s_cf_bm); pthread_mutex_unlock(&s_mtx); return k; }
int pp_bck_get_cookie_header(char *o, size_t c){ pthread_mutex_lock(&s_mtx); int k=s_cookie_hdr[0]!=0; if(k)snprintf(o,c,"%s",s_cookie_hdr); pthread_mutex_unlock(&s_mtx); return k; }
int pp_bck_get_user_agent(char *o, size_t c){ pthread_mutex_lock(&s_mtx); int k=s_user_agent[0]!=0; if(k)snprintf(o,c,"%s",s_user_agent); pthread_mutex_unlock(&s_mtx); return k; }
void pp_bck_get_stats(pp_bck_stats_t *s){ pthread_mutex_lock(&s_mtx); *s=s_stats; pthread_mutex_unlock(&s_mtx); }

/* ---------------------------------------------------------- replay ----- */
static int resolve_host(const char *host, struct in_addr *ip)
{
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints); hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0) return -1;
    *ip = ((struct sockaddr_in *)res->ai_addr)->sin_addr; freeaddrinfo(res); return 0;
}
static int plain_connect(const char *host, int port)
{
    struct in_addr ip; if (resolve_host(host, &ip) != 0) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return -1;
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); sa.sin_addr = ip;
    struct timeval tv = { 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) { close(fd); return -1; }
    return fd;
}
typedef struct { int is_https; char host[256]; int port; char path[4096]; } parsed_url_t;
static int parse_url(const char *url, parsed_url_t *p)
{
    memset(p, 0, sizeof *p);
    if (strncmp(url, "https://", 8) == 0) { p->is_https = 1; p->port = 443; strncpy(p->host, url + 8, sizeof(p->host) - 1); }
    else if (strncmp(url, "http://", 7) == 0) { p->is_https = 0; p->port = 80; strncpy(p->host, url + 7, sizeof(p->host) - 1); }
    else return -1;
    char *slash = strchr(p->host, '/');
    if (slash) { strncpy(p->path, slash, sizeof(p->path) - 1); *slash = 0; } else strncpy(p->path, "/", sizeof(p->path) - 1);
    char *colon = strchr(p->host, ':'); if (colon) { p->port = atoi(colon + 1); *colon = 0; }
    return 0;
}
static int pp_strnicmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) { int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]); if (x != y) return x - y; if (!x) break; }
    return 0;
}
static int do_request(const char *url, const char *cookie_hdr, const char *ua,
                      char *redir, size_t rc, char *ct, size_t cc, char *disp, size_t dc)
{
    parsed_url_t p; if (parse_url(url, &p) != 0) return -1;
    char req[8192];
    int rl = snprintf(req, sizeof req,
        "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\n%s%s%sAccept: */*\r\nConnection: close\r\n\r\n",
        p.path, p.host,
        ua && ua[0] ? ua : "Mozilla/5.0 (PlayStation; PlayStation 5/11.60) AppleWebKit/605.1.15",
        cookie_hdr && cookie_hdr[0] ? "Cookie: " : "", cookie_hdr && cookie_hdr[0] ? cookie_hdr : "",
        cookie_hdr && cookie_hdr[0] ? "\r\n" : "");
    if (rl <= 0 || rl >= (int)sizeof req) return -1;
    redir[0] = 0; if (ct) ct[0] = 0; if (disp) disp[0] = 0;
    int fd = -1; mbedtls_ssl_context ssl; int tls = 0;
    if (p.is_https) {
        fd = plain_connect(p.host, p.port); if (fd < 0) return -1;
        if (pp_tls_handshake(&fd, &ssl, p.host) != 0) { close(fd); return -1; }
        tls = 1;
        if (mbedtls_ssl_write(&ssl, (const unsigned char *)req, (size_t)rl) != rl) { pp_tls_end(&ssl); close(fd); return -1; }
    } else {
        fd = plain_connect(p.host, p.port); if (fd < 0) return -1;
        if (send(fd, req, (size_t)rl, 0) != rl) { close(fd); return -1; }
    }
    char hbuf[16384]; int hn = 0, status = -1;
    for (;;) {
        char ch; int r;
        if (tls) { r = mbedtls_ssl_read(&ssl, (unsigned char *)&ch, 1); if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break; }
        else r = (int)recv(fd, &ch, 1, 0);
        if (r <= 0) break;
        if (hn < (int)sizeof(hbuf) - 1) hbuf[hn++] = ch;
        hbuf[hn] = 0;
        if (hn >= 4 && memcmp(hbuf + hn - 4, "\r\n\r\n", 4) == 0) break;
    }
    if (tls) pp_tls_end(&ssl);
    close(fd);
    if (sscanf(hbuf, "HTTP/%*s %d", &status) != 1) return -1;
    const char *loc = strcasestr(hbuf, "\r\nLocation:");
    if (loc) { const char *v = loc + 11; while (*v == ' ') v++; size_t vl = 0; while (v[vl] && v[vl] != '\r' && v[vl] != '\n') vl++; if (vl > 0 && vl < rc - 1) { memcpy(redir, v, vl); redir[vl] = 0; } }
    if (ct) { const char *x = strcasestr(hbuf, "\r\nContent-Type:"); if (x) { const char *v = x + 15; while (*v == ' ') v++; size_t vl = 0; while (v[vl] && v[vl] != '\r' && v[vl] != '\n' && v[vl] != ';') vl++; if (vl > 0 && vl < cc - 1) { memcpy(ct, v, vl); ct[vl] = 0; } } }
    if (disp) { const char *x = strcasestr(hbuf, "\r\nContent-Disposition:"); if (x) { const char *v = x + 22; while (*v == ' ') v++; size_t vl = 0; while (v[vl] && v[vl] != '\r' && v[vl] != '\n') vl++; if (vl > 0 && vl < dc - 1) { memcpy(disp, v, vl); disp[vl] = 0; } } }
    return status;
}
static int is_file_content_type(const char *ct)
{
    if (!ct || !ct[0]) return 0;
    static const char *b[] = { "application/octet-stream", "application/x-pkg", "application/zip",
        "application/x-rar", "application/x-7z-compressed", "application/x-iso9660-image", NULL };
    for (int i = 0; b[i]; i++) if (pp_strnicmp(ct, b[i], strlen(b[i])) == 0) return 1;
    return 0;
}
static int url_ends_with_file_ext(const char *url)
{
    const char *q = strchr(url, '?'); size_t len = q ? (size_t)(q - url) : strlen(url);
    static const char *e[] = { ".pkg", ".ffpkg", ".ffpfsc", ".exfat", ".zip", ".rar", ".7z",
        ".iso", ".bin", ".chd", ".img", ".cso", ".nsp", ".xci", ".elf", NULL };
    for (int i = 0; e[i]; i++) { size_t el = strlen(e[i]); if (len >= el && pp_strnicmp(url + len - el, e[i], el) == 0) return 1; }
    return 0;
}
int pp_bck_resolve_url(const char *url, char *out_url, size_t cap)
{
    if (!url || !url[0] || !out_url || cap < 64) return -1;
    char cookie_hdr[COOKIE_MAX * 2], ua[UA_MAX];
    pp_bck_get_cookie_header(cookie_hdr, sizeof cookie_hdr);
    pp_bck_get_user_agent(ua, sizeof ua);
    BCK_LOG("resolve url=%.120s cookie=%s ua=%s", url, cookie_hdr[0] ? "si" : "no", ua[0] ? "si" : "no");
    char cur[4096]; strncpy(cur, url, sizeof cur - 1); cur[sizeof cur - 1] = 0;
    char redir[4096], ct[256], disp[512];
    for (int hop = 0; hop < 12; hop++) {
        int status = do_request(cur, cookie_hdr, ua, redir, sizeof redir, ct, sizeof ct, disp, sizeof disp);
        BCK_LOG("hop=%d status=%d redir=%.80s ct=%.40s disp=%.60s", hop, status, redir, ct, disp);
        if (status < 0) return -1;
        if (status == 200) {
            if (is_file_content_type(ct) || disp[0] || url_ends_with_file_ext(cur)) {
                strncpy(out_url, cur, cap - 1); out_url[cap - 1] = 0;
                BCK_LOG("risolto: %s", out_url); return 0;
            }
            return -2;
        }
        if (status >= 300 && status < 400 && redir[0]) {
            if (redir[0] == '/') { parsed_url_t p; parse_url(cur, &p); snprintf(cur, sizeof cur, "%s://%s%s", p.is_https ? "https" : "http", p.host, redir); }
            else if (strncmp(redir, "http://", 7) == 0 || strncmp(redir, "https://", 8) == 0) strncpy(cur, redir, sizeof cur - 1);
            continue;
        }
        if ((status == 403 || status == 503) && cookie_hdr[0]) { BCK_LOG("status %d con cookie CF", status); return -3; }
        return -1;
    }
    return -1;
}
