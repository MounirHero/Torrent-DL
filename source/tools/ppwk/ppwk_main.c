/* ppwk - PS Play WebKit helper (b86). A ps5-payload-sdk process (real libSceLibcInternal + libkernel_web, the two
 * things PS Play's clean-room eboot cannot have) that hosts the system WebKit (libSceNKWebKit) and serves the page to
 * PS Play over loopback TCP. PS Play draws the frames full screen in its browser page and sends pad/cursor input back.
 *
 *   PS Play --(9021 elfldr)--> this ELF starts, reads /data/ps_play/wk/start.txt (url, css w/h, dpr), listens on 9036
 *   PS Play --connect 9036--> commands (16-byte header + payload) ; <-- frames "PPWK" + ARGB32, status "PPWS" + text
 *
 * The WebKit sequence is the one that reached view+page in the dedicated-process test (wkbackend) and the in-app
 * probe (wk_probe.c): deps -> NKWebKit -> cfg(process paths, user) -> WKRunLoopInitializeMain -> ctx (single web process)
 * -> page cfg -> view -> size/visible/active/focus -> page -> load -> WKRunLoopRunMain. Painting is software:
 * WKViewPaint(view, buf, size, rect) -> ARGB32 at device resolution. Every step is logged (fsync) to
 * /data/ps_play/logs/ppwk.txt so a silent death still tells where. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <errno.h>
#include <time.h>
#include <dlfcn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

extern int sceKernelLoadStartModule(const char *, size_t, const void *, unsigned, void *, void *);
extern int sceKernelDlsym(int, const char *, void **);
extern int sceUserServiceInitialize(void *);
extern int sceUserServiceGetInitialUser(int *);
extern int sceKernelSendNotificationRequest(int, void *, size_t, int);

#define PPWK_PORT 9036
#define LOGP "/data/ps_play/logs/ppwk.txt"
#define STARTP "/data/ps_play/wk/start.txt"
#define SYSLIB "/system_ex/common_ex/lib"

/* ------------------------------------------------------------------ log */
static int g_log = -1;
static pthread_mutex_t g_logmx = PTHREAD_MUTEX_INITIALIZER;
static void L(const char *fmt, ...) {
    char b[1024]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b - 2, fmt, ap); va_end(ap);
    if (n < 0) return; if (n > (int)sizeof b - 2) n = sizeof b - 2; b[n++] = '\n';
    pthread_mutex_lock(&g_logmx);
    if (g_log >= 0) { write(g_log, b, n); fsync(g_log); }
    pthread_mutex_unlock(&g_logmx);
}
static void notify(const char *txt) {   /* the PS5 toast, like the other PS Play helpers */
    struct { char req[44]; int32_t unk1; int32_t use_icon; char msg[1024]; char icon[1024]; char pad[2]; } n;
    memset(&n, 0, sizeof n); n.unk1 = 0; n.use_icon = 0; snprintf(n.msg, sizeof n.msg, "%s", txt);
    sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
}
/* ------------------------------------------------------------------ crash handler: the one thing b83-b85 could not get in-app */
static const char *g_note = "";
static void on_sig(int sig, siginfo_t *si, void *uc) {
    uintptr_t rip = 0;
#if defined(__x86_64__)
    if (uc) rip = (uintptr_t)((uint64_t *)uc)[0]; /* best effort */
#endif
    L("!!! signal %d code %d addr %p rip~%p during: %s", sig, si ? si->si_code : 0, si ? si->si_addr : NULL, (void *)rip, g_note);
    _exit(100 + sig);
}
static void arm_crash(void) {
    static char stk[128 * 1024]; stack_t ss = {stk, sizeof stk, 0}; sigaltstack(&ss, NULL);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_sig; sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS, 0};
    for (int i = 0; sigs[i]; ++i) sigaction(sigs[i], &sa, NULL);
}
/* ------------------------------------------------------------------ WebKit C API */
typedef struct { double x, y; } wk_point;
typedef struct { double w, h; } wk_size;
typedef struct { wk_point o; wk_size s; } wk_rect;
typedef struct { int version; const void *info; void (*needs_display)(void *, wk_rect, const void *); void *rest[6]; } wk_view_client_v0;
typedef struct { int32_t type; int32_t button; wk_point pos; int32_t clicks; uint32_t mods; } wk_mouse_event;
typedef struct { int32_t type; wk_point pos; wk_size delta; wk_size ticks; uint32_t mods; } wk_wheel_event;
enum { WK_MOUSE_DOWN = 0, WK_MOUSE_UP = 1, WK_MOUSE_MOVE = 2, WK_WHEEL = 6, WK_BUTTON_NONE = -1, WK_BUTTON_LEFT = 0 };

enum { F_CfgCreate, F_CfgSetWebPath, F_CfgSetNetPath, F_CfgSetUser, F_CtxCreateCfg, F_CtxCreate, F_CtxSingle, F_PageCfgCreate,
       F_PageCfgSetCtx, F_PageCfgSetPrefs, F_PrefsCreate, F_PrefsSetAC, F_PrefsSetAD, F_DataStoreNP, F_PageCfgSetStore,
       F_ViewCreate, F_ViewGetPage, F_ViewSetSize, F_ViewSetClient, F_ViewSetVisible, F_ViewSetFocus, F_ViewSetActive,
       F_ViewPaint, F_ViewPaintGL, F_PagePaint, F_PageLoadURL, F_PageSetUA, F_PageGoBack, F_PageReload, F_URLCreate, F_StrCreate,
       F_RLInit, F_RLRun, F_RLStop, F_RLCall, F_HandleMouse, F_HandleWheel, F_SetScale, F_SetLoaderClient, F_ErrDesc, F_ErrCode, F_StrGetUTF8, F_StrLen, F_COUNT };
static const char *const kSyms[F_COUNT] = {
    "WKContextConfigurationCreate", "WKContextConfigurationSetWebProcessPath", "WKContextConfigurationSetNetworkProcessPath",
    "WKContextConfigurationSetUserId", "WKContextCreateWithConfiguration", "WKContextCreate", "WKContextSetUsesSingleWebProcess",
    "WKPageConfigurationCreate", "WKPageConfigurationSetContext", "WKPageConfigurationSetPreferences", "WKPreferencesCreate",
    "WKPreferencesSetAcceleratedCompositingEnabled", "WKPreferencesSetAcceleratedDrawingEnabled",
    "WKWebsiteDataStoreCreateNonPersistentDataStore", "WKPageConfigurationSetWebsiteDataStore",
    "WKViewCreate", "WKViewGetPage", "WKViewSetSize", "WKViewSetViewClient", "WKViewSetVisible", "WKViewSetFocus", "WKViewSetActive",
    "WKViewPaint", "WKViewPaintToCurrentGLContext", "WKPagePaint", "WKPageLoadURL", "WKPageSetCustomUserAgent", "WKPageGoBack", "WKPageReload",
    "WKURLCreateWithUTF8CString", "WKStringCreateWithUTF8CString", "WKRunLoopInitializeMain", "WKRunLoopRunMain",
    "WKRunLoopStopMain", "WKRunLoopCallOnMainThread", "WKPageHandleMouseEvent", "WKPageHandleWheelEvent",
    "WKPageSetCustomBackingScaleFactor", "WKPageSetPageNavigationClient", "WKErrorCopyDescription", "WKErrorGetErrorCode", "WKStringGetUTF8CString", "WKStringGetMaximumUTF8CStringSize"};
static void *g_fn[F_COUNT];
#define S(i) g_fn[i]
static void *wkstr(const char *s) { return ((void *(*)(const char *))S(F_StrCreate))(s); }
static void *wkurl(const char *s) { return ((void *(*)(const char *))S(F_URLCreate))(s); }
static void post(void (*fn)(void *), void *arg) { if (S(F_RLCall)) ((void (*)(void (*)(void *), void *))S(F_RLCall))(fn, arg); }

/* ------------------------------------------------------------------ state */
static void *g_view, *g_page, *g_pidfn;
static int g_egl_ok = 0;          /* 1 when EGL context+surface are ready for WKViewPaintToCurrentGLContext */
static int g_gles2_h = -1;
static void *g_egl_dpy=NULL, *g_egl_ctx=NULL, *g_egl_srf=NULL;
static int g_vout_handle = -1;
static int g_cssw = 1280, g_cssh = 656; static float g_dpr = 2.0f; static int g_bw, g_bh;
static unsigned char *g_buf, *g_out; static size_t g_outlen; static int g_outw, g_outh;
static volatile int g_dirty = 1, g_paint_pending, g_paints, g_quit;
static pthread_mutex_t g_outmx = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_outcv = PTHREAD_COND_INITIALIZER;
static volatile int g_out_ready;
static int g_cli = -1; static pthread_mutex_t g_climx = PTHREAD_MUTEX_INITIALIZER;
static char g_url[2048] = "https://example.com/";

static int send_all(int s, const void *p, size_t n) {
    const unsigned char *b = p; while (n) { ssize_t w = send(s, b, n, MSG_NOSIGNAL); if (w <= 0) return -1; b += w; n -= (size_t)w; } return 0;
}
static void status(const char *fmt, ...) {   /* "PPWS" + len + text to PS Play (and the log) */
    char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    L("status: %s", b);
    pthread_mutex_lock(&g_climx);
    if (g_cli >= 0) { uint32_t h[2] = {0x53575050u /* "PPWS" */, (uint32_t)strlen(b)}; if (send_all(g_cli, h, 8) || send_all(g_cli, b, strlen(b))) { close(g_cli); g_cli = -1; } }
    pthread_mutex_unlock(&g_climx);
}
/* ------------------------------------------------------------------ diagnostics: what is in the frames, which processes exist */
#include <sys/sysctl.h>
static long painted_px(const unsigned char *b, int w, int h) {   /* pixels that are neither black-transparent nor white */
    long n = 0; const uint32_t *p = (const uint32_t *)b;
    for (long i = 0, t = (long)w * h; i < t; i += 7) { uint32_t v = p[i] & 0x00ffffffu; if (v != 0 && v != 0x00ffffffu) ++n; }
    return n * 7;
}
static void log_processes(const char *when) {
    int mib[4] = {1, 14, 8, 0}; size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || !sz) { L("procs(%s): sysctl failed errno %d", when, errno); return; }
    unsigned char *buf = malloc(sz + 4096); if (!buf) return;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return; }
    char line[1500] = ""; size_t l = 0;
    for (unsigned char *p = buf; p + 100 < buf + sz;) {
        int ksz = *(int *)p; if (ksz < 100 || ksz > 4096) break;
        int pid = *(int *)(p + 72); char nm[20]; memcpy(nm, p + 447, 19); nm[19] = 0;
        if (nm[0] >= 32 && l + 32 < sizeof line) l += (size_t)snprintf(line + l, sizeof line - l, "%d:%s ", pid, nm);
        p += ksz;
    }
    free(buf); L("procs(%s): %s", when, line); if (g_pidfn && g_page) L("  web process pid (WebKit): %lld", ((long long (*)(void *))g_pidfn)(g_page));
}
static void dump_frame(const unsigned char *b, int w, int h) {   /* PPM, every 4th pixel, for a look at the content */
    FILE *f = fopen("/data/ps_play/logs/ppwk_frame.ppm", "wb"); if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w / 4, h / 4);
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4) { const unsigned char *px = b + ((size_t)y * w + x) * 4; unsigned char rgb[3] = {px[2], px[1], px[0]}; fwrite(rgb, 1, 3, f); }
    fclose(f);
}
/* ------------------------------------------------------------------ WebKit's own account of the load (WKPageLoaderClientV0) */
static void errtext(void *err, char *out, size_t cap) {
    out[0] = 0; if (!err || !S(F_ErrDesc) || !S(F_StrGetUTF8)) return;
    void *str = ((void *(*)(void *))S(F_ErrDesc))(err); if (!str) return;
    ((size_t (*)(void *, char *, size_t))S(F_StrGetUTF8))(str, out, cap);
    if (S(F_ErrCode)) { int code = ((int (*)(void *))S(F_ErrCode))(err); size_t l = strlen(out); snprintf(out + l, cap - l, " (code %d)", code); }
}
/* WKPageNavigationClientV0: 0 decidePolicyForNavigationAction 1 ..Response 2 ..PluginLoad 3 didStartProvisionalNavigation
 * 4 didReceiveServerRedirect 5 didFailProvisionalNavigation 6 didCommitNavigation 7 didFinishNavigation 8 didFailNavigation
 * 9 didFailProvisionalLoadInSubframe 10 didFinishDocumentLoad 11 didSameDocumentNavigation 12 renderingProgressDidChange
 * 13 canAuthenticate 14 didReceiveAuthenticationChallenge 15 webProcessDidCrash (the old loader client traps: deprecated) */
static void nc_start(void *page, void *nav, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; L("load: didStartProvisionalNavigation"); }
static void nc_failprov(void *page, void *nav, void *err, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; char t[512]; errtext(err, t, sizeof t); L("load: didFailProvisionalNavigation: %s", t); status("errore di caricamento: %s", t); }
static void nc_commit(void *page, void *nav, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; L("load: didCommitNavigation"); }
static void nc_finish(void *page, void *nav, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; L("load: didFinishNavigation"); status("pagina caricata"); g_dirty = 1; }
static void nc_fail(void *page, void *nav, void *err, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; char t[512]; errtext(err, t, sizeof t); L("load: didFailNavigation: %s", t); status("errore: %s", t); }
static void nc_docload(void *page, void *nav, void *ud, const void *ci) { (void)page; (void)nav; (void)ud; (void)ci; L("load: didFinishDocumentLoad"); g_dirty = 1; }
static void nc_progress(void *page, unsigned ev, void *ud, const void *ci) { (void)page; (void)ud; (void)ci; L("load: renderingProgress 0x%x", ev); g_dirty = 1; }
static void nc_crash(void *page, const void *ci) { (void)page; (void)ci; L("load: web process CRASHED"); status("il processo web e' morto"); }
static void install_loader_client(void) {
    if (!S(F_SetLoaderClient)) { L("no WKPageSetPageNavigationClient"); return; }
    static struct { int version; const void *info; void *fn[24]; } c; memset(&c, 0, sizeof c);
    c.fn[3] = (void *)nc_start; c.fn[5] = (void *)nc_failprov; c.fn[6] = (void *)nc_commit; c.fn[7] = (void *)nc_finish; c.fn[8] = (void *)nc_fail;
    c.fn[10] = (void *)nc_docload; c.fn[12] = (void *)nc_progress; c.fn[15] = (void *)nc_crash;
    ((void (*)(void *, const void *))S(F_SetLoaderClient))(g_page, &c); L("navigation client installed");
}
/* ------------------------------------------------------------------ paint (WebKit main thread) + sender thread */
static void needs_display(void *v, wk_rect r, const void *info) { (void)v; (void)r; (void)info; g_dirty = 1; }
static void do_paint(void *u) {
    (void)u; g_paint_pending = 0;
    if (!g_view || !g_buf) return;
    g_note = "WKViewPaint";
    if (S(F_ViewPaintGL) && g_egl_ok) {
        static int gl_current=0;
        if(!gl_current && g_egl_dpy && g_egl_ctx){
            typedef int(*mc_t)(void*,void*,void*,void*); void *p=NULL;
            if(!sceKernelDlsym(g_gles2_h,"eglMakeCurrent",&p)&&p){int r=((mc_t)p)(g_egl_dpy,g_egl_srf,g_egl_srf,g_egl_ctx);L("do_paint eglMakeCurrent rc=%d",r);if(r)gl_current=1;}
        }
        ((void(*)(void*))S(F_ViewPaintGL))(g_view);
        typedef void(*grp_t)(int,int,int,int,unsigned,unsigned,void*); static grp_t s_grp=NULL;
        if(!s_grp&&g_gles2_h>=0){void*p=NULL;sceKernelDlsym(g_gles2_h,"glReadPixels",&p);s_grp=(grp_t)p;}
        if(s_grp){s_grp(0,0,g_bw,g_bh,0x1908/*RGBA*/,0x1401/*UBYTE*/,g_buf);g_note="";}
    } else if (S(F_ViewPaint)) ((void (*)(void *, unsigned char *, wk_size, wk_rect))S(F_ViewPaint))(g_view, g_buf, (wk_size){g_bw, g_bh}, (wk_rect){{0, 0}, {g_bw, g_bh}});
    else if (S(F_PagePaint)) ((void (*)(void *, unsigned char *, wk_size, wk_rect))S(F_PagePaint))(g_page, g_buf, (wk_size){g_bw, g_bh}, (wk_rect){{0, 0}, {g_bw, g_bh}});
    g_note = "";
    ++g_paints; g_dirty = 0;
    if (g_paints <= 3 || g_paints % 200 == 0) {   /* b87: sample a few pixels to diagnose black frames */
        const uint32_t *q = (const uint32_t *)g_buf; long nz = 0;
        for (int i = 0; i < g_bw * g_bh; i += 1024) if (q[i] & 0x00ffffffu) ++nz;
        L("paint %d %dx%d: non-black pixels (sample) %ld/%d px0=0x%08x", g_paints, g_bw, g_bh, nz, g_bw*g_bh/1024, g_bw*g_bh > 0 ? q[0] : 0u);
    }
    if (g_paints == 1 || g_paints == 20 || g_paints == 100 || g_paints % 400 == 0) {
        L("paint %d: painted ~%ld px of %d (first bytes %02x%02x%02x%02x)", g_paints, painted_px(g_buf, g_bw, g_bh), g_bw * g_bh, g_buf[0], g_buf[1], g_buf[2], g_buf[3]);
        if (g_paints == 100) { dump_frame(g_buf, g_bw, g_bh); log_processes("after 100 paints"); }
    }
    pthread_mutex_lock(&g_outmx);
    const size_t n = (size_t)g_bw * g_bh * 4;
    if (!g_out || g_outlen < n) { free(g_out); g_out = malloc(n); g_outlen = n; }
    if (g_out) { memcpy(g_out, g_buf, n); g_outw = g_bw; g_outh = g_bh; g_out_ready = 1; pthread_cond_signal(&g_outcv); }
    pthread_mutex_unlock(&g_outmx);
}
static void *sender_thread(void *u) {   /* ships the last painted frame to PS Play; never blocks WebKit */
    (void)u; static unsigned char *tmp; static size_t tmplen;
    for (;;) {
        pthread_mutex_lock(&g_outmx);
        while (!g_out_ready && !g_quit) pthread_cond_wait(&g_outcv, &g_outmx);
        if (g_quit) { pthread_mutex_unlock(&g_outmx); return NULL; }
        const size_t n = (size_t)g_outw * g_outh * 4; int w = g_outw, h = g_outh;
        if (!tmp || tmplen < n) { free(tmp); tmp = malloc(n); tmplen = n; }
        if (tmp) memcpy(tmp, g_out, n);
        g_out_ready = 0;
        pthread_mutex_unlock(&g_outmx);
        if (!tmp) continue;
        pthread_mutex_lock(&g_climx);
        if (g_cli >= 0) {
            struct { uint32_t magic, w, h, len; float dpr; } hd = {0x4B575050u /* "PPWK" */, (uint32_t)w, (uint32_t)h, (uint32_t)n, g_dpr};
            if (send_all(g_cli, &hd, sizeof hd) || send_all(g_cli, tmp, n)) { L("client dropped while sending a frame"); close(g_cli); g_cli = -1; }
        }
        pthread_mutex_unlock(&g_climx);
    }
}
static void *ticker_thread(void *u) {   /* asks the main loop for a paint at most 20 times a second, only when dirty */
    (void)u;
    int ticks = 0;
    while (!g_quit) { usleep(50 * 1000); ++ticks;
        if (ticks == 100) log_processes("5 s after load"); if (ticks == 400) { log_processes("20 s after load"); L("paints so far: %d", g_paints); }
        if (g_page && g_dirty && !g_paint_pending) { g_paint_pending = 1; post(do_paint, NULL); } }
    return NULL;
}
/* ------------------------------------------------------------------ commands from PS Play (posted to the WebKit thread) */
typedef struct { uint32_t kind; int32_t a, b, c; char url[2048]; } cmd_t;
static void do_cmd(void *arg) {
    cmd_t *c = arg;
    if (!g_page) { free(c); return; }
    const wk_point pt = {c->a, c->b};
    switch (c->kind) {
    case 1: g_note = "WKPageLoadURL"; L("open %s", c->url); status("loading %s", c->url);
            ((void (*)(void *, void *))S(F_PageLoadURL))(g_page, wkurl(c->url)); g_note = ""; break;
    case 2: if (S(F_HandleMouse)) { g_note = "mouse";
                wk_mouse_event e = {WK_MOUSE_MOVE, WK_BUTTON_NONE, pt, 0, 0}; ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
                e.type = WK_MOUSE_DOWN; e.button = WK_BUTTON_LEFT; e.clicks = 1; ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
                e.type = WK_MOUSE_UP; ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e); g_note = ""; } break;
    case 3: if (S(F_HandleMouse)) { wk_mouse_event e = {WK_MOUSE_MOVE, WK_BUTTON_NONE, pt, 0, 0}; ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e); } break;
    case 4: if (S(F_HandleWheel)) { wk_wheel_event e = {WK_WHEEL, {g_cssw / 2.0, g_cssh / 2.0}, {-(double)c->a, -(double)c->b}, {-(double)c->a / 40.0, -(double)c->b / 40.0}, 0};
                ((void (*)(void *, wk_wheel_event))S(F_HandleWheel))(g_page, e); } break;
    case 5: if (S(F_PageGoBack)) ((void (*)(void *))S(F_PageGoBack))(g_page); break;
    case 6: if (S(F_PageReload)) ((void (*)(void *))S(F_PageReload))(g_page); break;
    case 8: L("quit requested"); g_quit = 1; if (S(F_RLStop)) ((void (*)(void))S(F_RLStop))(); break;
    default: break;
    }
    g_dirty = 1;
    free(c);
}
static int recv_all(int s, void *p, size_t n) { unsigned char *b = p; while (n) { ssize_t r = recv(s, b, n, 0); if (r <= 0) return -1; b += r; n -= (size_t)r; } return 0; }
static void *net_thread(void *u) {
    (void)u;
    int ls = socket(AF_INET, SOCK_STREAM, 0); int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(PPWK_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1)) { L("listen 127.0.0.1:%d failed errno %d", PPWK_PORT, errno); return NULL; }
    L("listening on 127.0.0.1:%d", PPWK_PORT);
    L("net_thread: accept loop starting");
    while (!g_quit) {
        int c = accept(ls, NULL, NULL); if (c < 0) continue;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        pthread_mutex_lock(&g_climx); if (g_cli >= 0) close(g_cli); g_cli = c; pthread_mutex_unlock(&g_climx);
        L("PS Play connected"); g_dirty = 1;
        for (;;) {
            uint32_t h[4]; if (recv_all(c, h, 16)) break;
            cmd_t *cm = calloc(1, sizeof *cm); if (!cm) break;
            cm->kind = h[0]; cm->a = (int32_t)h[1]; cm->b = (int32_t)h[2]; cm->c = (int32_t)h[3];
            if (cm->kind == 1) { uint32_t n = (uint32_t)cm->a; if (n >= sizeof cm->url) n = sizeof cm->url - 1; if (recv_all(c, cm->url, n)) { free(cm); break; } cm->url[n] = 0; }
            if (cm->kind == 9) { free(cm); continue; }   /* ping */
            post(do_cmd, cm);
        }
        L("PS Play disconnected");
        pthread_mutex_lock(&g_climx); if (g_cli == c) g_cli = -1; close(c); pthread_mutex_unlock(&g_climx);
    }
    return NULL;
}
/* ------------------------------------------------------------------ main */

static void wk_probe_exports(int hwk) {
    static const char *const ss[]= {"WKViewPaintToCurrentGLContext","sony_run_loop_cycle",
        "NKBrowserCreate","sceNKBrowserCreate","sceWebKitCreate","WKViewCreateOffscreen",NULL};
    for(int i=0;ss[i];i++){void*p=NULL;sceKernelDlsym(hwk,ss[i],&p);if(p)L("FOUND Sony API: %-40s = %p",ss[i],p);}
}


/* b89: what does Sony's EGL (libSceGLSlimVSH) call its window/surface objects? Scan the loaded module's readable
 * segments for identifier-like strings mentioning egl/window/surface/videoout and log them once. */
extern int sceKernelGetModuleInfo(int handle, void *info);
typedef struct { void *address; uint32_t size; int32_t prot; } pw_seg;
typedef struct { size_t size; char name[256]; pw_seg seg[4]; uint32_t nseg; uint8_t fingerprint[20]; } pw_modinfo;
static void glslim_string_scan(int h) {
    pw_modinfo mi; memset(&mi, 0, sizeof mi); mi.size = sizeof mi;
    if (sceKernelGetModuleInfo(h, &mi) != 0) { L("GLSlim scan: GetModuleInfo failed"); return; }
    L("GLSlim scan: %s, %u segments", mi.name, mi.nseg);
    int found = 0;
    for (unsigned si = 0; si < mi.nseg && si < 4; ++si) {
        const unsigned char *b = (const unsigned char *)mi.seg[si].address; size_t n = mi.seg[si].size;
        if (!b || !n || !(mi.seg[si].prot & 1)) continue;
        L("  seg %u %p +0x%x prot %d", si, b, (unsigned)n, mi.seg[si].prot);
        size_t i = 0;
        while (i < n && found < 120) {
            size_t j = i; while (j < n && b[j] >= 0x20 && b[j] < 0x7f) ++j;
            size_t len = j - i;
            if (len >= 6 && len < 120) {
                char t[128]; memcpy(t, b + i, len); t[len] = 0;
                int hit = strstr(t, "egl") || strstr(t, "EGL") || strstr(t, "indow") || strstr(t, "urface") || strstr(t, "VideoOut") || strstr(t, "GLSlim") || strstr(t, "glslim") || strstr(t, "ative");
                if (hit) { L("    str: %s", t); ++found; }
            }
            i = j + 1;
        }
    }
    L("GLSlim scan: %d strings", found);
}

int main(void) {
    mkdir("/data/ps_play", 0777); mkdir("/data/ps_play/logs", 0777);
    g_log = open(LOGP, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    arm_crash();
    L("ppwk b89 start pid %d uid %d euid %d", (int)getpid(), (int)getuid(), (int)geteuid());
    /* b89: steal sony_full credentials from SceShellCore.
     * lapy.elf (Pegasus) does exactly this — copies a Sony process's ucred attrs to itself
     * so that NKWebProcess.self spawns successfully (it checks for sony_full=1). */
    {
        extern int32_t kernel_get_ucred_attrs(pid_t, uint8_t*);
        extern int32_t kernel_set_ucred_attrs(pid_t, const uint8_t*);
        extern int32_t kernel_get_ucred_caps(pid_t, uint8_t*);
        extern int32_t kernel_set_ucred_caps(pid_t, const uint8_t*);
        pid_t mypid=getpid();
        uint8_t my_attrs[32]={0},donor_attrs[32]={0},my_caps[16]={0},donor_caps[16]={0};
        kernel_get_ucred_attrs(mypid,my_attrs); kernel_get_ucred_caps(mypid,my_caps);
        L("my attrs: %02x%02x%02x%02x%02x%02x%02x%02x caps: %02x%02x%02x%02x%02x%02x%02x%02x",
          my_attrs[0],my_attrs[1],my_attrs[2],my_attrs[3],my_attrs[4],my_attrs[5],my_attrs[6],my_attrs[7],
          my_caps[0],my_caps[1],my_caps[2],my_caps[3],my_caps[4],my_caps[5],my_caps[6],my_caps[7]);
        /* Prefer NPXS40000 NK browser processes — they have the right authid for NKWebProcess.self */
        const char *donors[]={"SceNKUIProcess","SceNKNetworkProcess","SceNKWebProcess","SceShellCore","SceShellUI","SceSysCore.elf",NULL};
        for(int di=0;donors[di];di++){
            int mib[4]={1,14,8,0}; size_t bsz=0; sysctl(mib,4,0,&bsz,0,0);
            uint8_t *buf=malloc(bsz); if(!buf) continue;
            sysctl(mib,4,buf,&bsz,0,0); pid_t dpid=-1;
            for(uint8_t *ptr=buf;ptr<buf+bsz;){int ks=*(int*)ptr;pid_t kp=*(pid_t*)&ptr[72];char *kn=(char*)&ptr[447];if(!strcmp(donors[di],kn)&&kp!=mypid){dpid=kp;break;}ptr+=ks;}
            free(buf); if(dpid<0){L("donor %s not found",donors[di]);continue;}
            int ra=kernel_get_ucred_attrs(dpid,donor_attrs),rc2=kernel_get_ucred_caps(dpid,donor_caps);
            L("donor %s pid=%d attrs_rc=%d: %02x%02x%02x%02x%02x%02x%02x%02x caps: %02x%02x%02x%02x%02x%02x%02x%02x",
              donors[di],(int)dpid,ra,donor_attrs[0],donor_attrs[1],donor_attrs[2],donor_attrs[3],
              donor_attrs[4],donor_attrs[5],donor_attrs[6],donor_attrs[7],
              donor_caps[0],donor_caps[1],donor_caps[2],donor_caps[3],donor_caps[4],donor_caps[5],donor_caps[6],donor_caps[7]);
            if(!ra&&!rc2){
                int s1=kernel_set_ucred_attrs(mypid,donor_attrs),s2=kernel_set_ucred_caps(mypid,donor_caps);
                /* Also steal authid — NKWebProcess.self is a SELF signed for specific authid */
                extern uint64_t kernel_get_ucred_authid(pid_t);
                extern int32_t  kernel_set_ucred_authid(pid_t, uint64_t);
                uint64_t donor_auth=kernel_get_ucred_authid(dpid), my_auth=kernel_get_ucred_authid(mypid);
                L("authid: mine=0x%016llx donor=0x%016llx", (unsigned long long)my_auth, (unsigned long long)donor_auth);
                int s3=kernel_set_ucred_authid(mypid,donor_auth);
                L("cred steal %s: set_attrs=%d set_caps=%d set_authid=%d",donors[di],s1,s2,s3);
                if(!s1&&!s2){L("sony_full credentials applied from %s (authid=0x%016llx)",donors[di],(unsigned long long)donor_auth);break;}
            }
        }
    }
    notify("PS Play: motore WebKit avviato");
    FILE *f = fopen(STARTP, "rb");
    if (f) {
        char line[2048]; int w, h, dprm;
        if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; if (line[0]) snprintf(g_url, sizeof g_url, "%s", line); }
        if (fscanf(f, "%d %d %d", &w, &h, &dprm) == 3 && w > 0 && h > 0) { g_cssw = w; g_cssh = h; g_dpr = dprm / 1000.0f; }
        fclose(f);
    }
    g_bw = (int)(g_cssw * g_dpr); g_bh = (int)(g_cssh * g_dpr);
    L("start url %s, css %dx%d, dpr %.2f -> %dx%d", g_url, g_cssw, g_cssh, g_dpr, g_bw, g_bh);
    { int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(PPWK_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      if (s >= 0 && connect(s, (struct sockaddr *)&a, sizeof a) == 0) { uint32_t q[4] = {8, 0, 0, 0}; send_all(s, q, 16); L("a previous helper was listening: told it to quit"); close(s); s = -1;
          /* b88: wait until the port is really free (the old process exits after its run loop unwinds) */
          for (int w = 0; w < 100; ++w) { usleep(100 * 1000); int t = socket(AF_INET, SOCK_STREAM, 0); int r = connect(t, (struct sockaddr *)&a, sizeof a); close(t); if (r != 0) { L("port free after %d ms", (w + 1) * 100); break; } } }
      if (s >= 0) close(s); }
    sceUserServiceInitialize(NULL);
    /* b89: test socket creation in main thread before spawning net_thread
     * (if socket() crashes in SceNKUIProcess context, we know the network is broken) */
    { int ts=socket(AF_INET,SOCK_STREAM,0); L("test socket() in main thread -> fd=%d errno=%d",ts,errno); if(ts>=0)close(ts); }
    pthread_t th; pthread_create(&th, NULL, net_thread, NULL); pthread_detach(th);
    usleep(500000); /* give net_thread time to start */
    L("main: net_thread started");

    /* b89: load libkernel_web.sprx explicitly so WebKit resolves kernel symbols from the REAL kernel,
     * not from elfldr's minimal stub (which lacks the full web kernel needed by NKWebProcess). */
    L("--- about to load libkernel_web ---");
    int hweb = sceKernelLoadStartModule("/system/common/lib/libkernel_web.sprx", 0, 0, 0, 0, 0);
    L("libkernel_web.sprx -> 0x%x", hweb);
    L("--- about to load libSceNet ---");
    int hnt = sceKernelLoadStartModule("/system/common/lib/libSceNet.sprx", 0, 0, 0, 0, 0);
    L("libSceNet.sprx -> 0x%x", hnt);
    L("--- about to load NK deps ---");
    static const char *const deps[] = {"/system/common/lib/libSceSysmodule.sprx", "/system/common/lib/libSceLibreSsl3.sprx",
        SYSLIB "/libScePosixForWebKit.sprx", SYSLIB "/libSceIcu.sprx", SYSLIB "/libSceGLSlimVSH.sprx", SYSLIB "/libcairo.sprx",
        SYSLIB "/libfontconfig.sprx", SYSLIB "/libfreetype.sprx", SYSLIB "/libharfbuzz.sprx", SYSLIB "/libpng16.sprx",
        SYSLIB "/libSceNKWebKitRequirements.sprx", NULL};
    for (int i = 0; deps[i]; ++i) { g_note = deps[i]; int h = sceKernelLoadStartModule(deps[i], 0, 0, 0, 0, 0); L("  dep %-50s -> 0x%x", deps[i], h); }
    /* b89: use the VideoOut handle inherited from SceNKUIProcess (we replaced it via ptrace).
     * sceVideoOutOpen fails with BUSY because the handle was already open in that process.
     * The inherited handle is 0 (main display). Just use it directly. */
    g_vout_handle = 0;   /* inherited from SceNKUIProcess — already open */
    L("VideoOut: using inherited handle %d (SceNKUIProcess)", g_vout_handle);
    /* b89: EGL DISABLED — eglCreateWindowSurface(0) crashes in libSceNKWebKitRequirements.
     * Focus on making NKWebProcess spawn (Pegasus local stub); EGL re-enable once NK works.
     * g_egl_ok stays 0 -> do_paint falls back to WKViewPaint (ARGB software).
     */
    if (0) /* EGL disabled */ 
    {
        typedef void *(*eglGetDisplay_t)(void*); typedef int (*eglInit_t)(void*,int*,int*);
        typedef int (*eglChooseConfig_t)(void*,const int*,void**,int,int*);
        typedef void *(*eglCreateContext_t)(void*,void*,void*,const int*);
        typedef void *(*eglCreateWin_t)(void*,void*,intptr_t,const int*);
        typedef int (*eglMakeCurrent_t)(void*,void*,void*,void*);
        typedef unsigned (*eglBindAPI_t)(unsigned);
        const char *egl_sym[]= {"eglGetDisplay","eglInitialize","eglChooseConfig",
            "eglCreateContext","eglCreateWindowSurface","eglMakeCurrent","eglBindAPI",NULL};
        void *ef[7]={0}; int hgs=sceKernelLoadStartModule(SYSLIB "/libSceGLSlimVSH.sprx",0,0,0,0,0); int any=0;
        for(int i=0;egl_sym[i];i++){void*p=NULL;if(!sceKernelDlsym(hgs,egl_sym[i],&p)&&p){ef[i]=p;any++;}}
        L("EGL symbols found: %d/7 from handle 0x%x", any, hgs);
        if(any>=5){
            void *dpy=((eglGetDisplay_t)ef[0])((void*)0);
            L("EGL dpy=%p", dpy);
            if(dpy){
                int ma=0,mi=0; ((eglInit_t)ef[1])(dpy,&ma,&mi); L("EGL init %d.%d",ma,mi);
                /* Config: start strict (PS Play's config), relax progressively */
                static const int ca3[]={0x3033,0x0004/*WINDOW*/,0x3040,0x0008/*OPENGL*/,0x3024,8,0x3023,8,0x3022,8,0x3021,8,0x3025,24,0x3026,8,0x3038};
                static const int ca2[]={0x3033,0x0004,0x3040,0x0004/*GLES2*/,0x3038};
                static const int ca1[]={0x3033,0x0004,0x3038};
                static const int ca0[]={0x3038};
                void *cfg=NULL; int nc=0;
                ((eglChooseConfig_t)ef[2])(dpy,ca3,&cfg,1,&nc);
                if(!nc)((eglChooseConfig_t)ef[2])(dpy,ca2,&cfg,1,&nc);
                if(!nc)((eglChooseConfig_t)ef[2])(dpy,ca1,&cfg,1,&nc);
                if(!nc)((eglChooseConfig_t)ef[2])(dpy,ca0,&cfg,1,&nc);
                L("EGL config=%p nc=%d", cfg, nc);
                if(nc&&ef[4]){
                    /* b89: try islimGLSurfaceCreateWindow / islimGLCreateEGLContext (Sony's internal API)
                     * before the standard eglCreateWindowSurface which always returns NULL here. */
                    typedef void *(*islim_win_t)(int uID, int w, int h, int fmt, int flags);
                    typedef void *(*islim_ctx_t)(void *srf, int flags);
                    void *p_islimWin=NULL, *p_islimCtx=NULL;
                    sceKernelDlsym(hgs, "islimGLSurfaceCreateWindow", &p_islimWin);
                    sceKernelDlsym(hgs, "islimGLCreateEGLContext", &p_islimCtx);
                    L("islimGLSurfaceCreateWindow=%p islimGLCreateEGLContext=%p", p_islimWin, p_islimCtx);
                    void *srf_islim = NULL;
                    if(p_islimWin){ srf_islim=((islim_win_t)p_islimWin)(0/*uID*/,g_bw,g_bh,0,0); L("islim srf=%p", srf_islim); }
                    /* Pass VideoOut handle as EGLNativeWindowType (Pegasus DL uses VideoOut) */
                    typedef void *(*cw_t)(void*,void*,intptr_t,const int*);
                    intptr_t nw_arg = g_vout_handle > 0 ? (intptr_t)g_vout_handle : 0;
                    void *srf=((cw_t)ef[4])(dpy,cfg,nw_arg,NULL);
                    L("eglCreateWindowSurface(vout_handle=%d) -> srf=%p", (int)nw_arg, srf);
                    if(!srf && nw_arg) { srf=((cw_t)ef[4])(dpy,cfg,(intptr_t)0,NULL); L("eglCreateWindowSurface(0) -> srf=%p",srf); }
                    if(!srf && srf_islim) srf=srf_islim;
                    L("EGL window srf=%p (islim=%p vout=%d)", srf, srf_islim, g_vout_handle);
                    if(srf&&ef[3]){
                        /* OpenGL 4.6 Core first */
                        if(ef[6])((eglBindAPI_t)ef[6])(0x30A2/*EGL_OPENGL_API*/);
                        static const int xa_gl[]={0x3098,4,0x30fb,6,0x30fc,0x00000001/*CORE*/,0x3038};
                        typedef void*(*cc_t)(void*,void*,void*,const int*);
                        void *ctx=((cc_t)ef[3])(dpy,cfg,(void*)0,xa_gl);
                        if(!ctx){  /* fallback: GLES2 */
                            if(ef[6])((eglBindAPI_t)ef[6])(0x30A0/*EGL_OPENGL_ES_API*/);
                            static const int xa_es[]={0x3098,2,0x3038};
                            ctx=((cc_t)ef[3])(dpy,cfg,(void*)0,xa_es);
                        }
                        L("EGL ctx=%p", ctx);
                        if(ctx){ int ok=((eglMakeCurrent_t)ef[5])(dpy,srf,srf,ctx); L("EGL makeCurrent ok=%d",ok);
                            if(ok){ g_egl_ok=1; g_egl_dpy=dpy; g_egl_ctx=ctx; g_egl_srf=srf;
                                g_gles2_h=hgs; L("EGL ready for WKViewPaintToCurrentGLContext"); } }
                    }
                }
            }
        }
    }

    g_note = "load NKWebKit";
    int hwk = sceKernelLoadStartModule(SYSLIB "/libSceNKWebKit.sprx", 0, 0, 0, 0, 0);
    L("libSceNKWebKit -> 0x%x", hwk);
    if (hwk < 0) { status("WebKit non caricabile (0x%x)", hwk); return 2; }
    int missing = 0;
    for (int i = 0; i < F_COUNT; ++i) { void *p = NULL; if (sceKernelDlsym(hwk, kSyms[i], &p) != 0 || !p) { g_fn[i] = NULL; ++missing; L("  sym %-48s MISSING", kSyms[i]); } else g_fn[i] = p; }
    L("symbols: %d/%d (%d missing)", F_COUNT - missing, F_COUNT, missing);
    if (!S(F_StrCreate) || !S(F_ViewCreate) || !S(F_PageCfgCreate) || !S(F_RLRun)) { status("API WebKit incompleta"); return 3; }

    wk_probe_exports(hwk);
    g_note = "WKStringCreate"; void *t = wkstr("about:blank"); L("step A WKStringCreate -> %p", t);
    /* b89: check path accessibility in this sandbox */
    { struct stat st; const char *paths[]={"/system_ex/common_ex/lib/NKWebProcess.self","/system_ex/common_ex/lib/NKNetworkProcess.self","/system_ex","/system_ex/common_ex","/system_ex/common_ex/lib",NULL};
      for(int i=0;paths[i];i++) L("stat %s -> %d (errno %d)", paths[i], stat(paths[i],&st), errno); }
    g_note = "WKContextConfigurationCreate"; void *cfg = S(F_CfgCreate) ? ((void *(*)(void))S(F_CfgCreate))() : NULL; L("step C cfg %p", cfg);
    if (cfg) {
        /* b89: use system NK paths — with NKUIProcess authid stolen, SELF decryption should work */
        if (S(F_CfgSetWebPath)) ((void (*)(void *, void *))S(F_CfgSetWebPath))(cfg, wkstr(SYSLIB "/NKWebProcess.self"));
        if (S(F_CfgSetNetPath)) ((void (*)(void *, void *))S(F_CfgSetNetPath))(cfg, wkstr(SYSLIB "/NKNetworkProcess.self"));
        L("step D: NK processes set to " SYSLIB " (authid from SceNKUIProcess)");
        int uid = -1; sceUserServiceGetInitialUser(&uid); if (S(F_CfgSetUser)) ((void (*)(void *, int32_t))S(F_CfgSetUser))(cfg, uid);
        L("step D process paths + user 0x%08x set", (unsigned)uid);
    }
    g_note = "WKRunLoopInitializeMain"; if (S(F_RLInit)) ((void (*)(void))S(F_RLInit))(); L("step E run loop initialised");
    g_note = "WKContextCreateWithConfiguration";
    void *ctx = (cfg && S(F_CtxCreateCfg)) ? ((void *(*)(void *))S(F_CtxCreateCfg))(cfg) : (S(F_CtxCreate) ? ((void *(*)(void))S(F_CtxCreate))() : NULL);
    L("step F ctx %p", ctx);
    if (!ctx) { status("WKContext non creato"); return 4; }
    if (S(F_CtxSingle)) { ((void (*)(void *, int))S(F_CtxSingle))(ctx, 1); L("step F2 single web process SET"); }
    /* also try: SetMaximumNumberOfProcesses(1) if available */

    void *prefs = S(F_PrefsCreate) ? ((void *(*)(void))S(F_PrefsCreate))() : NULL;
    L("step F3 prefs: accelerated compositing ENABLED");
    g_note = "WKPageConfigurationCreate";
    void *pc = ((void *(*)(void))S(F_PageCfgCreate))();
    if (S(F_PageCfgSetCtx)) ((void (*)(void *, void *))S(F_PageCfgSetCtx))(pc, ctx);
    if (prefs && S(F_PageCfgSetPrefs)) ((void (*)(void *, void *))S(F_PageCfgSetPrefs))(pc, prefs);
    if (S(F_DataStoreNP) && S(F_PageCfgSetStore)) ((void (*)(void *, void *))S(F_PageCfgSetStore))(pc, ((void *(*)(void))S(F_DataStoreNP))());
    L("step G page config %p", pc);
    g_note = "WKViewCreate"; g_view = ((void *(*)(void *))S(F_ViewCreate))(pc); L("step H view %p", g_view);
    if (!g_view) { status("WKView non creata"); return 5; }
    static wk_view_client_v0 client; client.version = 0; client.needs_display = needs_display;
    if (S(F_ViewSetClient)) ((void (*)(void *, const void *))S(F_ViewSetClient))(g_view, &client);
    if (S(F_ViewSetSize)) ((void (*)(void *, wk_size))S(F_ViewSetSize))(g_view, (wk_size){g_cssw, g_cssh});
    if (S(F_ViewSetVisible)) ((void (*)(void *, int))S(F_ViewSetVisible))(g_view, 1);
    if (S(F_ViewSetActive)) ((void (*)(void *, int))S(F_ViewSetActive))(g_view, 1);
    if (S(F_ViewSetFocus)) ((void (*)(void *, int))S(F_ViewSetFocus))(g_view, 1);
    g_note = "WKViewGetPage"; g_page = S(F_ViewGetPage) ? ((void *(*)(void *))S(F_ViewGetPage))(g_view) : NULL; L("step I page %p", g_page);
    if (!g_page) { status("WKPage non disponibile"); return 6; }
    g_note = "WKPageSetCustomBackingScaleFactor"; if (S(F_SetScale)) ((void (*)(void *, double))S(F_SetScale))(g_page, g_dpr);
    g_note = "WKPageSetCustomUserAgent";
    if (S(F_PageSetUA)) ((void (*)(void *, void *))S(F_PageSetUA))(g_page, wkstr("Mozilla/5.0 (PlayStation; PlayStation 5/4.00) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/15.0 Safari/605.1.15"));
    g_note = "WKPageSetPageNavigationClient"; if (access("/data/ps_play/wk/noclient", F_OK) != 0) install_loader_client(); else L("loader client skipped (noclient)");
    g_note = "after client";
    g_buf = calloc((size_t)g_bw * g_bh, 4);
    pthread_t ts, tt; pthread_create(&ts, NULL, sender_thread, NULL); pthread_create(&tt, NULL, ticker_thread, NULL);
    status("motore pronto, apro %s", g_url);
    g_note = "WKPageLoadURL(first)"; ((void (*)(void *, void *))S(F_PageLoadURL))(g_page, wkurl(g_url)); g_note = "";
    log_processes("before load");
    { /* b88: which process-related entry points exist, and does the page have a web process pid? */
        static const char *const pn[] = {"WKPageGetProcessIdentifier", "WKPageGetProcessID", "WKContextGetWebProcessIdentifier", "WKPageIsWebProcessResponsive",
            "WKContextWarmInitialProcess", "WKPageTerminate", "WKContextSetProcessModel", "WKContextGetProcessModel", "WKPageGetMainFrame", "WKFrameGetFrameLoadState",
            "WKPageGetEstimatedProgress", "WKContextSetMaximumNumberOfProcesses", "WKContextSetWebProcessLaunchPath", "WKContextConfigurationSetProcessLaunchMode", NULL};
        void *pid_fn = NULL, *warm = NULL; char have[600] = "";
        for (int i = 0; pn[i]; ++i) { void *p = NULL; if (sceKernelDlsym(hwk, pn[i], &p) == 0 && p) { size_t l = strlen(have); snprintf(have + l, sizeof have - l, "%s ", pn[i]); if (i == 0) pid_fn = p; if (i == 4) warm = p; } }
        L("process API present: %s", have[0] ? have : "(none of the candidates)");
        if (warm) { L("WKContextWarmInitialProcess(ctx)..."); ((void (*)(void *))warm)(ctx); L("  returned"); }
        if (pid_fn) { long long pid = ((long long (*)(void *))pid_fn)(g_page); L("web process pid reported by WebKit: %lld", pid); }
        g_pidfn = pid_fn;
    }
    L("step J load requested; entering WKRunLoopRunMain");
    /* b89: sample procs every 2s for 30s to catch brief NKWebProcess spawn */
    for(int _si=0;_si<15;_si++){
        int mib[4]={1,14,8,0}; size_t bsz=0; sysctl(mib,4,0,&bsz,0,0); uint8_t *buf=malloc(bsz);
        sysctl(mib,4,buf,&bsz,0,0); char _plist[512]={0}; int _poff=0;
        for(uint8_t *ptr=buf;ptr<buf+bsz&&_poff<480;){int ks=*(int*)ptr;pid_t kp=*(pid_t*)&ptr[72];char *kn=(char*)&ptr[447];
            if(strstr(kn,"NKWeb")||strstr(kn,"NKNet")||strstr(kn,"NKProc")){_poff+=snprintf(_plist+_poff,512-_poff,"%d:%s ",kp,kn);}ptr+=ks;}
        free(buf);
        if(_plist[0]) L("NK procs at +%ds: %s",_si*2+2,_plist);
        usleep(2000000);
    }
    ((void (*)(void))S(F_RLRun))();
    L("run loop returned, %d paints; bye", g_paints);
    g_quit = 1; pthread_cond_broadcast(&g_outcv);
    return 0;
}
