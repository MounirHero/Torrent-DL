/* PS Play — wkprobe.elf : ADVANCED WebKit ABI probe with CRASH RECOVERY. A SIGSEGV/SIGBUS handler + setjmp/longjmp let
 * us TRY a risky call, survive a crash, log it, and move on to the next candidate - all in ONE run. This maps the Sony
 * WKView ABI (WKViewCreate / WKViewSetSize / WKViewGetPage / WKViewPaint) without one-crash-per-reboot ping-pong.
 *
 * Run: File Manager -> wkprobe.elf -> Options -> Send to elfldr. Read /data/ps_play/wkprobe.log and send it back. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>

extern int sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, unsigned int flags, void *, void *);
extern int sceKernelDlsym(int handle, const char *sym, void **out);

static FILE *g_log;
static void L(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char buf[1024]; vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_log) { fputs(buf, g_log); fputc('\n', g_log); fflush(g_log); }
}

/* ---- crash recovery: run a candidate call; if it faults, longjmp back and report ---- */
static sigjmp_buf g_jb;
static volatile int g_crashed;
static void on_fault(int sig) { g_crashed = sig; siglongjmp(g_jb, 1); }

static char g_altstack[65536];
static void install_handlers(void) {
    /* an alternate signal stack: if a WebKit call corrupts/overflows the normal stack, the handler still runs here */
    stack_t ss; memset(&ss, 0, sizeof ss);
    ss.ss_sp = g_altstack; ss.ss_size = sizeof g_altstack; ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fault; sigemptyset(&sa.sa_mask); sa.sa_flags = SA_ONSTACK;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS,  &sa, NULL);
    sigaction(SIGILL,  &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
}

/* TRY(label, stmt): execute stmt under crash protection, logging crash vs ok */
#define TRY(desc, stmt) do { \
    L("  TRY  %s", desc); \
    g_crashed = 0; \
    if (sigsetjmp(g_jb, 1) == 0) { stmt; L("    -> OK (no crash)"); } \
    else { L("    -> CRASHED (signal %d)", g_crashed); } \
} while (0)

static int g_wk;
static void *R(const char *n){ void *a=NULL; sceKernelDlsym(g_wk,n,&a); return a; }

/* candidate WKView return shapes */
struct Ret24 { void *a,*b,*c; };
struct WKSize { double w,h; };

int main(void) {
    g_log = fopen("/data/ps_play/wkprobe.log", "w");
    L("PS Play wkprobe - advanced WebKit ABI probe with crash recovery");
    install_handlers();
    L("crash handlers installed (SIGSEGV/SIGBUS/SIGILL/SIGABRT -> recover)");

    /* dependencies first (proven order) */
    static const char *const deps[] = {
        "/system/common/lib/libSceSysmodule.sprx",
        "/system_ex/common_ex/lib/libScePosixForWebKit.sprx",
        "/system_ex/common_ex/lib/libSceNKWebKitRequirements.sprx", NULL };
    for (int i=0; deps[i]; i++) { int h=sceKernelLoadStartModule(deps[i],0,0,0,0,0); L("dep %s -> 0x%x", deps[i], h); }
    g_wk = sceKernelLoadStartModule("/system_ex/common_ex/lib/libSceNKWebKit.sprx",0,0,0,0,0);
    L("libSceNKWebKit -> 0x%x", g_wk);

    void *WKRunLoopInitializeMain = R("WKRunLoopInitializeMain");
    void *WKContextCreate = R("WKContextCreate");
    void *WKPageConfigurationCreate = R("WKPageConfigurationCreate");
    void *WKPageGroupCreateWithIdentifier = R("WKPageGroupCreateWithIdentifier");
    void *WKStringCreateWithUTF8CString = R("WKStringCreateWithUTF8CString");
    void *WKViewCreate = R("WKViewCreate");
    void *WKViewGetPage = R("WKViewGetPage");
    void *WKViewSetSize = R("WKViewSetSize");
    void *WKViewPaint = R("WKViewPaint");

    if (WKRunLoopInitializeMain) { typedef void(*f)(void); ((f)WKRunLoopInitializeMain)(); L("WKRunLoopInitializeMain OK"); }
    void *ctx=NULL,*cfg=NULL,*grp=NULL;
    if (WKContextCreate){ typedef void*(*f)(void); ctx=((f)WKContextCreate)(); L("ctx=%p",ctx); }

    /* v4 log: both WKPageLoadURL and WKPageLoadHTMLString crashed -> WebKit tries to spin up a separate WebContent
     * process. BUT WKContextSetUsesSingleWebProcess EXISTS - it makes WebContent run IN-PROCESS. Call it right after
     * context creation (before the view) so loading a page renders in our process instead of launching an IPC child. */
    void *WKContextSetUsesSingleWebProcess = R("WKContextSetUsesSingleWebProcess");
    if (ctx && WKContextSetUsesSingleWebProcess) {
        typedef void(*f)(void*,int);
        L("calling WKContextSetUsesSingleWebProcess(ctx, true) - render in-process, no WebContent child");
        g_crashed=0;
        if (sigsetjmp(g_jb,1)==0){ ((f)WKContextSetUsesSingleWebProcess)(ctx,1); L("  single-process mode set OK"); }
        else L("  single-process call CRASHED (sig %d) - trying (ctx) 1-arg next run if needed", g_crashed);
    }
    if (WKPageConfigurationCreate){ typedef void*(*f)(void); cfg=((f)WKPageConfigurationCreate)(); L("cfg=%p",cfg); }
    if (WKPageGroupCreateWithIdentifier && WKStringCreateWithUTF8CString){
        typedef void*(*fs)(const char*); void*id=((fs)WKStringCreateWithUTF8CString)("psplay");
        typedef void*(*fg)(void*); grp=((fg)WKPageGroupCreateWithIdentifier)(id); L("pageGroup=%p",grp);
    }

    /* v2: all 6 WKViewCreate signatures crashed - and after the first crash the later ones hit SIGILL (poisoned state).
     * So WKViewCreate is likely NOT the Sony way to make an off-screen page. Enumerate what OTHER creation functions
     * exist - Sony's port may use WKPageCreate / WKWebView / a WKViewClient, or an offscreen "bundle" path. We only
     * RESOLVE them (no call = no crash) to see which exist, then probe the most likely ONE. */
    /* ===== OPTION 2 TEST: does JavaScriptCore actually RUN code in-process (no WebContent needed)? =====
     * This is the whole point now: use JSC (with JIT) as a fast JS engine, independent of the WKView/WebContent path.
     * JSGlobalContextCreate + JSEvaluateScript must work standalone. If '2+40' evaluates to 42, we have a fast JS engine. */
    L("\n===== JAVASCRIPTCORE STANDALONE EXECUTION TEST (option 2) =====");
    void *JSGlobalContextCreate = R("JSGlobalContextCreate");
    void *JSGlobalContextCreateInGroup = R("JSGlobalContextCreateInGroup");
    void *JSStringCreateWithUTF8CString = R("JSStringCreateWithUTF8CString");
    void *JSEvaluateScript = R("JSEvaluateScript");
    void *JSValueToNumber = R("JSValueToNumber");
    void *JSValueIsNumber = R("JSValueIsNumber");
    void *JSStringRelease = R("JSStringRelease");
    void *JSGlobalContextRelease = R("JSGlobalContextRelease");
    L("  JSGlobalContextCreate=%p JSEvaluateScript=%p JSValueToNumber=%p", JSGlobalContextCreate, JSEvaluateScript, JSValueToNumber);

    void *jsctx = NULL;
    if (JSGlobalContextCreate) {
        typedef void*(*f)(void*);
        TRY("JSGlobalContextCreate(NULL)", jsctx=((f)JSGlobalContextCreate)(NULL));
        L("    jsctx=%p", jsctx);
    }
    if (jsctx && JSStringCreateWithUTF8CString && JSEvaluateScript) {
        typedef void*(*fs)(const char*);
        void *script = ((fs)JSStringCreateWithUTF8CString)("2 + 40");
        /* JSValueRef JSEvaluateScript(JSContextRef ctx, JSStringRef script, JSObjectRef thisObject,
         *                             JSStringRef sourceURL, int startingLineNumber, JSValueRef* exception) */
        typedef void*(*fe)(void*,void*,void*,void*,int,void**);
        void *result=NULL, *exc=NULL;
        TRY("JSEvaluateScript(ctx, '2 + 40')", result=((fe)JSEvaluateScript)(jsctx, script, NULL, NULL, 1, &exc));
        L("    result value ref=%p exception=%p", result, exc);
        if (result && JSValueToNumber) {
            typedef double(*fn)(void*,void*,void**);
            double n = -1; void *exc2=NULL;
            TRY("JSValueToNumber(result)", n=((fn)JSValueToNumber)(jsctx, result, &exc2));
            L("    >>> JavaScript '2 + 40' = %d   %s", (int)n, (int)n==42 ? "*** JSC EXECUTES JS CORRECTLY - option 2 CONFIRMED ***" : "(unexpected)");
        }
    }

    L("\n=== enumerating alternative page/view creators (resolve only) ===");
    static const char *const alts[] = {
        "WKPageCreate", "WKPageCreateWithConfiguration", "WKViewCreateWithFixedLayout",
        "WKPageGroupCreateWithIdentifier", "WKViewCreateDeferred", "WKPageConfigurationSetContext",
        "WKPageConfigurationSetPageGroup", "WKPageConfigurationSetPreferences",
        "WKContextGetSharedProcessPool", "WKPreferencesCreate", "WKViewSetViewClient",
        "sceWebKitCreate", "sceWebBrowserCreate", "WKViewCreateWebView", "WKWebViewCreate",
        "WKViewPaintToCurrentGLContext", "WKViewDidMoveToWindow", "WKViewCreateOffscreen", NULL };
    for (int i=0; alts[i]; i++){ void*a=R(alts[i]); L("  %-42s %s %p", alts[i], a?"EXISTS":"--", a); }

    /* the real fix for the ctx,cfg path: WKPageConfiguration must be wired to the context+pagegroup BEFORE WKViewCreate.
     * Try: set context + pageGroup on the config, THEN WKViewCreate(cfg). This is the documented WebKit2 sequence. */
    void *WKPageConfigurationSetContext = R("WKPageConfigurationSetContext");
    void *WKPageConfigurationSetPageGroup = R("WKPageConfigurationSetPageGroup");
    if (cfg && ctx && WKPageConfigurationSetContext) {
        typedef void(*f)(void*,void*);
        TRY("WKPageConfigurationSetContext(cfg,ctx)", ((f)WKPageConfigurationSetContext)(cfg,ctx));
    }
    if (cfg && grp && WKPageConfigurationSetPageGroup) {
        typedef void(*f)(void*,void*);
        TRY("WKPageConfigurationSetPageGroup(cfg,grp)", ((f)WKPageConfigurationSetPageGroup)(cfg,grp));
    }

    L("\n=== PROBING WKViewCreate SIGNATURES (each under crash protection) ===");
    void *view = NULL;
    /* candidate A: void* WKViewCreate(void *cfg) */
    if (WKViewCreate && cfg) { typedef void*(*f)(void*); void *r=NULL;
        TRY("A: void* WKViewCreate(cfg)", r=((f)WKViewCreate)(cfg));
        if (!g_crashed && r) { view=r; L("    >>> A WORKS, view=%p", r); } }
    /* candidate B: void* WKViewCreate(ctx, cfg) */
    if (!view && WKViewCreate && ctx && cfg) { typedef void*(*f)(void*,void*); void *r=NULL;
        TRY("B: void* WKViewCreate(ctx,cfg)", r=((f)WKViewCreate)(ctx,cfg));
        if (!g_crashed && r) { view=r; L("    >>> B WORKS, view=%p", r); } }
    /* candidate C: void* WKViewCreate(ctx, pageGroup) */
    if (!view && WKViewCreate && ctx && grp) { typedef void*(*f)(void*,void*); void *r=NULL;
        TRY("C: void* WKViewCreate(ctx,pageGroup)", r=((f)WKViewCreate)(ctx,grp));
        if (!g_crashed && r) { view=r; L("    >>> C WORKS, view=%p", r); } }
    /* candidate D: struct24 WKViewCreate(cfg) - struct return by value */
    if (!view && WKViewCreate && cfg) { typedef struct Ret24(*f)(void*); struct Ret24 r={0,0,0};
        TRY("D: struct24 WKViewCreate(cfg)", r=((f)WKViewCreate)(cfg));
        if (!g_crashed && r.a) { view=r.a; L("    >>> D WORKS, {%p,%p,%p}", r.a,r.b,r.c); } }
    /* candidate E: struct24 WKViewCreate(ctx, cfg) */
    if (!view && WKViewCreate && ctx && cfg) { typedef struct Ret24(*f)(void*,void*); struct Ret24 r={0,0,0};
        TRY("E: struct24 WKViewCreate(ctx,cfg)", r=((f)WKViewCreate)(ctx,cfg));
        if (!g_crashed && r.a) { view=r.a; L("    >>> E WORKS, {%p,%p,%p}", r.a,r.b,r.c); } }
    /* candidate F: void* WKViewCreate(void *rectPtr, ctx, grp) - WPE style */
    if (!view && WKViewCreate && ctx && grp) { double rect[4]={0,0,1920,1080}; typedef void*(*f)(void*,void*,void*); void*r=NULL;
        TRY("F: void* WKViewCreate(&rect,ctx,grp)", r=((f)WKViewCreate)(rect,ctx,grp));
        if (!g_crashed && r) { view=r; L("    >>> F WORKS, view=%p", r); } }

    if (!view) { L("\nNo WKViewCreate signature worked. view stays null - logging what we have and stopping safely."); }
    else {
        L("\n=== WKView = %p : the view is ALIVE. Now get page, set size, LOAD a page, and try to PAINT. ===", view);
        void *page=NULL;
        if (WKViewGetPage){ typedef void*(*f)(void*); void*r=NULL; TRY("WKViewGetPage(view)", r=((f)WKViewGetPage)(view)); if(!g_crashed) page=r; L("    page=%p", page); }
        if (WKViewSetSize){ struct WKSize sz={1920,1080}; typedef void(*f)(void*,struct WKSize); TRY("WKViewSetSize(view,{1920,1080})", ((f)WKViewSetSize)(view,sz)); }

        /* v3 log: WKPageLoadHTMLString crashed. WebKit is multi-process (UI process + WebContent process); loading a
         * page spins up IPC to a WebContent process that this bare ELF never started -> crash. Before loading, probe the
         * knobs that control process model / preferences, and try the LIGHTEST possible load (about:blank via URL).
         * If even about:blank crashes, we have confirmed: a WebContent process must be running first. */
        L("\n=== pre-load: enumerate process-model / preference knobs (resolve only) ===");
        static const char *const knobs[] = {
            "WKContextSetUsesSingleWebProcess", "WKPreferencesSetWebSecurityEnabled",
            "WKContextConfigurationSetUsesSingleWebProcess", "WKPageConfigurationSetPreferences",
            "WKPreferencesSetAcceleratedCompositingEnabled", "WKPreferencesSetWebGLEnabled",
            "WKContextStartMemorySampler", "WKViewInitialize", "WKViewWillEnterFullScreen",
            "WKPageSetPageLoaderClient", "WKPageSetPageNavigationClient", "sceSystemServiceLoadExec",
            "WKContextCreateWithConfiguration", "WKContextConfigurationCreate", NULL };
        for (int i=0; knobs[i]; i++){ void*a=R(knobs[i]); L("  %-48s %s %p", knobs[i], a?"EXISTS":"--", a); }

        void *WKPageLoadURL = R("WKPageLoadURL");
        void *WKURLCreateWithUTF8CString = R("WKURLCreateWithUTF8CString");
        if (page && WKPageLoadURL && WKURLCreateWithUTF8CString) {
            typedef void*(*fs)(const char*);
            void *url = ((fs)WKURLCreateWithUTF8CString)("about:blank");
            typedef void(*fl)(void*,void*);
            TRY("WKPageLoadURL(page, about:blank) [lightest load]", ((fl)WKPageLoadURL)(page, url));
        }

        /* give the run loop a few turns so layout/paint can happen */
        void *WKRunLoopRunOnce = R("WKRunLoopRunOnce");
        if (!WKRunLoopRunOnce) WKRunLoopRunOnce = R("WKRunLoopRun");
        L("    WKRunLoopRunOnce/Run = %p", WKRunLoopRunOnce);

        /* THE KEY: WKViewPaintToCurrentGLContext exists! It should draw the page into the current GL context.
         * We have no GL context in this bare ELF, so calling it may fail gracefully - but resolving + a guarded call
         * tells us the signature and whether it needs a bound context. */
        void *WKViewPaintToGL = R("WKViewPaintToCurrentGLContext");
        L("    WKViewPaintToCurrentGLContext = %p  (THIS is how WebKit draws into PS Play's GL scene)", WKViewPaintToGL);
        if (WKViewPaintToGL) {
            /* likely signature: void WKViewPaintToCurrentGLContext(WKViewRef) */
            typedef void(*f)(void*);
            TRY("WKViewPaintToCurrentGLContext(view) [no GL ctx bound - expected to fail gracefully]", ((f)WKViewPaintToGL)(view));
        }
    }

    L("\n==== DONE ==== send wkprobe.log back. The 'WORKS' line (if any) is the real WKViewCreate signature.");
    if (g_log) fclose(g_log);
    return 0;
}
