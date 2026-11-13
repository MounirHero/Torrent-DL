/* wk_helper.c - b86: PS Play side of the Matrix Browser helper (tools/ppwk). PS Play's eboot is a ps5-native-app binary
 * with the clean-room libc.prx standing in for libSceLibcInternal and no libkernel_web: the b83-b85 logs showed that
 * libSceNKWebKit dies at its first call in that environment (no signal, all threads frozen = kernel-side termination),
 * while the very same calls succeed in a payload-SDK process. So the engine now lives in ppwk.elf (payload SDK), which
 * PS Play starts through the local ELF loader (127.0.0.1:9021, like pprelaunch) and talks to on 127.0.0.1:9036:
 *   -> commands: 16-byte header {kind,a,b,c} (+ url bytes for kind 1)
 *   <- "PPWK" {w,h,len,dpr} + ARGB32 frame  |  "PPWS" {len} + status text
 * Frames go to the browser page sink (nsb_ext_frame), input comes from the page through nsb_ext_ops. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include "pp_log.h"
#define PPL_I(p, ...) pp_log_level(p, "helper", 'I', __VA_ARGS__)
#define PPL_W(p, ...) pp_log_level(p, "helper", 'W', __VA_ARGS__)
#define PPL_E(p, ...) pp_log_level(p, "helper", 'E', __VA_ARGS__)

typedef struct nsb_ext_ops { void (*open)(const char *url); void (*click)(int x, int y); void (*move)(int x, int y);
                             void (*scroll)(int dx, int dy); void (*back)(void); void (*reload)(void); } nsb_ext_ops;
void nsb_ext_set(const nsb_ext_ops *ops);
void nsb_ext_frame(const unsigned char *argb, int w, int h, float dpr);
void nsb_ext_set_url(const char *url, int loading);
void nsb_css_viewport(int *w, int *h);
void nsb_current_url(char *out, int cap);
extern int pp_display_w;
extern const unsigned char g_ppwk_elf[]; extern const unsigned long g_ppwk_elf_len;

#define PPWK_PORT 9036
static int g_sock = -1;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_running, g_frames;
static char g_status[256] = "";
static void (*g_sink)(const unsigned char *, int, int, float);

static int send_all(int s, const void *p, size_t n) { const unsigned char *b = p; while (n) { ssize_t w = send(s, b, n, MSG_NOSIGNAL); if (w <= 0) return -1; b += w; n -= (size_t)w; } return 0; }
static int recv_all(int s, void *p, size_t n) { unsigned char *b = p; while (n) { ssize_t r = recv(s, b, n, 0); if (r <= 0) return -1; b += r; n -= (size_t)r; } return 0; }
static void cmd(uint32_t kind, int a, int b, int c, const char *url) {
    pthread_mutex_lock(&g_mx);
    if (g_sock >= 0) {
        uint32_t h[4] = {kind, (uint32_t)a, (uint32_t)b, (uint32_t)c};
        if (kind == 1) h[1] = (uint32_t)strlen(url);
        if (send_all(g_sock, h, 16) || (kind == 1 && send_all(g_sock, url, strlen(url)))) { PPL_W("wkhelper", "command %u: socket lost", kind); }
    }
    pthread_mutex_unlock(&g_mx);
}
static void ext_open(const char *url) { if (url && *url) cmd(1, 0, 0, 0, url); }
static void ext_click(int x, int y) { cmd(2, x, y, 0, NULL); }
static void ext_move(int x, int y) { if (x >= 0 && y >= 0) cmd(3, x, y, 0, NULL); }
static void ext_scroll(int dx, int dy) { cmd(4, dx, dy, 0, NULL); }
static void ext_back(void) { cmd(5, 0, 0, 0, NULL); }
static void ext_reload(void) { cmd(6, 0, 0, 0, NULL); }
static const nsb_ext_ops kOps = {ext_open, ext_click, ext_move, ext_scroll, ext_back, ext_reload};

static int connect_loop(int port, int tries_100ms) {
    for (int i = 0; i < tries_100ms; ++i) {
        int s = socket(AF_INET, SOCK_STREAM, 0); if (s < 0) return -1;
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) { int one = 1; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); return s; }
        close(s); usleep(100 * 1000);
    }
    return -1;
}
static void *rx_thread(void *u) {   /* receives frames + status until the helper goes away */
    (void)u; unsigned char *buf = NULL; size_t cap = 0;
    for (;;) {
        uint32_t magic; if (recv_all(g_sock, &magic, 4)) break;
        if (magic == 0x4B575050u) {                       /* "PPWK" frame */
            struct { uint32_t w, h, len; float dpr; } hd; if (recv_all(g_sock, &hd, sizeof hd)) break;
            if (hd.len != (uint64_t)hd.w * hd.h * 4 || hd.len > 64u * 1024 * 1024) { PPL_E("wkhelper", "bad frame header %ux%u len %u", hd.w, hd.h, hd.len); break; }
            if (cap < hd.len) { free(buf); buf = malloc(hd.len); cap = buf ? hd.len : 0; if (!buf) break; }
            if (recv_all(g_sock, buf, hd.len)) break;
            ++g_frames;
            if (g_sink) g_sink(buf, (int)hd.w, (int)hd.h, hd.dpr); else nsb_ext_frame(buf, (int)hd.w, (int)hd.h, hd.dpr);
            if (g_frames == 1 || g_frames % 100 == 0) PPL_I("wkhelper", "frame %d: %ux%u dpr %.2f", g_frames, hd.w, hd.h, hd.dpr);
        } else if (magic == 0x53575050u) {                /* "PPWS" status */
            uint32_t n; if (recv_all(g_sock, &n, 4) || n > 4000) break;
            char *t = malloc(n + 1); if (!t || recv_all(g_sock, t, n)) { free(t); break; } t[n] = 0;
            snprintf(g_status, sizeof g_status, "%s", t);
            PPL_I("wkhelper", "helper: %s", t);
            const char *lp = NULL; int is_load = 0;
            if (!strncmp(t, "loading ", 8)) { lp = t + 8; is_load = 1; }
            else if (!strncmp(t, "motore pronto", 13)) lp = "";
            if (lp) nsb_ext_set_url(lp, is_load);
            free(t);
        } else { PPL_E("wkhelper", "unknown packet 0x%08x", magic); break; }
    }
    free(buf);
    pthread_mutex_lock(&g_mx); if (g_sock >= 0) close(g_sock); g_sock = -1; pthread_mutex_unlock(&g_mx);
    g_running = 0;
    PPL_W("wkhelper", "helper connection closed after %d frames (see /data/ps_play/logs/ppwk.txt)", g_frames);
    snprintf(g_status, sizeof g_status, "motore chiuso dopo %d frame - vedi logs/ppwk.txt", g_frames);
    return NULL;
}
static int send_elf_to_loader(void) {   /* same path pprelaunch uses: the local ELF loader on 9021 */
    int s = socket(AF_INET, SOCK_STREAM, 0); if (s < 0) return -1;
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(9021); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = -1;
    const unsigned char *elf = g_ppwk_elf; size_t len = g_ppwk_elf_len; unsigned char *ext = NULL;
    FILE *f = fopen("/data/ps_play/wk/ppwk.elf", "rb");   /* b87: a newer helper dropped via FTP wins over the embedded one */
    if (f) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
             if (n > 1024 && (ext = malloc((size_t)n)) && fread(ext, 1, (size_t)n, f) == (size_t)n) { elf = ext; len = (size_t)n; PPL_I("wkhelper", "using /data/ps_play/wk/ppwk.elf (%ld B)", n); }
             fclose(f); }
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) rc = send_all(s, elf, len);
    else PPL_E("wkhelper", "ELF loader 127.0.0.1:9021 not reachable (errno %d)", errno);
    close(s); free(ext);
    return rc;
}
/* start the helper for `url` at CSS size w x h (dpr = backing scale). sink NULL -> browser page. */
int wk_helper_start(const char *url, int cssw, int cssh, float dpr, void (*sink)(const unsigned char *, int, int, float), char *summary, int cap) {
    if (g_running) { snprintf(summary, cap, "motore già attivo (%d frame)", g_frames); return 0; }
    g_sink = sink; g_frames = 0; g_status[0] = 0;
    mkdir("/data/ps_play/wk", 0777);
    FILE *f = fopen("/data/ps_play/wk/start.txt", "wb");
    if (f) { fprintf(f, "%s\n%d %d %d\n", url && *url ? url : "https://example.com/", cssw, cssh, (int)(dpr * 1000)); fclose(f); }
    /* b89: if ppwk is already running from a previous session, re-use it without re-launching */
    int existing = connect_loop(PPWK_PORT, 3); /* try for 300 ms */
    if (existing >= 0) {
        PPL_I("wkhelper", "ppwk already running on port %d, reconnecting", PPWK_PORT);
        pthread_mutex_lock(&g_mx); g_sock = existing; pthread_mutex_unlock(&g_mx);
        g_running = 1;
        if (!sink) { nsb_ext_set(&kOps); nsb_ext_set_url(url && *url ? url : "", 1); }
        pthread_t th; pthread_create(&th, NULL, rx_thread, NULL); pthread_detach(th);
        snprintf(summary, cap, "motore WebKit riconnesso - %s", url ? url : "");
        /* also send the new URL to it */
        if (url && *url) ext_open(url);
        return 0;
    }
    if (send_elf_to_loader() != 0) { snprintf(summary, cap, "ELF loader (9021) non raggiungibile: manda elfldr e riprova"); return -1; }
    PPL_I("wkhelper", "ppwk.elf (%lu B) sent to the loader; waiting for 127.0.0.1:%d", g_ppwk_elf_len, PPWK_PORT);
    int s = connect_loop(PPWK_PORT, 150);   /* up to 15 s: WebKit init in the helper takes a few seconds */
    if (s < 0) { snprintf(summary, cap, "il motore non ha aperto la porta %d entro 15 s - vedi logs/ppwk.txt", PPWK_PORT); return -2; }
    pthread_mutex_lock(&g_mx); g_sock = s; pthread_mutex_unlock(&g_mx);
    g_running = 1;
    if (!sink) { nsb_ext_set(&kOps); nsb_ext_set_url(url && *url ? url : "", 1); }
    pthread_t th; pthread_create(&th, NULL, rx_thread, NULL); pthread_detach(th);
    snprintf(summary, cap, "motore WebKit collegato (processo helper) - %s", url ? url : "");
    return 0;
}
void wk_helper_input(int kind, int a, int b) { cmd((uint32_t)kind, a, b, 0, NULL); }   /* relaunch/GL mode: 2 click 3 move 4 scroll 5 back 6 reload */
void wk_helper_open(const char *url) { ext_open(url); }
void wk_helper_stop(void) { if (g_running) cmd(8, 0, 0, 0, NULL); }
int wk_helper_running(void) { return g_running; }
int wk_helper_frames(void) { return g_frames; }
const char *wk_helper_status(void) { return g_status; }

/* menu entry: current page + browser viewport, frames to the browser page */

int wk_helper_start_here(char *summary, int cap) {
    int w = 1920, h = 1080; nsb_css_viewport(&w, &h); if (w < 640 || h < 360) { w = 1920; h = 1080; }
    float dpr = pp_display_w > 0 ? pp_display_w / 1920.0f : 1.0f; if (dpr < 1.0f) dpr = 1.0f; if (dpr > 2.0f) dpr = 2.0f;
    char url[2048] = ""; nsb_current_url(url, sizeof url);
    if (!url[0] || !strncmp(url, "about:", 6)) snprintf(url, sizeof url, "%s", "https://example.com/");
    return wk_helper_start(url, w, h, dpr, NULL, summary, cap);
}

/* ---------------------------------------------------------------- b86: "Ripara browser di sistema"
 * A WebKit test that dies leaves NKWebProcess / NKNetworkProcess (and our ppwk) orphaned; the system browser then
 * cannot start its own and the exploit host no longer loads, which so far meant a console reboot. With root we can
 * list the processes (KERN_PROC_ALL, same layout pp_browser_cookie.c reads) and SIGKILL the orphans. Returns the count. */
#include <sys/sysctl.h>
#include <signal.h>
int wk_helper_repair_browser(char *summary, int cap) {
    wk_helper_stop();
    int mib[4] = {1, 14, 8 /*KERN_PROC_ALL*/, 0}; size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) { snprintf(summary, cap, "elenco processi non disponibile"); return -1; }
    unsigned char *buf = malloc(sz + 4096); if (!buf) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); snprintf(summary, cap, "elenco processi non leggibile"); return -1; }
    static const char *const targets[] = {"NKWebProcess", "NKNetworkProcess", "NKWeb", "ppwk", NULL};
    int killed = 0; char names[200] = "";
    for (unsigned char *p = buf; p + 100 < buf + sz;) {
        int ksz = *(int *)p; if (ksz < 100 || ksz > 4096) break;
        int pid = *(int *)(p + 72);
        char nm[20]; memcpy(nm, p + 447, 19); nm[19] = 0;
        for (int t = 0; targets[t]; ++t)
            if (!strncmp(nm, targets[t], strlen(targets[t])) && pid != getpid()) {
                if (kill(pid, SIGKILL) == 0) { ++killed; size_t l = strlen(names); snprintf(names + l, sizeof names - l, "%s%s(%d)", l ? " " : "", nm, pid); }
                else PPL_W("wkhelper", "kill %s pid %d failed errno %d", nm, pid, errno);
                break;
            }
        p += ksz;
    }
    free(buf);
    PPL_I("wkhelper", "repair: %d WebKit process(es) terminated: %s", killed, names);
    snprintf(summary, cap, killed ? "chiusi %d processi WebKit orfani: %s" : "nessun processo WebKit orfano trovato", killed, names);
    return killed;
}
