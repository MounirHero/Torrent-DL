/* PS Play b52 - system WebKit test mode (the WebKit route, see the handoff).
 * Phase 1 (wk_probe_run): lists the system modules, makes the WebKit files visible in PS Play's sandbox (nullfs mount,
 *   read-only, like the analysed app), loads the 12 WebKit libraries by name and checks WebKit's PlayStation C API.
 * Phase 2 (wk_probe2_start, may close the app): a real WebKit page shown FULL SCREEN in PS Play's browser at the TV's
 *   resolution (CSS viewport = the browser area, backing scale = display width / 1920, adaptive), address bar / clicks /
 *   pointer / scroll / back / reload go to WebKit; logs frames, paint times and WebKit processes for 30 s, saves two PNG
 *   frames. Every step is written to disk BEFORE it runs, so a crash leaves the exact step in the report.
 * Report page (wk_probe_report_html): both reports + thumbnails of the frames, shown in the PS Play browser.
 * Files: /data/ps_play/webkit_probe.txt, webkit_probe2.txt, webkit_frame1.png, webkit_frame2.png; log tag "webkit". */
#include <dirent.h>
#include <dlfcn.h>
#include <signal.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>

/* b52: the method of the analysed system-WebKit app (see the handoff): the WebKit files of /system_ex/common_ex/lib are
 * nullfs-mounted read-only into the title sandbox, the libraries are loaded by name, the processes are given with their
 * sandbox paths (/<sandbox word>/common_ex/lib/NK*Process.self), pages are painted in software with WKPagePaint. */
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, const void *opt, int *res);
const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelGetAppInfo(int pid, void *info);
long __crt_syscall(long sysno, ...);   /* only for nmount (syscall 378) - sysctl (202) is NOT called */
extern int pp_display_w, pp_display_h;
extern int pp_egl_make_shared_current(void); /* b70: main.cpp - share PS Play's EGL context on this thread */   /* main.cpp: the display mode PS Play opened (= what the TV takes) */
/* the browser bridge (src/ppcore/ppweb_bridge.c): WebKit's frames and the browser's input in test mode */
typedef struct nsb_ext_ops { void (*open)(const char *url); void (*click)(int x, int y); void (*move)(int x, int y);
                             void (*scroll)(int dx, int dy); void (*back)(void); void (*reload)(void); } nsb_ext_ops;
void nsb_ext_set(const nsb_ext_ops *ops);
void nsb_ext_frame(const unsigned char *argb, int w, int h, float dpr);
void nsb_css_viewport(int *w, int *h);
int sceKernelDlsym(int handle, const char *symbol, void **addr);
int sceUserServiceGetInitialUser(int *user);
extern void pp_log_write(const char *page, const char *fn, const char *fmt, ...);
extern void nsb_current_url(char *buf, int cap);   /* ppweb_bridge.c */
/* b83: crash autopsy hooks (src/psplay/plog.cpp) - every WebKit death up to b82 left NO crash record (a trap inside
 * libSceNKWebKit is SIGTRAP, which PS Play did not catch; the kernel core-dumped the process for ~13 s and killed it).
 * Now: alternate signal stack on this thread, SIGTRAP caught, and the call in progress named in crash_last.log. */
extern void pp_crash_altstack_here(void);
extern void pp_crash_set_note(const char *note);
extern void pp_crash_add_module(const char *name, uintptr_t lo, uintptr_t hi);
extern void hui_mem_budgets(size_t *flex_free, size_t *direct_total); /* runtime/app_heap.c (v9.64) */
int sceKernelGetModuleInfo(int handle, void *info); /* libkernel: name + segments of a loaded module */
int sceKernelGetDirectMemorySize(void);

#define WKP_DIR "/data/ps_play/logs"   /* b63: with every other log (was /data/ps_play) */
#define WKP_REPORT1 WKP_DIR "/webkit_probe.txt"
#define WKP_REPORT2 WKP_DIR "/webkit_probe2.txt"
#define WKP_MAXLIB 96
#define WKP_MAXPROC 64
#define WKP_W 1280
#define WKP_H 720

/* ---------------------------------------------------------------- report: file (flushed + synced) and app log */
static FILE *g_rep;
static void rep_to(int also_log, const char *fmt, va_list ap) {
    char line[1024];
    vsnprintf(line, sizeof line, fmt, ap);
    if (g_rep) { fputs(line, g_rep); fputc('\n', g_rep); fflush(g_rep); fsync(fileno(g_rep)); }
    if (also_log) pp_log_write("webkit", "probe", "%s", line);
}
static void rep(const char *fmt, ...) { va_list ap; va_start(ap, fmt); rep_to(0, fmt, ap); va_end(ap); }
static void repl(const char *fmt, ...) { va_list ap; va_start(ap, fmt); rep_to(1, fmt, ap); va_end(ap); }

/* ---------------------------------------------------------------- b83: call tracing + freeze watch
 * WK_IN(label) is written BEFORE each call into libSceNKWebKit (crash note + fsync'd report line), WK_OUT() after it.
 * A watch thread reports a call that has not returned after 3 / 8 / 12 s: "frozen" = the process is probably being
 * core-dumped by the system (uncatchable), "returned" lines after that mean it was only slow. */
static volatile const char *g_call_label = NULL;
static volatile double g_call_t0 = 0;
static double wk_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }
static void wk_in(const char *label) { char n[200]; snprintf(n, sizeof n, "WebKit: %s", label); pp_crash_set_note(n); g_call_label = label; g_call_t0 = wk_now_ms(); }
static void wk_out(void) { g_call_label = NULL; pp_crash_set_note("WebKit: (idle)"); }
#define WK_IN(l) wk_in(l)
#define WK_OUT() wk_out()
static void *freeze_watch_thread(void *unused) {
    (void)unused;
    int reported = 0; const char *last = NULL;
    for (;;) {
        usleep(250000);
        const char *l = (const char *)g_call_label;
        if (!l) { reported = 0; last = NULL; continue; }
        if (l != last) { reported = 0; last = l; }
        const double el = wk_now_ms() - g_call_t0;
        if (reported == 0 && el > 3000)  { reported = 1; pp_log_write("webkit", "watch", "%s has not returned after 3 s (slow or frozen)", l); }
        if (reported == 1 && el > 8000)  { reported = 2; pp_log_write("webkit", "watch", "%s still inside after 8 s - the process is probably being core-dumped by the system", l); }
        if (reported == 2 && el > 12000) { reported = 3; pp_log_write("webkit", "watch", "%s: 12 s - if the app restarts now, it was an uncatchable kill (see crash_last.log for a trap)", l); }
    }
    return NULL;
}
/* b83: register a loaded module's segments with the crash handler (so "rip dentro: libSceNKWebKit +offset" is printed) */
typedef struct { void *address; uint32_t size; int32_t prot; } wk_seg;
typedef struct { size_t size; char name[256]; wk_seg seg[4]; uint32_t nseg; uint8_t fingerprint[20]; } wk_modinfo;
static void register_module(int handle, const char *fallback_name, void (*log)(const char *, ...)) {
    wk_modinfo mi; memset(&mi, 0, sizeof mi); mi.size = sizeof mi;
    const int rc = sceKernelGetModuleInfo(handle, &mi);
    if (rc != 0 || mi.nseg == 0 || mi.nseg > 4) { log("  module 0x%x (%s): sceKernelGetModuleInfo rc=%d nseg=%u - not registered", handle, fallback_name, rc, mi.nseg); return; }
    for (uint32_t i = 0; i < mi.nseg; ++i) {
        if (!mi.seg[i].address || !mi.seg[i].size) continue;
        char nm[40]; snprintf(nm, sizeof nm, "%.30s#%u", mi.name[0] ? mi.name : fallback_name, i);
        pp_crash_add_module(nm, (uintptr_t)mi.seg[i].address, (uintptr_t)mi.seg[i].address + mi.seg[i].size);
        log("  module %-28s seg %u %p +0x%x prot 0x%x", mi.name[0] ? mi.name : fallback_name, i, mi.seg[i].address, mi.seg[i].size, mi.seg[i].prot);
    }
}
static void log_memory(void (*log)(const char *, ...), const char *when) {
    size_t flex = 0, direct = 0; hui_mem_budgets(&flex, &direct);
    const int dm = sceKernelGetDirectMemorySize();
    log("memory %s: flexible free %zu MB, direct in use by PS Play %zu MB, direct memory size %d MB, uid %d euid %d",
        when, flex >> 20, direct >> 20, dm > 0 ? dm >> 20 : dm, (int)getuid(), (int)geteuid());
}
/* ---------------------------------------------------------------- b84: GOT hooks - catch the "kernel" exits
 * b83 proved the death at the first WebKit call reaches NO user-space signal and freezes every thread at once: the
 * process is terminated from a syscall. The two candidates are WebKit's own CRASH() path (sceKernelDebugRaiseException /
 * abort / _exit) and a kernel kill for a forbidden operation. Hooking the import slots (GOT, in the writable data of the
 * loaded modules) of those functions makes the first case visible: our thunk writes the caller (module + offset = the
 * assert inside the .sprx) and the arguments to the report with fsync, then raises SIGABRT so crash_last.log gets the
 * full register/flight-recorder report instead of nothing. sceKernelDebugOutText (WebKit's own log line before a crash)
 * is mirrored to the report. The GOT slots are found by value: every 8-byte word in a non-executable segment equal to
 * the resolved address of the function is an import slot for it. */
extern struct pp_crash_mod_c { char name[40]; uintptr_t lo, hi; } pp_crash_mods[24];
extern int pp_crash_nmods;
typedef struct { const char *name; void *orig; void *hook; int slots; } wk_hook;
static void wk_hook_note(const char *fn, void *ret, const char *extra) {
    char where[160] = "?";
    for (int i = 0; i < pp_crash_nmods && i < 24; ++i)
        if ((uintptr_t)ret >= pp_crash_mods[i].lo && (uintptr_t)ret < pp_crash_mods[i].hi)
            { snprintf(where, sizeof where, "%s +0x%lx", pp_crash_mods[i].name, (unsigned long)((uintptr_t)ret - pp_crash_mods[i].lo)); break; }
    repl("!!! HOOK %s called from %p (%s) %s", fn, ret, where, extra ? extra : "");
    char n[200]; snprintf(n, sizeof n, "WebKit -> %s from %s", fn, where); pp_crash_set_note(n);
}
static int (*g_orig_raise)(uint32_t, uint32_t, uint64_t);
static void (*g_orig_abort)(void);
static void (*g_orig_exit)(int);
static void (*g_orig__exit)(int);
static int (*g_orig_dbgout)(int, const char *);
static int hook_raise(uint32_t code, uint32_t a, uint64_t b) {
    char x[96]; snprintf(x, sizeof x, "code 0x%x a 0x%x b 0x%llx", code, a, (unsigned long long)b);
    wk_hook_note("sceKernelDebugRaiseException", __builtin_return_address(0), x);
    raise(SIGABRT); /* -> on_crash: full report with registers and flight recorder */
    return g_orig_raise ? g_orig_raise(code, a, b) : 0;
}
static void hook_abort(void) { wk_hook_note("abort", __builtin_return_address(0), NULL); raise(SIGABRT); if (g_orig_abort) g_orig_abort(); for (;;) sleep(1); }
static void hook_exit(int c) { char x[32]; snprintf(x, sizeof x, "code %d", c); wk_hook_note("exit", __builtin_return_address(0), x); raise(SIGABRT); if (g_orig_exit) g_orig_exit(c); for (;;) sleep(1); }
static void hook__exit(int c) { char x[32]; snprintf(x, sizeof x, "code %d", c); wk_hook_note("_exit", __builtin_return_address(0), x); raise(SIGABRT); if (g_orig__exit) g_orig__exit(c); for (;;) sleep(1); }
static int hook_dbgout(int ch, const char *txt) { repl("[WebKit says] %s", txt ? txt : "(null)"); return g_orig_dbgout ? g_orig_dbgout(ch, txt) : 0; }
int sceKernelGetModuleList(int *handles, size_t count, size_t *out);
/* b85: b84 resolved nothing (dlsym of the clean-room runtime does not see the system modules; guessed handles were
 * wrong - real handles here look like 0x8441 / 0xa0fb). Now: the REAL list of loaded modules + sceKernelDlsym on each. */
static int g_modlist[256]; static size_t g_nmod;
static void wk_modlist_refresh(void) { g_nmod = 0; if (sceKernelGetModuleList(g_modlist, 256, &g_nmod) != 0) g_nmod = 0; }
static void *wk_resolve_in(const char *name, int *which) {
    void *a = NULL;
    for (size_t i = 0; i < g_nmod; ++i)
        if (sceKernelDlsym(g_modlist[i], name, &a) == 0 && a) { if (which) *which = g_modlist[i]; return a; }
    a = dlsym(RTLD_DEFAULT, name);
    if (which) *which = a ? -1 : 0;
    return a;
}
static void *wk_resolve(const char *name) { return wk_resolve_in(name, NULL); }
static void wk_install_hooks(void) {
    wk_hook hooks[] = {
        {"sceKernelDebugRaiseException", NULL, (void *)hook_raise, 0},
        {"abort",  NULL, (void *)hook_abort, 0},
        {"exit",   NULL, (void *)hook_exit, 0},
        {"_exit",  NULL, (void *)hook__exit, 0},
        {"sceKernelDebugOutText", NULL, (void *)hook_dbgout, 0},
    };
    const int nh = (int)(sizeof hooks / sizeof hooks[0]);
    wk_modlist_refresh();
    repl("  loaded modules: %zu handles", g_nmod);
    for (size_t i = 0; i < g_nmod; ++i) {
        wk_modinfo mi; memset(&mi, 0, sizeof mi); mi.size = sizeof mi;
        if (sceKernelGetModuleInfo(g_modlist[i], &mi) == 0) repl("    0x%x %s", g_modlist[i], mi.name);
    }
    for (int h = 0; h < nh; ++h) {
        int which = 0;
        hooks[h].orig = wk_resolve_in(hooks[h].name, &which);
        repl("  hook target %-30s = %p (module 0x%x)", hooks[h].name, hooks[h].orig, which);
    }
    g_orig_raise  = (int (*)(uint32_t, uint32_t, uint64_t))hooks[0].orig;
    g_orig_abort  = (void (*)(void))hooks[1].orig;
    g_orig_exit   = (void (*)(int))hooks[2].orig;
    g_orig__exit  = (void (*)(int))hooks[3].orig;
    g_orig_dbgout = (int (*)(int, const char *))hooks[4].orig;
    /* scan every registered non-executable segment (prot 0x4 = execute-only text is skipped: not readable) */
    for (int i = 0; i < pp_crash_nmods && i < 24; ++i) {
        const char *nm = pp_crash_mods[i].name;
        const size_t len = strlen(nm);
        if (len >= 2 && nm[len - 2] == '#' && nm[len - 1] == '0') continue; /* seg 0 = text */
        uintptr_t lo = pp_crash_mods[i].lo & ~(uintptr_t)7, hi = pp_crash_mods[i].hi;
        /* make it writable (RELRO / read-only data holds the resolved GOT on this loader) */
        const uintptr_t page = 0x4000;
        mprotect((void *)(lo & ~(page - 1)), (size_t)(((hi + page - 1) & ~(page - 1)) - (lo & ~(page - 1))), PROT_READ | PROT_WRITE);
        for (uintptr_t a = lo; a + 8 <= hi; a += 8) {
            uint64_t v = *(volatile uint64_t *)a;
            for (int h = 0; h < nh; ++h)
                if (hooks[h].orig && v == (uint64_t)(uintptr_t)hooks[h].orig) { *(volatile uint64_t *)a = (uint64_t)(uintptr_t)hooks[h].hook; ++hooks[h].slots; }
        }
    }
    for (int h = 0; h < nh; ++h) repl("  hook %-30s: %d import slot(s) redirected", hooks[h].name, hooks[h].slots);
}

/* b83: frame sink. NULL = PS Play's browser page (nsb_ext_frame, in-app mode); set by wk_engine_start_standalone
 * (relaunch mode: main.cpp draws the frames itself, there is no PS Play UI in that process). */
static void (*g_sink)(const unsigned char *argb, int w, int h, float dpr);
static int g_standalone;
static char g_start_url[2048];

/* ---------------------------------------------------------------- the WebKit C API we check (and phase 2 uses) */
enum {
    F_CfgCreate, F_CfgSetWebPath, F_CfgSetNetPath, F_CfgSetUser, F_CtxCreateCfg, F_CtxCreate, F_PageCfgCreate, F_PageCfgSetCtx,
    F_PageCfgSetGroup, F_PageCfgSetPrefs, F_GroupCreate, F_PrefsCreate, F_ViewCreate, F_ViewCreateWPE, F_ViewGetPage, F_ViewSetSize,
    F_ViewSetClient, F_ViewSetVisible, F_ViewSetFocus, F_ViewSetActive, F_PageLoadURL, F_PageLoadHTML, F_PagePaint, F_PageSetUA,
    F_PageGoBack, F_PageReload, F_URLCreate, F_StrCreate, F_Retain, F_Release, F_RLInit, F_RLRun, F_RLStop, F_RLCall,
    F_HandleMouse, F_HandleKey, F_HandleWheel, F_MouseMake, F_KeyMake, F_SetScale, F_GetScale, F_PrefsSetAC, F_PrefsSetAD,
    F_DataStoreNP, F_PageCfgSetStore,
    F_ViewPaint,    /* WKViewPaint(view, buf, size, rect) - present on fw4.00 instead of WKPagePaint */
    F_SonyCycle,    /* b74: sony_run_loop_cycle - Pegasus uses THIS (non-blocking) instead of WKRunLoopInitializeMain */
    F_COUNT
};
static const char *const kSyms[F_COUNT] = {
    "WKContextConfigurationCreate", "WKContextConfigurationSetWebProcessPath", "WKContextConfigurationSetNetworkProcessPath",
    "WKContextConfigurationSetUserId", "WKContextCreateWithConfiguration", "WKContextCreate", "WKPageConfigurationCreate",
    "WKPageConfigurationSetContext", "WKPageConfigurationSetPageGroup", "WKPageConfigurationSetPreferences",
    "WKPageGroupCreateWithIdentifier", "WKPreferencesCreate", "WKViewCreate", "WKViewCreateWPE", "WKViewGetPage", "WKViewSetSize",
    "WKViewSetViewClient", "WKViewSetVisible", "WKViewSetFocus", "WKViewSetActive", "WKPageLoadURL", "WKPageLoadHTMLString",
    "WKPagePaint", "WKPageSetCustomUserAgent", "WKPageGoBack", "WKPageReload", "WKURLCreateWithUTF8CString",
    "WKStringCreateWithUTF8CString", "WKRetain", "WKRelease", "WKRunLoopInitializeMain", "WKRunLoopRunMain", "WKRunLoopStopMain",
    "WKRunLoopCallOnMainThread", "WKPageHandleMouseEvent", "WKPageHandleKeyboardEvent", "WKPageHandleWheelEvent",
    "WKMouseEventMake", "WKKeyboardEventMake", "WKPageSetCustomBackingScaleFactor", "WKPageGetBackingScaleFactor",
    "WKPreferencesSetAcceleratedCompositingEnabled", "WKPreferencesSetAcceleratedDrawingEnabled",
    "WKWebsiteDataStoreCreateNonPersistentDataStore", "WKPageConfigurationSetWebsiteDataStore",
    "WKViewPaint",
    "sony_run_loop_cycle"};
static void *g_fn[F_COUNT];
static int g_fn_lib[F_COUNT];

/* ---------------------------------------------------------------- phase 1: sandbox mapping + libraries */
#define WKP_SYSLIB "/system_ex/common_ex/lib"
/* the libraries in the order the analysed app names them; WebKit itself last */
/* b62: the names present on fw 4.00 in /system_ex/common_ex/lib (the "Vsh*" names of the analysed app's firmware do not exist here) */
static const char *const kLibs[] = {"libScePosixForWebKit", "libSceIcu", "libSceGLSlimVSH", "libcairo", "libfontconfig", "libfreetype",
    "libharfbuzz", "libpng16", "libSceNKWebKitRequirements", "libSceNKWebKit", NULL};
static const char *const kMapFiles[] = {"libScePosixForWebKit.sprx", "NKWebProcess.self", "NKNetworkProcess.self", NULL};

typedef struct { char path[512]; int handle; } wkp_lib;
static wkp_lib g_libs[16];
static int g_nlibs, g_nsprx, g_p1_done, g_p1_loaded, g_p1_found, g_mapped;
static char g_tid[16] = "", g_word[32] = "", g_appdir[256] = "", g_globdir[256] = "", g_webp[300] = "", g_netp[300] = "";
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_p1_state = 0, g_p1_state_summary[320];   /* 0 idle, 1 running, 2 done */
static char g_p1_summary[320] = "";

static void list_modules(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) { rep("  (cannot open %s)", dir); return; }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const size_t n = strlen(e->d_name);
        if (n < 6) continue;
        if (!strcasecmp(e->d_name + n - 5, ".sprx") || !strcasecmp(e->d_name + n - 5, ".self")) {
            char p[512]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            struct stat st; long sz = stat(p, &st) == 0 ? (long)st.st_size : -1;
            if (!strcasecmp(e->d_name + n - 5, ".sprx")) ++g_nsprx;
            rep("  %-56s %9ld", e->d_name, sz);
        }
    }
    closedir(d);
}

static int files_present(const char *dir, int log) {
    int ok = 1;
    for (int i = 0; kMapFiles[i]; ++i) {
        char p[512]; snprintf(p, sizeof p, "%s/%s", dir, kMapFiles[i]);
        struct stat st; const int r = stat(p, &st);
        if (log) repl("  %s: %s", p, r == 0 ? "present" : "missing");
        if (r != 0) ok = 0;
    }
    return ok;
}

static int dir_exists(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

/* nmount(2) nullfs read-only, the same call the analysed helper makes (syscall 378, MNT_RDONLY) */
static int nullfs_mount(const char *from, const char *to) {
    struct { const void *base; size_t len; } iov[6] = {
        {"fstype", 7}, {"nullfs", 7}, {"fspath", 7}, {to, strlen(to) + 1}, {"from", 5}, {from, strlen(from) + 1}};
    return (int)__crt_syscall(378, iov, 6u, 1 /*MNT_RDONLY*/);
}

static void mkdirs(const char *path) {
    char t[512]; snprintf(t, sizeof t, "%s", path);
    for (char *q = t + 1; *q; ++q) if (*q == '/') { *q = 0; mkdir(t, 0777); *q = '/'; }
    mkdir(t, 0777);
}

static void find_sandbox_word(const char *tid) {
    /* scan /mnt/sandbox/<TITLEID>_000/ for a subdirectory - that is the random word */
    char dir[128]; snprintf(dir, sizeof dir, "/mnt/sandbox/%s_000", tid);
    DIR *d = opendir(dir);
    if (!d) { repl("  cannot open %s (errno %d)", dir, errno); return; }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[256]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode) && strlen(e->d_name) > 4) {
            snprintf(g_word, sizeof g_word, "%s", e->d_name);
            repl("  sandbox word found: %s (from %s)", g_word, dir);
            closedir(d); return;
        }
    }
    closedir(d);
    repl("  no sandbox word found in %s", dir);
}

static void sandbox_mapping(void) {
    struct __attribute__((packed)) { uint32_t app_id; uint64_t u1; uint32_t app_type; char title_id[10]; char u2[0x3c]; } ai;
    memset(&ai, 0, sizeof ai);
    if (sceKernelGetAppInfo((int)getpid(), &ai) == 0) snprintf(g_tid, sizeof g_tid, "%.9s", ai.title_id);
    repl("title %s", g_tid[0] ? g_tid : "?");
    if (g_tid[0]) find_sandbox_word(g_tid);
    /* try the privileged API as fallback (may not be available from app context) */
    if (!g_word[0]) {
        const char *w = sceKernelGetFsSandboxRandomWord();  /* may return NULL if not available */
        if (w && w[0]) { snprintf(g_word, sizeof g_word, "%s", w); repl("  sandbox word from API: %s", g_word); }
    }
    repl("sandbox word: %s", g_word[0] ? g_word : "(not found)");
    if (g_word[0]) snprintf(g_appdir, sizeof g_appdir, "/%s/common_ex/lib", g_word);
    if (g_word[0] && g_tid[0]) snprintf(g_globdir, sizeof g_globdir, "/mnt/sandbox/%s_000/%s/common_ex/lib", g_tid, g_word);
    repl("sandbox library folder: %s (%s)", g_appdir[0] ? g_appdir : "-", dir_exists(g_appdir) ? "exists" : "missing");
    repl("same folder, global view: %s (%s)", g_globdir[0] ? g_globdir : "-", dir_exists(g_globdir) ? "exists" : "missing");
    rep("system WebKit folder " WKP_SYSLIB ":"); files_present(WKP_SYSLIB, 1);
    if (!g_appdir[0]) { repl("MAPPING: no sandbox word - processes will use " WKP_SYSLIB); return; }
    rep("before mapping:");
    if (files_present(g_appdir, 1)) { g_mapped = 1; repl("MAPPING: the WebKit files are already visible in the sandbox"); return; }
    /* mount over the folder like the analysed helper: the global view when PS Play sees it, else its own view */
    (void)dir_exists; /* b62: mount disabled */
    /* nmount (syscall 378) is also blocked in PS Play's context (SIGKILL like sysctl).
     * We skip the mount entirely. The libraries will be loaded directly from /system_ex/common_ex/lib
     * in phase 2 — this works because the system path is accessible from the app. */
    repl("MAPPING: nmount (syscall 378) not permitted from app context - skipping");
    repl("  -> phase 2 loads libraries directly from " WKP_SYSLIB " (accessible)");
    g_mapped = 0;
}

static void phase1_body(void) {
    /* b54 fix: phase 1 = find and check only - NO sceKernelLoadStartModule.
     * Loading NKWebKit's module_start spawns NKWebProcess + NKNetworkProcess that survive app crashes
     * and can freeze the console on restart. Library loading stays in phase 2 only. */
    g_nlibs = g_nsprx = g_p1_loaded = g_p1_found = g_mapped = 0;
    int uid = -1; sceUserServiceGetInitialUser(&uid);
    repl("PS Play - WebKit test, phase 1 (find files + sandbox, NO library loading)");
    repl("pid %d, user 0x%08x, display %dx%d", (int)getpid(), (unsigned)uid, pp_display_w, pp_display_h);
    rep("\nMODULES IN " WKP_SYSLIB); list_modules(WKP_SYSLIB);
    rep("\nMODULES IN /system/common/lib"); list_modules("/system/common/lib");
    rep("\nSANDBOX MAPPING"); sandbox_mapping();
    rep("\nFILE CHECK (stat only - no loading to avoid spawning NK processes)");
    int present = 0;
    for (int i = 0; kLibs[i]; ++i) {
        char a[512]="", b[512]; struct stat st;
        if (g_appdir[0]) snprintf(a, sizeof a, "%s/%s.sprx", g_appdir, kLibs[i]);
        snprintf(b, sizeof b, WKP_SYSLIB "/%s.sprx", kLibs[i]);
        const int ha = a[0]&&stat(a,&st)==0, hb = stat(b,&st)==0;
        rep("  %-36s sandbox=%s  system=%s", kLibs[i], ha?"present":"missing", hb?"present":"missing");
        if (ha||hb) ++present;
    }
    g_nlibs = present;
    g_p1_loaded = present;
    struct stat st2;
    if (g_mapped) { snprintf(g_webp,sizeof g_webp,"%s/NKWebProcess.self",g_appdir);
                   snprintf(g_netp,sizeof g_netp,"%s/NKNetworkProcess.self",g_appdir); }
    else { snprintf(g_webp,sizeof g_webp,WKP_SYSLIB"/NKWebProcess.self");
           snprintf(g_netp,sizeof g_netp,WKP_SYSLIB"/NKNetworkProcess.self"); }
    const int pweb=stat(g_webp,&st2)==0, pnet=stat(g_netp,&st2)==0;
    repl("NKWebProcess.self:     %s", pweb?"present":"missing");
    repl("NKNetworkProcess.self: %s", pnet?"present":"missing");
    repl("SUMMARY: sandbox %s, %d library files, web=%s net=%s",
         g_mapped?"mapped":"not mapped", present,
         pweb?"OK":"missing", pnet?"OK":"missing");
    repl("-> phase 2 will load the libraries and call WebKit");
    g_p1_done = 1;
}
static void *phase1_thread(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_mx);
    mkdir(WKP_DIR, 0777);
    g_rep = fopen(WKP_REPORT1, "w");
    phase1_body();
    if (g_rep) { fclose(g_rep); g_rep = NULL; }
    snprintf(g_p1_summary, sizeof g_p1_summary,
             "sandbox %s, %d library files, processes %s",
             g_mapped?"OK":"FAILED", g_p1_loaded, (g_webp[0])?"found":"missing");
    g_p1_state = 2;
    pthread_mutex_unlock(&g_mx);
    return NULL;
}

int wk_probe_run(char *summary, int cap) {
    /* already running or done: just return current status */
    if (g_p1_state == 1) {
        if (summary && cap > 0) snprintf(summary, (size_t)cap, "WebKit phase 1: running (see %s)...", WKP_REPORT1);
        return 0;
    }
    if (g_p1_state == 2) {
        if (summary && cap > 0) snprintf(summary, (size_t)cap, "%s", g_p1_summary);
        return g_p1_found;
    }
    /* start the probe on a background thread so the UI stays responsive */
    g_p1_state = 1;
    if (summary && cap > 0) snprintf(summary, (size_t)cap, "WebKit phase 1: starting... (report: %s)", WKP_REPORT1);
    pthread_t th;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 4u << 20);
    if (pthread_create(&th, &at, phase1_thread, NULL) != 0) {
        g_p1_state = 0;
        if (summary && cap > 0) snprintf(summary, (size_t)cap, "WebKit phase 1: thread error");
    } else pthread_detach(th);
    pthread_attr_destroy(&at);
    return 0;
}

/* ---------------------------------------------------------------- PNG (stored deflate, no dependencies) */
static uint32_t crc_tab[256];
static void crc_init(void) { for (uint32_t n = 0; n < 256; ++n) { uint32_t c = n; for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[n] = c; } }
static uint32_t crc_upd(uint32_t c, const unsigned char *p, size_t n) { for (size_t i = 0; i < n; ++i) c = crc_tab[(c ^ p[i]) & 0xff] ^ (c >> 8); return c; }
static void put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }

/* ARGB32 (Cairo, native-endian 0xAARRGGBB) -> RGB PNG, every `step`-th pixel; returns malloc'd bytes */
static unsigned char *png_make(const unsigned char *argb, int W, int H, int step, size_t *out_len) {
    if (!crc_tab[1]) crc_init();
    const int w = W / step, h = H / step;
    const size_t row = (size_t)w * 3 + 1, raw_len = row * (size_t)h;
    unsigned char *raw = (unsigned char *)malloc(raw_len);
    if (!raw) return NULL;
    for (int y = 0; y < h; ++y) {
        unsigned char *r = raw + (size_t)y * row; *r++ = 0;
        const uint32_t *src = (const uint32_t *)(argb + (size_t)y * step * (size_t)W * 4);
        for (int x = 0; x < w; ++x) { const uint32_t px = src[x * step]; *r++ = (unsigned char)(px >> 16); *r++ = (unsigned char)(px >> 8); *r++ = (unsigned char)px; }
    }
    const size_t nblk = raw_len / 65535 + 1, z_len = 2 + raw_len + nblk * 5 + 4;
    const size_t total = 8 + 25 + (12 + z_len) + 12;
    unsigned char *o = (unsigned char *)malloc(total);
    if (!o) { free(raw); return NULL; }
    unsigned char *p = o;
    static const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    memcpy(p, sig, 8); p += 8;
    put32(p, 13); memcpy(p + 4, "IHDR", 4); put32(p + 8, (uint32_t)w); put32(p + 12, (uint32_t)h);
    p[16] = 8; p[17] = 2; p[18] = 0; p[19] = 0; p[20] = 0; put32(p + 21, crc_upd(0xffffffffu, p + 4, 17) ^ 0xffffffffu); p += 25;
    put32(p, (uint32_t)z_len); memcpy(p + 4, "IDAT", 4);
    unsigned char *z = p + 8; unsigned char *q = z;
    *q++ = 0x78; *q++ = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t off = 0; off < raw_len || off == 0;) {
        const size_t n = raw_len - off > 65535 ? 65535 : raw_len - off;
        *q++ = (unsigned char)(off + n >= raw_len ? 1 : 0);
        *q++ = (unsigned char)n; *q++ = (unsigned char)(n >> 8); *q++ = (unsigned char)~n; *q++ = (unsigned char)(~n >> 8);
        memcpy(q, raw + off, n); q += n;
        for (size_t i = 0; i < n; ++i) { a = (a + raw[off + i]) % 65521; b = (b + a) % 65521; }
        off += n;
        if (n == 0) break;
    }
    put32(q, (b << 16) | a); q += 4;
    const size_t real_z = (size_t)(q - z);
    put32(p, (uint32_t)real_z);
    put32(q, crc_upd(0xffffffffu, p + 4, 4 + real_z) ^ 0xffffffffu); q += 4;
    p = q;
    put32(p, 0); memcpy(p + 4, "IEND", 4); put32(p + 8, crc_upd(0xffffffffu, p + 4, 4) ^ 0xffffffffu); p += 12;
    free(raw);
    *out_len = (size_t)(p - o);
    return o;
}

/* ---------------------------------------------------------------- phase 2: a real page, full screen */
typedef struct { double x, y; } wk_point;
typedef struct { double w, h; } wk_size;
typedef struct { wk_point o; wk_size s; } wk_rect;
typedef struct { int version; const void *info; void (*needs_display)(void *, wk_rect, const void *); void *rest[6]; } wk_view_client_v0;
typedef struct { int32_t type; int32_t button; wk_point pos; int32_t clicks; uint32_t mods; } wk_mouse_event;      /* WKMouseEvent */
typedef struct { int32_t type; wk_point pos; wk_size delta; wk_size ticks; uint32_t mods; } wk_wheel_event;         /* WKWheelEvent */
enum { WK_MOUSE_DOWN = 0, WK_MOUSE_UP = 1, WK_MOUSE_MOVE = 2, WK_WHEEL = 6, WK_BUTTON_NONE = -1, WK_BUTTON_LEFT = 0 };

static unsigned char *g_buf;            /* the page, ARGB32 at device resolution */
static int g_bw, g_bh, g_cssw = 1920, g_cssh = 1080;
static float g_dpr = 1.0f;
static void *g_page, *g_view;
static volatile int g_cb, g_paints, g_dirty, g_paint_pending, g_p2_state; /* state 0 idle, 1 running, 2 done */
static volatile double g_paint_ms_avg, g_paint_ms_last;
static volatile int g_scale_checked;
static char g_status[200] = "";
static unsigned char *g_thumb[2];
static size_t g_thumb_len[2];
static char g_pending_url[2048];

static void *S(int f) { return g_fn[f]; }
static void *wkstr(const char *s) { return S(F_StrCreate) ? ((void *(*)(const char *))S(F_StrCreate))(s) : NULL; }
static void *wkurl(const char *s) { return S(F_URLCreate) ? ((void *(*)(const char *))S(F_URLCreate))(s) : NULL; }
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }

static void on_needs_display(void *view, wk_rect r, const void *info) { (void)view; (void)r; (void)info; ++g_cb; g_dirty = 1; }

/* the bounding box of what is painted (anything not white): tells whether WebKit applied the backing scale */
static void painted_box(int *x1, int *y1) {
    *x1 = *y1 = 0;
    const uint32_t *p = (const uint32_t *)g_buf;
    for (int y = 0; y < g_bh; y += 4) for (int x = 0; x < g_bw; x += 4)
        if ((p[(size_t)y * g_bw + x] & 0x00ffffff) != 0x00ffffff) { if (x > *x1) *x1 = x; if (y > *y1) *y1 = y; }
}

static int set_scale(float dpr) {   /* (WebKit main thread) new backing scale + buffer */
    const int bw = (int)(g_cssw * dpr + 0.5f), bh = (int)(g_cssh * dpr + 0.5f);
    unsigned char *nb = (unsigned char *)malloc((size_t)bw * bh * 4);
    if (!nb) { repl("no memory for a %dx%d page buffer", bw, bh); return 0; }
    memset(nb, 0xff, (size_t)bw * bh * 4);
    unsigned char *old = g_buf; g_buf = nb; g_bw = bw; g_bh = bh; g_dpr = dpr; free(old);
    if (S(F_SetScale)) ((void (*)(void *, double))S(F_SetScale))(g_page, (double)dpr);
    const double got = S(F_GetScale) ? ((double (*)(void *))S(F_GetScale))(g_page) : -1.0;
    repl("backing scale %.3f (WebKit reports %.3f): CSS %dx%d -> buffer %dx%d", dpr, got, g_cssw, g_cssh, bw, bh);
    g_paint_ms_avg = 0; g_scale_checked = 0; g_dirty = 1;
    return 1;
}

static void do_paint(void *unused) {   /* WebKit main thread */
    (void)unused;
    g_paint_pending = 0;
    if (!g_page || !g_buf || (!g_fn[F_PagePaint] && !g_fn[F_ViewPaint])) return;
    g_dirty = 0;
    const double t0 = now_ms();
    WK_IN(g_fn[F_PagePaint] ? "WKPagePaint" : "WKViewPaint");
    if (g_fn[F_PagePaint]) {   /* WKPagePaint(page, buf, size, rect) */
        ((void (*)(void *, unsigned char *, wk_size, wk_rect))g_fn[F_PagePaint])(g_page, g_buf, (wk_size){g_bw, g_bh}, (wk_rect){{0, 0}, {g_bw, g_bh}});
    } else if (g_fn[F_ViewPaint]) {                             /* WKViewPaint(view, buf, size, rect) - fw4.00 */
        ((void (*)(void *, unsigned char *, wk_size, wk_rect))g_fn[F_ViewPaint])(g_view, g_buf, (wk_size){g_bw, g_bh}, (wk_rect){{0, 0}, {g_bw, g_bh}});
    }
    WK_OUT();
    const double ms = now_ms() - t0;
    ++g_paints; g_paint_ms_last = ms;
    g_paint_ms_avg = g_paint_ms_avg <= 0 ? ms : g_paint_ms_avg * 0.8 + ms * 0.2;
    if (g_sink) g_sink(g_buf, g_bw, g_bh, g_dpr); else nsb_ext_frame(g_buf, g_bw, g_bh, g_dpr);
    /* adaptive quality: (1) WebKit ignored the backing scale -> 1x; (2) too slow -> next lower level */
    if (g_dpr > 1.01f && !g_scale_checked && g_paints > 6) {
        int x1, y1; painted_box(&x1, &y1);
        g_scale_checked = 1;
        if (x1 > 0 && x1 < (int)(g_cssw * 1.05f) && y1 < (int)(g_cssh * 1.05f) && g_bw > g_cssw * 1.2f) {
            repl("content only covers %dx%d of %dx%d: the backing scale is not applied - falling back to 1x", x1, y1, g_bw, g_bh);
            set_scale(1.0f); return;
        }
        repl("content covers up to %dx%d of %dx%d: the backing scale works", x1, y1, g_bw, g_bh);
    }
    if (g_dpr > 1.01f && g_paints > 10 && g_paint_ms_avg > 60.0) {
        const float next = g_dpr > 1.5f ? 2560.0f / 1920.0f : 1.0f;
        repl("paints take %.0f ms on average at %dx%d - lowering the quality", g_paint_ms_avg, g_bw, g_bh);
        set_scale(next);
    }
}

static void do_load(void *unused) {    /* WebKit main thread */
    (void)unused;
    if (!g_page || !S(F_PageLoadURL) || !g_pending_url[0]) return;
    char u[2048]; snprintf(u, sizeof u, "%s", g_pending_url); g_pending_url[0] = 0;
    if (strncmp(u, "http", 4) && strncmp(u, "about:", 6) && strncmp(u, "data:", 5)) { char t[2048]; snprintf(t, sizeof t, "https://%s", u); snprintf(u, sizeof u, "%s", t); }
    repl("[main thread] WKPageLoadURL(%s)", u);
    WK_IN("WKPageLoadURL");
    ((void (*)(void *, void *))S(F_PageLoadURL))(g_page, wkurl(u));
    WK_OUT();
}
static void post(void (*fn)(void *), void *arg) { if (S(F_RLCall)) ((void (*)(void (*)(void *), void *))S(F_RLCall))(fn, arg); }

/* ---- the browser's input, while WebKit is shown (the bridge calls these on the UI thread) */
typedef struct { int kind, x, y, dx, dy; } wk_input;
static void do_input(void *arg) {      /* WebKit main thread */
    wk_input *in = (wk_input *)arg;
    if (g_page) {
        WK_IN("input event");
        const wk_point pt = {in->x, in->y};
        if (in->kind == 1 && S(F_HandleMouse)) {           /* click = move, down, up */
            wk_mouse_event e = {WK_MOUSE_MOVE, WK_BUTTON_NONE, pt, 0, 0};
            ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
            e.type = WK_MOUSE_DOWN; e.button = WK_BUTTON_LEFT; e.clicks = 1;
            ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
            e.type = WK_MOUSE_UP;
            ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
        } else if (in->kind == 2 && S(F_HandleMouse)) {
            wk_mouse_event e = {WK_MOUSE_MOVE, WK_BUTTON_NONE, pt, 0, 0};
            ((void (*)(void *, wk_mouse_event))S(F_HandleMouse))(g_page, e);
        } else if (in->kind == 3 && S(F_HandleWheel)) {
            wk_wheel_event e = {WK_WHEEL, {g_cssw / 2.0, g_cssh / 2.0}, {-(double)in->dx, -(double)in->dy}, {-(double)in->dx / 40.0, -(double)in->dy / 40.0}, 0};
            ((void (*)(void *, wk_wheel_event))S(F_HandleWheel))(g_page, e);
        } else if (in->kind == 4 && S(F_PageGoBack)) ((void (*)(void *))S(F_PageGoBack))(g_page);
        else if (in->kind == 5 && S(F_PageReload)) ((void (*)(void *))S(F_PageReload))(g_page);
        else if (in->kind == 6 && S(F_RLStop)) ((void (*)(void))S(F_RLStop))();   /* b83: stop the run loop (exit) */
        WK_OUT();
    }
    free(in);
}
static void send_input(int kind, int x, int y, int dx, int dy) {
    wk_input *in = (wk_input *)malloc(sizeof *in);
    if (!in) return;
    in->kind = kind; in->x = x; in->y = y; in->dx = dx; in->dy = dy;
    post(do_input, in);
}
static void ext_open(const char *url) { snprintf(g_pending_url, sizeof g_pending_url, "%s", url ? url : ""); post(do_load, NULL); }
static void ext_click(int x, int y) { send_input(1, x, y, 0, 0); }
static void ext_move(int x, int y) { if (x >= 0 && y >= 0) send_input(2, x, y, 0, 0); }
static void ext_scroll(int dx, int dy) { send_input(3, 0, 0, dx, dy); }
static void ext_back(void) { send_input(4, 0, 0, 0, 0); }
static void ext_reload(void) { send_input(5, 0, 0, 0, 0); }
static const nsb_ext_ops kExtOps = {ext_open, ext_click, ext_move, ext_scroll, ext_back, ext_reload};

static long painted_pixels(void) {
    if (!g_buf) return 0;
    long n = 0;
    const uint32_t *p = (const uint32_t *)g_buf;
    const long total = (long)g_bw * g_bh;
    for (long i = 0; i < total; i += 37) if ((p[i] & 0x00ffffff) != 0x00ffffff) ++n;
    return n * 37;
}

static void save_frame(int k) {
    size_t len = 0;
    unsigned char *png = png_make(g_buf, g_bw, g_bh, 1, &len);
    char path[128]; snprintf(path, sizeof path, WKP_DIR "/webkit_frame%d.png", k + 1);
    if (png) { FILE *f = fopen(path, "wb"); if (f) { fwrite(png, 1, len, f); fclose(f); } free(png); }
    free(g_thumb[k]); g_thumb[k] = png_make(g_buf, g_bw, g_bh, g_bw >= 2560 ? 4 : 2, &g_thumb_len[k]);
    repl("frame saved: %s (%dx%d, %zu bytes)", path, g_bw, g_bh, len);
}

static void *ticker_thread(void *unused) {   /* asks for a paint at most 30 times a second */
    (void)unused;
    for (;;) {
        usleep(33000);
        if (g_dirty && !g_paint_pending) { g_paint_pending = 1; post(do_paint, NULL); }
    }
    return NULL;
}

static void *monitor_thread(void *unused) {
    (void)unused;
    for (int t = 1; t <= 30; ++t) {
        sleep(1);
        repl("t=%2ds callbacks %d, paints %d (last %.0f ms, avg %.0f ms), %dx%d, painted ~%ld px",
             t, g_cb, g_paints, g_paint_ms_last, g_paint_ms_avg, g_bw, g_bh, painted_pixels());
        snprintf(g_status, sizeof g_status, "running %ds, %d frames at %dx%d", t, g_paints, g_bw, g_bh);
        if (t == 8) { save_frame(0); if (!g_standalone && !g_start_url[0]) { snprintf(g_pending_url, sizeof g_pending_url, "https://example.com/"); post(do_load, NULL); } }
        if (t == 24) save_frame(1);
    }
    const int ok = g_paints > 0 && painted_pixels() > 0;
    repl("SUMMARY phase 2: %d paints at %dx%d (avg %.0f ms) - %s", g_paints, g_bw, g_bh, g_paint_ms_avg, ok ? "WEBKIT DRAWS INSIDE PS PLAY" : "no page drawn");
    snprintf(g_status, sizeof g_status, "%s - %d frames at %dx%d, the page stays usable", ok ? "WebKit works" : "no page drawn", g_paints, g_bw, g_bh);
    if (g_rep) { fclose(g_rep); g_rep = NULL; }
    g_p2_state = 2;
    return NULL;
}

static const char kTestPage[] =
    "<html><head><meta name=viewport content='width=device-width'><style>body{margin:0;font-family:sans-serif;"
    "background:linear-gradient(135deg,#0b1d4d,#3a7bd5);color:#fff;height:100vh}h1{font-size:64px;margin:80px 0 0 80px}"
    "p{font-size:30px;margin:20px 80px}.b{display:inline-block;margin:30px 80px;padding:24px 48px;border-radius:24px;background:#fff;"
    "color:#0b1d4d;font-size:32px;box-shadow:0 12px 40px rgba(0,0,0,.4)}</style></head><body><h1>WebKit in PS Play</h1>"
    "<p>This page is drawn by the console's own WebKit, full screen in PS Play.</p><div class=b>Rounded corners + shadow</div>"
    "<p id=js>JavaScript: not running</p><p id=sz></p><script>document.getElementById('js').textContent='JavaScript: running - '+navigator.userAgent;"
    "document.getElementById('sz').textContent='Viewport '+innerWidth+'x'+innerHeight+' CSS px, devicePixelRatio '+devicePixelRatio</script></body></html>";

int wk_probe1_state(void) { return g_p1_state; }
const char *wk_probe1_summary(void) { return g_p1_summary; }

/* b66: run a 0-arg function that returns a pointer, on a helper thread, and don't let a hang take the whole app down
 * silently: if it doesn't return within `secs`, we log that it is stuck and return (void*)-1. The helper thread may
 * still be blocked, but the report then names the exact call that hangs instead of the app just vanishing. */
typedef void *(*wk_ptr_fn)(void *);
struct wk_guard { wk_ptr_fn fn; void *arg; volatile void *out; volatile int done; };
static void *wk_guard_thread(void *a) {
    struct wk_guard *g = (struct wk_guard *)a;
    g->out = g->fn(g->arg);
    g->done = 1;
    return NULL;
}
static __attribute__((unused)) void *wk_call_guarded(const char *label, wk_ptr_fn fn, void *arg, int secs, int *timed_out) {
    struct wk_guard g; g.fn = fn; g.arg = arg; g.out = NULL; g.done = 0;
    *timed_out = 0;
    pthread_t th;
    if (pthread_create(&th, NULL, wk_guard_thread, &g) != 0) { repl("  %s: cannot start guard thread, calling directly", label); return fn(arg); }
    for (int i = 0; i < secs * 20; ++i) { if (g.done) break; if (i > 0 && i % 20 == 0) repl("  %s: still running at %d s...", label, i / 20); usleep(50 * 1000); }
    if (!g.done) { *timed_out = 1; repl("  %s: STILL RUNNING after %d s - it hangs here (not a crash)", label, secs); pthread_detach(th); return (void *)-1; }
    pthread_join(th, NULL);
    return (void *)g.out;
}

static void *rl_init_fn(void *a) { void (*fn)(void) = (void (*)(void))a; if (fn) fn(); return NULL; }

static void *phase2_thread(void *unused) {
    (void)unused;
    g_rep = fopen(WKP_REPORT2, "w");
    repl("PS Play - system WebKit %s. Each step written before it runs. (b83: SIGTRAP caught, alt stack, call notes)",
         g_standalone ? "browser (relaunch mode)" : "test, phase 2 (in-app)");
    pp_crash_altstack_here();                 /* b83: a crash on this thread can now be reported */
    pp_crash_set_note("WebKit: before any call");
    { pthread_t wt; pthread_attr_t wa; pthread_attr_init(&wa); pthread_attr_setstacksize(&wa, 256 * 1024);
      if (pthread_create(&wt, &wa, freeze_watch_thread, NULL) == 0) pthread_detach(wt);
      pthread_attr_destroy(&wa); }
    log_memory(repl, "at phase start");
    if (!g_p1_done) { repl("running phase 1 first (safe, no loading):");
                      pthread_mutex_lock(&g_mx); phase1_body(); pthread_mutex_unlock(&g_mx); }

    /* step 1: load dependency modules from /system_ex/common_ex/lib.
     * The Vsh-prefixed names (libSceVshFreeType...) don't exist on fw4.00; use the base names. */
    static const char *const kDeps[] = {
        "/system/common/lib/libSceSysmodule.sprx",          /* usually pre-loaded */
        "/system/common/lib/libSceLibreSsl3.sprx",
        WKP_SYSLIB "/libScePosixForWebKit.sprx",
        WKP_SYSLIB "/libSceIcu.sprx",
        WKP_SYSLIB "/libSceGLSlimVSH.sprx",
        WKP_SYSLIB "/libcairo.sprx",
        WKP_SYSLIB "/libfontconfig.sprx",
        WKP_SYSLIB "/libfreetype.sprx",
        WKP_SYSLIB "/libharfbuzz.sprx",
        WKP_SYSLIB "/libpng16.sprx",
        WKP_SYSLIB "/libSceNKWebKitRequirements.sprx",
        NULL};
    repl("step 1: loading %d dependency modules", 11);
    int dep_ok = 0, dep_fail = 0;
    for (int i = 0; kDeps[i]; ++i) {
        int res2 = 0;
        const int h = sceKernelLoadStartModule(kDeps[i], 0, NULL, 0, NULL, &res2);
        repl("  %-52s -> %s %d", kDeps[i], h>=0?"ok":"FAIL", h);
        if (h >= 0) ++dep_ok; else ++dep_fail;
    }
    repl("  dep result: %d ok, %d failed", dep_ok, dep_fail);

    repl("step 1b: b84 - environment knobs before WebKit initialises: GIGACAGE_ENABLED=0 JSC_useJIT=false (read by WTF/JSC via getenv; "
         "a Gigacage virtual reservation or the JIT memory are the two init steps an app process may not be allowed)");
    setenv("GIGACAGE_ENABLED", "0", 1);
    setenv("JSC_useJIT", "false", 1);
    setenv("JSC_useDFGJIT", "false", 1);
    setenv("JSC_useFTLJIT", "false", 1);
    { /* the system libc has its own environment table: set the same there if we can find its setenv */
        int (*sys_setenv)(const char *, const char *, int) = (int (*)(const char *, const char *, int))wk_resolve("setenv");
        if (sys_setenv && (void *)sys_setenv != (void *)setenv) { sys_setenv("GIGACAGE_ENABLED", "0", 1); sys_setenv("JSC_useJIT", "false", 1); repl("  (also set in the system libc environment)"); }
    }
    int res_wk = 0;
    const int hwk = sceKernelLoadStartModule(WKP_SYSLIB "/libSceNKWebKit.sprx", 0, NULL, 0, NULL, &res_wk);
    repl("  -> %s handle=0x%x module_start=%d", hwk>=0?"loaded":"FAILED", hwk, res_wk);
    if (hwk < 0) { repl("STOP: libSceNKWebKit failed to load"); snprintf(g_status,sizeof g_status,"phase2: NKWebKit load failed 0x%x",(unsigned)hwk); goto out; }
    repl("step 2b: registering module segments with the crash handler (rip -> module +offset)");
    register_module(hwk, "libSceNKWebKit", repl);
    for (int i = 0; kDeps[i]; ++i) { int r2 = 0; const int h2 = sceKernelLoadStartModule(kDeps[i], 0, NULL, 0, NULL, &r2); if (h2 >= 0) register_module(h2, kDeps[i], repl); }
    log_memory(repl, "after loading the libraries");
    repl("step 2c: b84 - stderr unbuffered (an assert message survives a kernel kill), hooks on the exit paths");
    setvbuf(stderr, NULL, _IONBF, 0);
    wk_install_hooks();

    /* step 3: resolve the WK C API from the loaded NKWebKit */
    repl("step 3: resolving WK C API from handle 0x%x", hwk);
    memset(g_fn, 0, sizeof g_fn);
    int found = 0;
    for (int s = 0; s < F_COUNT; ++s) {
        void *a = NULL;
        if (sceKernelDlsym(hwk, kSyms[s], &a) == 0 && a) { g_fn[s] = a; ++found; }
        repl("  %-46s %s", kSyms[s], g_fn[s] ? "OK" : "--");
    }
    repl("  resolved %d / %d functions", found, F_COUNT);

    /* step 4: check the minimum set */
    /* accept either WKPagePaint or WKViewPaint as the draw function */
    if (!g_fn[F_PagePaint] && !g_fn[F_ViewPaint]) { repl("STOP: neither WKPagePaint nor WKViewPaint"); snprintf(g_status, sizeof g_status, "no paint function"); goto out; }
    static const int need[] = {F_CtxCreate, F_PageCfgCreate, F_ViewCreate, F_ViewGetPage,
                                F_ViewSetSize, F_ViewSetClient, F_StrCreate,
                                F_URLCreate, F_RLInit, -1};
    for (int i = 0; need[i] >= 0; ++i) {
        if (!g_fn[need[i]]) {
            repl("STOP: %s is missing (not in NKWebKit 0x%x)", kSyms[need[i]], hwk);
            snprintf(g_status, sizeof g_status, "phase2: %s missing", kSyms[need[i]]);
            goto out;
        }
    }

    /* step 5: single-process mode (no child WebContent process) */
    void *sp_fn = NULL;
    sceKernelDlsym(hwk, "WKContextSetUsesSingleWebProcess", &sp_fn);
    repl("step 5: WKContextSetUsesSingleWebProcess: %s", sp_fn ? "available" : "not found");

    /* sizes */
    if (!g_standalone) nsb_css_viewport(&g_cssw, &g_cssh);
    if (g_cssw < 640 || g_cssh < 360) { g_cssw = 1920; g_cssh = 1080; }
    float dpr = pp_display_w > 0 ? pp_display_w / 1920.0f : 1.0f;
    if (dpr < 1.0f) dpr = 1.0f;
    if (dpr > 2.0f) dpr = 2.0f;
    repl("display %dx%d -> CSS viewport %dx%d, backing scale %.3f", pp_display_w, pp_display_h, g_cssw, g_cssh, dpr);

    /* step 6: SKIP WKRunLoopInitializeMain - causes 13s hang+SIGKILL on fw4.00 from app context. */
    /* step 6: WKRunLoopInitializeMain is what the context/configuration functions need initialised. It can hang 13 s on
     * fw4.00 (connects to the GL compositor). Run it GUARDED: if it comes back within 6 s we proceed with the run loop up
     * (b67 showed WKContextConfigurationCreate crashing WITHOUT it). If it hangs, we note it and go on without it. */
    /* b69: first, confirm the REAL privileges on this very thread (the user said the app is elevated by the helper -
     * verify it instead of assuming), then try to start the GL compositor SlimGLServerProcess BEFORE the run loop, since
     * WKRunLoopInitializeMain blocks waiting for it. */
    repl("step 5b: privileges here: uid=%d euid=%d", (int)getuid(), (int)geteuid());

    /* b70: THE PEGASUS RECIPE. WKRunLoopInitializeMain needs a CURRENT GL context on this thread. PS Play already has
     * an EGL/GL 4.6 context (it is "Native GL"); we make a SHARED context current here, exactly as the pegasus-dl
     * browser does (eglMakeCurrent before the WebKit run loop). Without this the run loop hangs looking for a GPU. */
    repl("step 5c: making PS Play's EGL context current on this thread (Pegasus recipe)");
    int egl_rc = pp_egl_make_shared_current();
    repl("  pp_egl_make_shared_current -> %d (%s)", egl_rc,
         egl_rc == 0 ? "shared context current" : egl_rc == 1 ? "a context was already current" : "FAILED - run loop may hang");

    /* b74: the Pegasus recipe uses sony_run_loop_cycle (a NON-blocking cycle), NOT WKRunLoopInitializeMain (which blocks
     * waiting for the compositor and gets SIGKILLed). Prefer it if libSceNKWebKit exports it. */
    /* b75: sony_run_loop_cycle is Pegasus's OWN function (not a libSceNKWebKit export - b74 resolved it "no"). Pegasus
     * reaches "run loop initialized" WITHOUT a blocking WKRunLoopInitializeMain: it validates the API set with a GL
     * context current, then drives WKRunLoopRunMain itself. We now have the EGL context current (step 5c -> 0), so we
     * SKIP WKRunLoopInitializeMain entirely and go straight to building the context/view. The b67 crash here happened
     * WITHOUT a current GL context; with it current, the create calls may finally succeed. */
    repl("step 6: SKIP WKRunLoopInitializeMain (Pegasus-style: EGL current, no blocking init). Going to context create.");

    /* b76: before the context config, probe whether ANY WK call works now (post-EGL). WKStringCreateWithUTF8CString and
     * WKPreferencesCreate are the most harmless. If THESE crash too, WebKit is simply not usable from this process; if
     * they work but WKContextConfigurationCreate crashes, the problem is specific to that call/order. */
    /* b77: the b76 probe ran via wk_call_guarded, i.e. on a SEPARATE thread where the EGL context is NOT current -
     * that is why it crashed. Call the harmless functions DIRECTLY on THIS thread (EGL current here). If they work,
     * WebKit IS usable inside the app with the GL context current, and the elfldr-process crash was a red herring. */
    repl("step 6b: probing harmless WK calls DIRECTLY on the EGL-current thread (no watchdog thread)");
    {
        repl("  calling WKStringCreateWithUTF8CString directly... (b83: if the app dies here, crash_last.log now says why)");
        WK_IN("WKStringCreateWithUTF8CString (first call ever: bmalloc/WTF initialise here)");
        void *str = g_fn[F_StrCreate] ? ((void*(*)(const char*))g_fn[F_StrCreate])("about:blank") : NULL;
        WK_OUT();
        repl("  WKStringCreateWithUTF8CString -> %p (if this line printed, it did NOT crash)", str);
        log_memory(repl, "after the first WebKit call");
        repl("  calling WKPreferencesCreate directly...");
        WK_IN("WKPreferencesCreate");
        void *prefs = g_fn[F_PrefsCreate] ? ((void*(*)(void))g_fn[F_PrefsCreate])() : NULL;
        WK_OUT();
        repl("  WKPreferencesCreate -> %p (if printed, no crash)", prefs);
        repl("  calling WKContextConfigurationCreate directly...");
        WK_IN("WKContextConfigurationCreate");
        void *tcfg = g_fn[F_CfgCreate] ? ((void*(*)(void))g_fn[F_CfgCreate])() : NULL;
        WK_OUT();
        repl("  WKContextConfigurationCreate -> %p (if printed, no crash)", tcfg);
    }

    /* step 7: build a context Configuration with the NK process paths (web + network) and the user id, then create the
     * context FROM that configuration. The bare WKContextCreate() crashed on fw4.00 (b65 log stops right at it, no return):
     * it starts a WebContent process with default paths that don't exist in our sandbox. Giving the real NK paths up front
     * is what the analysed system-WebKit app does. The create call is guarded: if it hangs we log it instead of dying. */
    repl("step 7a: WKContextConfigurationCreate + process paths");
    WK_IN("WKContextConfigurationCreate");
    void *cfg = g_fn[F_CfgCreate] ? ((void*(*)(void))g_fn[F_CfgCreate])() : NULL;
    WK_OUT();
    repl("  cfg %p; web=%s net=%s", cfg, g_webp, g_netp);
    if (cfg) {
        WK_IN("WKContextConfiguration set paths/user");
        if (g_fn[F_CfgSetWebPath]) ((void(*)(void*,void*))g_fn[F_CfgSetWebPath])(cfg, wkstr(g_webp));
        if (g_fn[F_CfgSetNetPath]) ((void(*)(void*,void*))g_fn[F_CfgSetNetPath])(cfg, wkstr(g_netp));
        int uid = -1; sceUserServiceGetInitialUser(&uid);
        if (g_fn[F_CfgSetUser]) ((void(*)(void*,int32_t))g_fn[F_CfgSetUser])(cfg, uid);
        WK_OUT();
        repl("  process paths + user 0x%08x set on cfg", (unsigned)uid);
    }
    /* b83: NOT guarded any more. wk_call_guarded ran the call on a helper thread where the EGL context is NOT current
     * (the b77 finding) and where WebKit's "main thread" bookkeeping does not match the thread that later runs the loop.
     * Every WebKit call now happens on THIS thread; the freeze watch thread reports a hang, the crash handler a trap. */
    repl("step 7b: WKContextCreateWithConfiguration (direct, on this thread)");
    void *ctx = NULL;
    if (cfg && g_fn[F_CtxCreateCfg]) {
        WK_IN("WKContextCreateWithConfiguration");
        ctx = ((void*(*)(void*))g_fn[F_CtxCreateCfg])(cfg);
        WK_OUT();
    }
    repl("  -> ctx %p", ctx);
    if (!ctx && g_fn[F_CtxCreate]) {
        repl("step 7c: fallback WKContextCreate() (direct)");
        WK_IN("WKContextCreate");
        ctx = ((void*(*)(void))g_fn[F_CtxCreate])();
        WK_OUT();
        repl("  -> ctx %p", ctx);
    }
    if (!ctx) { repl("STOP: no context"); goto out; }
    /* preferences: accelerated compositing / drawing OFF (software paint via WKViewPaint) */
    WK_IN("WKPreferencesCreate + accelerated off + single web process");
    void *prefs_early = g_fn[F_PrefsCreate] ? ((void*(*)(void))g_fn[F_PrefsCreate])() : NULL;
    if (prefs_early) {
        repl("step 7d: prefs: AcceleratedCompositing + AcceleratedDrawing OFF");
        if (g_fn[F_PrefsSetAC]) ((void(*)(void*,_Bool))g_fn[F_PrefsSetAC])(prefs_early, 0);
        if (g_fn[F_PrefsSetAD]) ((void(*)(void*,_Bool))g_fn[F_PrefsSetAD])(prefs_early, 0);
    }
    if (sp_fn) { repl("  WKContextSetUsesSingleWebProcess(ctx, 1)"); ((void(*)(void*,int))sp_fn)(ctx, 1); }
    WK_OUT();

    repl("step 8: WKPageConfigurationCreate + SetContext + SetPreferences + DataStore");
    WK_IN("WKPageConfigurationCreate + setters");
    void *pc = ((void*(*)(void))g_fn[F_PageCfgCreate])();
    if (g_fn[F_PageCfgSetCtx]) ((void(*)(void*,void*))g_fn[F_PageCfgSetCtx])(pc, ctx);
    if (prefs_early && g_fn[F_PageCfgSetPrefs]) ((void(*)(void*,void*))g_fn[F_PageCfgSetPrefs])(pc, prefs_early);
    if (g_fn[F_DataStoreNP] && g_fn[F_PageCfgSetStore]) ((void(*)(void*,void*))g_fn[F_PageCfgSetStore])(pc, ((void*(*)(void))g_fn[F_DataStoreNP])());
    WK_OUT();

    repl("step 9: WKViewCreate -> WebKit starts its web process here");
    WK_IN("WKViewCreate (spawns NKWebProcess)");
    g_view = ((void*(*)(void*))g_fn[F_ViewCreate])(pc);
    WK_OUT();
    repl("  -> view %p", g_view);
    if (!g_view) { repl("STOP: no view"); goto out; }

    static wk_view_client_v0 client;
    memset(&client, 0, sizeof client); client.version = 0; client.needs_display = on_needs_display;
    repl("step 10: WKViewSetViewClient + size %dx%d + visible/focus", g_cssw, g_cssh);
    WK_IN("WKViewSetViewClient/Size/Visible/Active/Focus");
    ((void(*)(void*,const void*))g_fn[F_ViewSetClient])(g_view, &client);
    ((void(*)(void*,wk_size))g_fn[F_ViewSetSize])(g_view, (wk_size){g_cssw, g_cssh});
    if (g_fn[F_ViewSetVisible]) ((void(*)(void*,_Bool))g_fn[F_ViewSetVisible])(g_view, 1);
    if (g_fn[F_ViewSetActive])  ((void(*)(void*,_Bool))g_fn[F_ViewSetActive])(g_view, 1);
    if (g_fn[F_ViewSetFocus])   ((void(*)(void*,_Bool))g_fn[F_ViewSetFocus])(g_view, 1);
    WK_OUT();

    repl("step 11: WKViewGetPage");
    WK_IN("WKViewGetPage");
    g_page = ((void*(*)(void*))g_fn[F_ViewGetPage])(g_view);
    WK_OUT();
    repl("  -> page %p", g_page);
    if (!g_page) { repl("STOP: no page"); goto out; }

    if (!set_scale(dpr) && !set_scale(1.0f)) goto out;

    if (!g_standalone) { repl("step 12: routing PS Play's browser input to WebKit (full-screen takeover)"); nsb_ext_set(&kExtOps); }
    else repl("step 12: relaunch mode - frames go to the GL sink, input comes from main.cpp");

    /* step 13: load the URL the user was already browsing, or fall back to example.com */
    char replay[2048] = "";
    if (g_start_url[0]) snprintf(replay, sizeof replay, "%s", g_start_url);
    else if (!g_standalone) nsb_current_url(replay, sizeof replay);
    WK_IN("WKPageLoadURL / WKPageLoadHTMLString (first navigation)");
    if (replay[0] && strncmp(replay, "about:", 6)) {
        repl("step 13: WKPageLoadURL(%s) - replaying current browser URL", replay);
        ((void(*)(void*,void*))g_fn[F_PageLoadURL])(g_page, wkurl(replay));
    } else if (g_fn[F_PageLoadHTML]) {
        repl("step 13: WKPageLoadHTMLString (welcome page)");
        ((void(*)(void*,void*,void*))g_fn[F_PageLoadHTML])(g_page, wkstr(kTestPage), wkurl("about:blank"));
    } else {
        repl("step 13: WKPageLoadURL (https://example.com)");
        ((void(*)(void*,void*))g_fn[F_PageLoadURL])(g_page, wkurl("https://example.com/"));
    }
    WK_OUT();

    pthread_t th;
    pthread_create(&th, NULL, monitor_thread, NULL); pthread_detach(th);
    pthread_create(&th, NULL, ticker_thread, NULL); pthread_detach(th);

    if (g_fn[F_RLRun]) {
        repl("step 14: WKRunLoopRunMain (blocks here - WebKit event loop)");
        pp_crash_set_note("WebKit: inside WKRunLoopRunMain (event loop)");
        ((void(*)(void))g_fn[F_RLRun])();
        WK_OUT();
        repl("WKRunLoopRunMain returned");
        g_p2_state = 3; /* b83: the engine is over (exit requested or the loop ended) */
    } else {
        repl("step 14: no WKRunLoopRunMain - waiting 30 s without event loop");
        for (int i = 0; i < 30; ++i) sleep(1);
    }
    return NULL;
out:
    if (g_rep) { fclose(g_rep); g_rep = NULL; }
    g_p2_state = 2;
    return NULL;
}


int wk_probe2_start(char *summary, int cap) {
    if (g_p2_state == 1 || g_p2_state == 2) {   /* already started: show WebKit again (the report may have replaced it) */
        if (g_page) nsb_ext_set(&kExtOps);
        if (summary && cap > 0) snprintf(summary, (size_t)cap, "WebKit: %s", g_status);
        return 0;
    }
    mkdir(WKP_DIR, 0777);
    g_p2_state = 1;
    snprintf(g_status, sizeof g_status, "starting...");
    pthread_t th;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 16u << 20);
    const int r = pthread_create(&th, &at, phase2_thread, NULL);
    pthread_attr_destroy(&at);
    if (r != 0) { g_p2_state = 0; snprintf(g_status, sizeof g_status, "thread error %d", r); }
    else pthread_detach(th);
    if (summary && cap > 0) snprintf(summary, (size_t)cap, "WebKit phase 2 started - report: " WKP_REPORT2);
    return r == 0;
}

/* ---------------------------------------------------------------- b83: the engine as used by the relaunch mode (main.cpp)
 * Same pipeline as phase 2, but: frames go to `sink` (ARGB32, device pixels), nothing touches PS Play's browser page
 * (there is none in that process), input comes from wk_engine_input, the first page is `url`. */
int wk_engine_start_standalone(int cssw, int cssh, float dpr, const char *url,
                               void (*sink)(const unsigned char *argb, int w, int h, float dpr)) {
    (void)dpr; /* chosen from pp_display_w inside phase2_thread, same adaptive rule as in-app */
    if (g_p2_state == 1) return 0;
    mkdir(WKP_DIR, 0777);
    g_standalone = 1; g_sink = sink;
    g_cssw = cssw > 0 ? cssw : 1920; g_cssh = cssh > 0 ? cssh : 1080;
    snprintf(g_start_url, sizeof g_start_url, "%s", url ? url : "");
    g_p2_state = 1;
    snprintf(g_status, sizeof g_status, "starting...");
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 32u << 20);
    const int r = pthread_create(&th, &at, phase2_thread, NULL);
    pthread_attr_destroy(&at);
    if (r != 0) { g_p2_state = 0; snprintf(g_status, sizeof g_status, "thread error %d", r); return 0; }
    pthread_detach(th);
    return 1;
}
void wk_engine_input(int kind, int x, int y, int dx, int dy) { if (g_page) send_input(kind, x, y, dx, dy); }
void wk_engine_open(const char *url) { ext_open(url); }
void wk_engine_stop(void) { if (g_page) send_input(6, 0, 0, 0, 0); }
int wk_engine_state(void) { return g_p2_state; }   /* 0 idle, 1 running, 2 test done, 3 loop ended */
int wk_engine_frames(void) { return g_paints; }
void wk_engine_css_size(int *w, int *h) { if (w) *w = g_cssw; if (h) *h = g_cssh; }

const char *wk_probe2_status(void) { return g_status; }
int wk_probe2_state(void) { return g_p2_state; }

/* ---------------------------------------------------------------- the report page */
static void sb_add(char **b, size_t *n, size_t *cap, const char *s, size_t len) {
    if (*n + len + 1 > *cap) { size_t c = *cap ? *cap : 65536; while (c < *n + len + 1) c *= 2; char *nb = (char *)realloc(*b, c); if (!nb) return; *b = nb; *cap = c; }
    memcpy(*b + *n, s, len); *n += len; (*b)[*n] = 0;
}
static void sb_str(char **b, size_t *n, size_t *cap, const char *s) { sb_add(b, n, cap, s, strlen(s)); }
static void sb_file_escaped(char **b, size_t *n, size_t *cap, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { sb_str(b, n, cap, "(not run yet)"); return; }
    char chunk[4096]; size_t r;
    while ((r = fread(chunk, 1, sizeof chunk, f)) > 0)
        for (size_t i = 0; i < r; ++i) {
            const char c = chunk[i];
            if (c == '<') sb_str(b, n, cap, "&lt;"); else if (c == '>') sb_str(b, n, cap, "&gt;"); else if (c == '&') sb_str(b, n, cap, "&amp;");
            else sb_add(b, n, cap, &c, 1);
        }
    fclose(f);
}
static void sb_base64(char **b, size_t *n, size_t *cap, const unsigned char *d, size_t len) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char o[4];
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < len ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < len ? d[i + 2] : 0);
        o[0] = T[v >> 18 & 63]; o[1] = T[v >> 12 & 63]; o[2] = i + 1 < len ? T[v >> 6 & 63] : '='; o[3] = i + 2 < len ? T[v & 63] : '=';
        sb_add(b, n, cap, o, 4);
    }
}

/* returns a malloc'd HTML page (caller frees) */
char *wk_probe_report_html(void) {
    nsb_ext_set(NULL);   /* show the report, not WebKit (phase 2 entry shows WebKit again) */
    char *b = NULL; size_t n = 0, cap = 0;
    sb_str(&b, &n, &cap, "<html><head><meta charset=utf-8><style>body{background:#16181d;color:#e8eaed;font-family:sans-serif;margin:24px}"
                         "h1{font-size:30px}h2{font-size:22px;margin-top:28px;color:#8ab4f8}pre{font-size:15px;white-space:pre-wrap;background:#202329;padding:14px;border-radius:10px}"
                         "img{border-radius:10px;margin:6px 12px 6px 0;border:1px solid #444}</style></head><body><h1>PS Play - system WebKit test</h1>");
    sb_str(&b, &n, &cap, "<p>Status: "); sb_str(&b, &n, &cap, g_status[0] ? g_status : "phase 2 not run"); sb_str(&b, &n, &cap, "</p>");
    if (g_thumb[0] || g_thumb[1]) {
        sb_str(&b, &n, &cap, "<h2>Frames drawn by WebKit (8 s and 24 s)</h2>");
        for (int k = 0; k < 2; ++k) if (g_thumb[k]) { sb_str(&b, &n, &cap, "<img width=640 height=360 src=\"data:image/png;base64,"); sb_base64(&b, &n, &cap, g_thumb[k], g_thumb_len[k]); sb_str(&b, &n, &cap, "\">"); }
    }
    sb_str(&b, &n, &cap, "<h2>Phase 2 (" WKP_REPORT2 ")</h2><pre>"); sb_file_escaped(&b, &n, &cap, WKP_REPORT2);
    sb_str(&b, &n, &cap, "</pre><h2>Phase 1 (" WKP_REPORT1 ")</h2><pre>"); sb_file_escaped(&b, &n, &cap, WKP_REPORT1);
    sb_str(&b, &n, &cap, "</pre></body></html>");
    return b;
}
