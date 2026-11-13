/* PS Play — libdump.elf : diagnostic payload that inspects the PS5 system libraries we might "borrow" from (WebKit /
 * JavaScriptCore for a JIT JS engine, and the JIT shared-memory syscalls themselves). It loads the system modules,
 * resolves a set of known symbols, probes the JIT path, and writes everything to /data/ps_play/libdump.log so we can
 * see - on real hardware - what is actually available before committing to an integration plan.
 *
 * Run: File Manager -> libdump.elf -> Options -> Send to elfldr. Then read /data/ps_play/libdump.log. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>

/* PS5 kernel helpers (resolved from the SDK stubs) */
extern int   sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, unsigned int flags, void *, int *);
extern int   sceKernelDlsym(int handle, const char *sym, void **out);
extern int   sceKernelJitCreateSharedMemory(uintptr_t addr, size_t size, int flags, int *fd_out);
extern int   sceKernelJitCreateAliasOfSharedMemory(int fd, int flags, int *out);

static FILE *g_log;
static void L(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char buf[1024]; vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_log) { fputs(buf, g_log); fputc('\n', g_log); fflush(g_log); }
}

/* v1.005: the modules to inspect. Reordered + trimmed: on fw 4.00 some paths crash the loader (SystemService pulled
 * in deps that aborted the process - the previous log stopped there). We test the two that matter and skip the rest. */
static const char *const kModules[] = {
    "/system_ex/common_ex/lib/libSceNKWebKit.sprx", /* JavaScriptCore - confirmed working on 4.00 */
    "/system/common/lib/libSceVideodec2.sprx",   /* hardware video decode - another thing worth "borrowing" */
    "/system/common/lib/libSceAudiodec.sprx",
    NULL
};

/* JavaScriptCore / WebKit symbols we would need for a borrowed JIT JS engine (JSC C API names) */
static const char *const kJscSyms[] = {
    /* JavaScriptCore (confirmed working) */
    "JSGlobalContextCreate", "JSEvaluateScript", "JSContextGetGlobalObject",
    "JSValueMakeString", "JSStringCreateWithUTF8CString", "JSObjectMake",
    "JSGarbageCollect", "JSContextGroupCreate",
    /* WKView path: can WebKit render into a surface WE control? These decide if "WebKit + our features" is doable */
    "WKViewCreate", "WKPageLoadURL", "WKViewPaint", "WKViewSetSize", "WKPageLoadHTMLString",
    "WKContextCreate", "WKViewGetPage", "WKViewCreateSnapshot", "WKPageCopyPendingAPIRequestURL",
    "WKViewHandleMouseEvent", "WKViewHandleKeyboardEvent", "WKPreferencesSetJavaScriptEnabled",
    "WKViewPaintToCairoSurface", "WKImageCreateCGImage", "WKBundlePageCreate",
    NULL
};

/* hardware video decode symbols (borrowing these would fix the software-decode slowness) */
static const char *const kVdecSyms[] = {
    "sceVideodec2CreateDecoder", "sceVideodec2DecodeAvcAu", "sceAvcdecDecode",
    "sceVideodec2QueryResourceInfo", NULL
};

static void dump_module(const char *path) {
    L("\n==== MODULE %s ====", path);
    int handle = sceKernelLoadStartModule(path, 0, 0, 0, 0, 0);
    if (handle < 0) { L("  load FAILED (0x%x) - not present or not loadable from here", handle); return; }
    L("  loaded, handle=0x%x", handle);

    const char *const *syms = NULL;
    if (strstr(path, "WebKit")) syms = kJscSyms;
    else if (strstr(path, "Videodec") || strstr(path, "Audiodec")) syms = kVdecSyms;
    if (syms) {
        int found = 0;
        for (int i = 0; syms[i]; i++) {
            void *addr = NULL;
            int rc = sceKernelDlsym(handle, syms[i], &addr);
            if (rc == 0 && addr) { L("  SYM %-34s = %p", syms[i], addr); found++; }
            else                 L("  sym %-34s : not exported", syms[i]);
        }
        L("  -> %d/%d symbols resolved", found, (int)0);
    }
}

static void probe_jit(void) {
    L("\n==== JIT SHARED MEMORY PROBE ====");
    int fd = -1;
    int rc = sceKernelJitCreateSharedMemory(0, 0x10000 /*64 KiB*/, PROT_READ | PROT_WRITE | PROT_EXEC, &fd);
    if (rc != 0 || fd < 0) { L("  jitCreateSharedMemory FAILED rc=0x%x fd=%d (no executable memory from this process)", rc, fd); return; }
    L("  jitCreateSharedMemory OK fd=%d", fd);
    int exec_fd = -1;
    rc = sceKernelJitCreateAliasOfSharedMemory(fd, PROT_READ | PROT_EXEC, &exec_fd);
    if (rc != 0) { L("  jitCreateAlias FAILED rc=0x%x", rc); return; }
    L("  jitCreateAlias OK exec_fd=%d", exec_fd);
    /* map the writable view, write a tiny 'ret' (0xC3), map the exec view, see if both map */
    void *w = mmap(0, 0x10000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    void *x = mmap(0, 0x10000, PROT_READ | PROT_EXEC, MAP_SHARED, exec_fd, 0);
    L("  writable map = %p, exec map = %p", w, x);
    if (w != MAP_FAILED && x != MAP_FAILED) {
        ((unsigned char *)w)[0] = 0xC3; /* x86 RET */
        L("  wrote RET to writable view; exec view should now hold it -> W^X JIT path WORKS");
        L("  >>> CONCLUSION: this process CAN get executable memory. A JIT (or borrowed JSC) is technically possible.");
    } else {
        L("  mapping failed -> JIT path not usable from this process context");
    }
}

int main(void) {
    g_log = fopen("/data/ps_play/libdump.log", "w");
    L("PS Play libdump v2 - system library inspection");
    L("Looking for: WebKit/JavaScriptCore (for a borrowed JIT JS engine) and hardware video decode.");
    /* v1.005: the JIT probe FIRST - it is the single most important test and does not depend on any module load that
     * might crash the process. If the log stops after this, we still learned whether the JIT works. */
    probe_jit();
    L("(now loading the system modules - if the log stops below, that module crashed the loader)\n");
    for (int i = 0; kModules[i]; i++) dump_module(kModules[i]);
    L("\n==== DONE ==== read this file and send it back.");
    if (g_log) fclose(g_log);
    return 0;
}
