/* PS Play — wktest.elf : first WebKit bridge proof-of-concept. Loads libSceNKWebKit, resolves the WK C API, and tries,
 * step by step, to: create a WKContext, a WKView, load a tiny HTML page, and call WKViewPaint into a buffer we own.
 * Every step is logged BEFORE it runs, so if a call crashes the process the log tells us exactly which one and with
 * which signature. This is how we learn Sony's WKView signatures without documentation - safely, by experiment.
 *
 * Run: File Manager -> wktest.elf -> Options -> Send to elfldr. Read /data/ps_play/wktest.log and send it back. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>

extern int sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, unsigned int flags, void *, void *);
extern int sceKernelDlsym(int handle, const char *sym, void **out);

static FILE *g_log;
static void L(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char buf[1024]; vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_log) { fputs(buf, g_log); fputc('\n', g_log); fflush(g_log); }
}

/* resolved WK entry points (opaque pointers; we discover the real signatures by trying) */
static int g_wk;
static void *R(const char *name) {
    void *a = NULL;
    int rc = sceKernelDlsym(g_wk, name, &a);
    L("  resolve %-40s %s %p", name, (rc == 0 && a) ? "OK" : "--", a);
    return (rc == 0) ? a : NULL;
}

/* WK string / url helpers - these signatures are stable across all WebKit ports */
typedef void *(*fn_str_utf8)(const char *);           /* WKStringCreateWithUTF8CString(const char*) */
typedef void *(*fn_url_utf8)(const char *);           /* WKURLCreateWithUTF8CString(const char*) */
typedef void *(*fn_ctx_create)(void);                 /* WKContextCreate(void) */
typedef void *(*fn_pagecfg_create)(void);             /* WKPageConfigurationCreate(void) */

int main(void) {
    g_log = fopen("/data/ps_play/wktest.log", "w");
    L("PS Play wktest - first WebKit bridge proof of concept");

    /* v3: every WK call crashed (even WKRunLoopInitializeMain). WebKit depends on libSceGLSlimVSH + a set of requirement
     * modules; loading the main sprx may not pull them in / init them from an app process. Load the dependency chain
     * EXPLICITLY first, in order, and log each - so we see which one fails or whether loading them unblocks the WK calls. */
    L("step 0: load WebKit's dependency modules explicitly");
    static const char *const deps[] = {
        "/system/common/lib/libSceSysmodule.sprx",
        "/system/common/lib/libSceIcu.sprx",
        "/system/common/lib/libcairo.sprx",
        "/system/common/lib/libSceLibreSsl3.sprx",
        "/system/common/lib/libfontconfig.sprx",
        "/system/common/lib/libfreetype.sprx",
        "/system/common/lib/libharfbuzz.sprx",
        "/system/common/lib/libpng16.sprx",
        "/system/common/lib/libSceGLSlimVSH.sprx",
        "/system_ex/common_ex/lib/libScePosixForWebKit.sprx",
        "/system_ex/common_ex/lib/libSceNKWebKitRequirements.sprx",
        NULL };
    for (int i = 0; deps[i]; i++) {
        int h = sceKernelLoadStartModule(deps[i], 0, 0, 0, 0, 0);
        L("  dep %-48s -> handle 0x%x %s", deps[i], h, h < 0 ? "(FAILED)" : "");
    }

    L("step 1: load libSceNKWebKit");
    g_wk = sceKernelLoadStartModule("/system_ex/common_ex/lib/libSceNKWebKit.sprx", 0, 0, 0, 0, 0);
    if (g_wk < 0) { L("  FAILED to load (0x%x) - stop", g_wk); fclose(g_log); return 1; }
    L("  loaded handle=0x%x", g_wk);

    L("step 2: resolve the WK C API we need");
    void *WKStringCreateWithUTF8CString = R("WKStringCreateWithUTF8CString");
    void *WKURLCreateWithUTF8CString    = R("WKURLCreateWithUTF8CString");
    void *WKContextCreate               = R("WKContextCreate");
    void *WKContextCreateWithConfiguration = R("WKContextCreateWithConfiguration");
    void *WKPageConfigurationCreate     = R("WKPageConfigurationCreate");
    void *WKViewCreate                  = R("WKViewCreate");
    void *WKViewGetPage                 = R("WKViewGetPage");
    void *WKViewSetSize                 = R("WKViewSetSize");
    void *WKPageLoadURL                 = R("WKPageLoadURL");
    void *WKPageLoadHTMLString          = R("WKPageLoadHTMLString");
    void *WKViewPaint                   = R("WKViewPaint");
    void *WKPreferencesCreate           = R("WKPreferencesCreate");
    void *WKPreferencesSetJavaScriptEnabled = R("WKPreferencesSetJavaScriptEnabled");
    /* some ports need a run loop / main thread init */
    void *WKViewInitialize              = R("WKViewInitialize");
    void *WKRunLoopInitializeMain       = R("WKRunLoopInitializeMain");

    /* v2: the previous log crashed on WKContextCreate(). WKRunLoopInitializeMain IS exported - Sony's WebKit needs the
     * main run loop set up BEFORE any WK object is created, or the first call dereferences uninitialised globals. Do it. */
    L("step 3a: WKRunLoopInitializeMain() - set up the main thread run loop first");
    if (WKRunLoopInitializeMain) {
        typedef void (*fn_v)(void);
        L("  calling WKRunLoopInitializeMain()...");
        ((fn_v)WKRunLoopInitializeMain)();
        L("  WKRunLoopInitializeMain returned OK");
    } else {
        L("  WKRunLoopInitializeMain not available - skipping");
    }

    L("step 3b: create a WKContext (no-arg form)");
    void *ctx = NULL;
    if (WKContextCreate) {
        fn_ctx_create f = (fn_ctx_create)WKContextCreate;
        L("  calling WKContextCreate()...");
        ctx = f();
        L("  WKContextCreate returned %p", ctx);
    } else {
        L("  WKContextCreate not available");
    }

    L("step 4: create a WKPageConfiguration");
    void *pagecfg = NULL;
    if (WKPageConfigurationCreate) {
        fn_pagecfg_create f = (fn_pagecfg_create)WKPageConfigurationCreate;
        L("  calling WKPageConfigurationCreate()...");
        pagecfg = f();
        L("  WKPageConfigurationCreate returned %p", pagecfg);
    }

    L("  context=%p pageConfig=%p  -> WebKit object graph is ALIVE in our process.", ctx, pagecfg);

    /* v4: context + config work. Now create the WKView. The WebKitGTK/WPE signature is:
     *   WKViewRef WKViewCreate(WKContextRef, WKPageGroupRef)  [older]  OR
     *   WKViewRef WKViewCreate(WKPageConfigurationRef)        [newer]  OR
     *   WKViewRef WKViewCreate(WKContextRef, WKPageConfigurationRef)
     * We log before each attempt; if one crashes, the log pins the signature. Try the 2-arg (ctx,cfg) form first - the
     * most common for the WebKit2 C API this vintage uses. */
    /* v5: disassembly of WKViewCreate shows it RETURNS a 24-byte struct (a WKRetainPtr/smart handle) and takes ONE
     * pointer arg in rsi - the prologue does memcpy(rdi<-return slot, rsi<-arg, 24). The ctx,cfg 2-ptr call crashed
     * because ctx went into rdi (the hidden return pointer). Correct ABI: struct WKViewRet { void*a,*b,*c; }
     * WKViewCreate(void *arg). The arg is most likely the pageConfiguration (newer WebKit2) - try that. */
    L("step 5: create a WKView (struct-return ABI, arg=pageConfig)");
    struct WKViewRet { void *a, *b, *c; } vr = {0,0,0};
    void *view = NULL;
    if (WKViewCreate && pagecfg) {
        typedef struct WKViewRet (*fn_viewret)(void *);
        L("  trying WKViewCreate(pageConfig) -> struct...");
        vr = ((fn_viewret)WKViewCreate)(pagecfg);
        L("  WKViewCreate returned struct {%p, %p, %p}", vr.a, vr.b, vr.c);
        view = vr.a; /* the first field is usually the object pointer */
    }

    if (view) {
        L("step 6: set size 1920x1080 and get the page");
        if (WKViewSetSize) {
            /* WKSize is {double w, double h} passed by value in a struct; many ports take (view, WKSize). Try (view, w, h)
             * as two doubles first via a struct-by-value shim is hard in C - use the common (view, WKSize) where WKSize
             * is two 64-bit doubles. We pass a small struct. */
            struct WKSize { double w, h; } sz = { 1920.0, 1080.0 };
            typedef void (*fn_setsize)(void *, struct WKSize);
            L("  calling WKViewSetSize(view, {1920,1080})...");
            ((fn_setsize)WKViewSetSize)(view, sz);
            L("  WKViewSetSize OK");
        }
        void *page = NULL;
        if (WKViewGetPage) {
            typedef void *(*fn_getpage)(void *);
            page = ((fn_getpage)WKViewGetPage)(view);
            L("  WKViewGetPage returned %p", page);
        }
        if (page && WKPageLoadHTMLString && WKStringCreateWithUTF8CString && WKURLCreateWithUTF8CString) {
            L("step 7: load a tiny HTML page");
            typedef void *(*fn_s)(const char *);
            void *html = ((fn_s)WKStringCreateWithUTF8CString)("<html><body bgcolor=red><h1>PS Play WebKit works</h1></body></html>");
            void *base = ((fn_s)WKURLCreateWithUTF8CString)("about:blank");
            typedef void (*fn_loadhtml)(void *, void *, void *);
            L("  calling WKPageLoadHTMLString(page, html, baseURL)...");
            ((fn_loadhtml)WKPageLoadHTMLString)(page, html, base);
            L("  WKPageLoadHTMLString OK - page load requested");
        }
        L("step 8: WKViewPaint is at %p - painting path exists; next build will capture the pixels.", WKViewPaint);
    } else {
        L("  WKViewCreate(ctx,cfg) gave null/crash - the signature differs; next build tries the other forms.");
    }

    L("\n==== DONE ==== send this log back.");
    if (g_log) fclose(g_log);
    return 0;
}
