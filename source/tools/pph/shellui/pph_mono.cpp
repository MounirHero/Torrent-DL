/* PPH Phase 2 — Mono runtime integration inside SceShellUI
 * GPL-3.0-or-later (derived from OnionHEN by LightningMods)
 *
 * Runs inside SceShellUI after injection.  Uses sceKernelDlsym to find the Mono
 * runtime functions, then hooks GamePad.GetData and Application.Update (OnRender)
 * to intercept controller input and draw the PS Play panel.
 *
 * The hook mechanism mirrors OnionHEN's prx.cpp:
 *   1. resolve_mono_symbols() — dlsym on libmonosgen-2.0.sprx
 *   2. get_method_addr()     — mono_class_from_name + mono_class_get_method_from_name
 *                               + mono_compile_method
 *   3. install_detour()      — mprotect + 12-byte JMP-RAX trampoline
 */
#include "pph_types.h"
#include <cstdint>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/mman.h>
#include <unistd.h>
#include <ps5/klog.h>
#include <ps5/kernel.h> // v10.01g: kernel_mprotect (userland mprotect fails on SceShellUI)

extern "C" void pph_flog(const char *tag, const char *fmt, ...); /* pph_shellui.cpp, v10.01 */
#define MLOG(fmt,...) pph_flog("pph-mono", fmt, ##__VA_ARGS__)

/* ------------------------------------------------------------------
 * Mono opaque types (same shape as OnionHEN's hooked_funcs.hpp)
 * ------------------------------------------------------------------ */
typedef void* MonoImage;
typedef void* MonoClass;
typedef void* MonoMethod;
typedef void* MonoObject;
typedef void* MonoDomain;
typedef void* MonoAssembly;

/* ------------------------------------------------------------------
 * Mono function pointers (filled by resolve_mono_symbols)
 * ------------------------------------------------------------------ */
static MonoDomain *(*mono_get_root_domain)()                                     = nullptr;
static MonoDomain *(*mono_domain_get)()                                          = nullptr;
static void *(*mono_string_new)(void *domain, const char *str)                   = nullptr;
static char *(*mono_string_to_utf8)(void *str)                                   = nullptr;
static MonoAssembly *(*mono_domain_assembly_open)(MonoDomain *, const char *)    = nullptr;
static MonoImage *(*mono_assembly_get_image)(MonoAssembly *)                     = nullptr;
static MonoClass *(*mono_class_from_name)(MonoImage *, const char *, const char *) = nullptr;
static MonoMethod *(*mono_class_get_method_from_name)(MonoClass *, const char *, int) = nullptr;
static void *(*mono_compile_method)(MonoMethod *)                                = nullptr;
static MonoObject *(*mono_thread_attach)(MonoDomain *)                           = nullptr;
static void (*mono_thread_detach)(MonoObject *)                                  = nullptr;

/* ------------------------------------------------------------------
 * Module handle lookup using SYS_dynlib_get_list (syscall 0x21b)
 * then SYS_dynlib_get_info_ex (0x260) to find a .sprx by name
 * ------------------------------------------------------------------ */
extern "C" {
    int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, void *opt, int *res);
    int sceKernelDlsym(int handle, const char *name, void **addr);
}

static int load_module(const char *path)
{
    int res = 0;
    const int h = sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, &res);
    if (h < 0) MLOG("LoadStartModule %s -> %d", path, h);
    return h;
}
static void *dlsym(int mod, const char *sym)
{
    void *p = nullptr;
    if (mod >= 0) sceKernelDlsym(mod, sym, &p);
    return p;
}
#define MSYM(h,fn) do { fn = (decltype(fn))dlsym(h, #fn); if (!fn) MLOG("missing: " #fn); } while(0)

/* ------------------------------------------------------------------
 * Resolve all needed Mono symbols from libmonosgen (already loaded in SceShellUI)
 * ------------------------------------------------------------------ */
static bool resolve_mono_symbols()
{
    static const char *const kMonoPaths[] = {
        "/system/priv/lib/libmonosgen-2.0.sprx",
        "/system/common/lib/libmonosgen-2.0.sprx",
        nullptr
    };
    int hmono = -1;
    for (int i = 0; kMonoPaths[i] && hmono < 0; ++i)
        hmono = load_module(kMonoPaths[i]);
    if (hmono < 0) { MLOG("libmonosgen not found"); return false; }
    MSYM(hmono, mono_get_root_domain);
    MSYM(hmono, mono_domain_get);
    MSYM(hmono, mono_domain_assembly_open);
    MSYM(hmono, mono_assembly_get_image);
    MSYM(hmono, mono_class_from_name);
    MSYM(hmono, mono_class_get_method_from_name);
    MSYM(hmono, mono_compile_method);
    MSYM(hmono, mono_thread_attach);
    MSYM(hmono, mono_thread_detach);
    MSYM(hmono, mono_string_new);
    MSYM(hmono, mono_string_to_utf8);
    const bool ok = mono_get_root_domain && mono_string_new && mono_string_to_utf8 &&
                    mono_domain_assembly_open &&
                    mono_assembly_get_image && mono_class_from_name &&
                    mono_class_get_method_from_name && mono_compile_method;
    MLOG("Mono symbols resolved: %s", ok ? "OK" : "INCOMPLETE");
    return ok;
}

/* ------------------------------------------------------------------
 * Get the JIT-compiled native address of a Mono method
 * ------------------------------------------------------------------ */
static void *get_method_addr(const char *asm_path, const char *ns,
                              const char *klass, const char *method, int argc)
{
    if (!mono_get_root_domain) return nullptr;
    MonoDomain *domain = mono_domain_get ? mono_domain_get() : mono_get_root_domain();
    if (!domain) { MLOG("no domain"); return nullptr; }
    MonoObject *thr = nullptr;
    if (mono_thread_attach) thr = mono_thread_attach(domain);
    MonoAssembly *asm_ = mono_domain_assembly_open(domain, asm_path);
    if (!asm_) { MLOG("asm open failed: %s", asm_path); if (thr && mono_thread_detach) mono_thread_detach(thr); return nullptr; }
    MonoImage *img = mono_assembly_get_image(asm_);
    if (!img) { MLOG("get_image failed"); if (thr && mono_thread_detach) mono_thread_detach(thr); return nullptr; }
    MonoClass *cls = mono_class_from_name(img, ns, klass);
    if (!cls) { MLOG("class not found: %s.%s", ns, klass); if (thr && mono_thread_detach) mono_thread_detach(thr); return nullptr; }
    MonoMethod *meth = mono_class_get_method_from_name(cls, method, argc);
    if (!meth) { MLOG("method not found: %s::%s", klass, method); if (thr && mono_thread_detach) mono_thread_detach(thr); return nullptr; }
    void *addr = mono_compile_method(meth);
    if (thr && mono_thread_detach) mono_thread_detach(thr);
    MLOG("compiled %s.%s::%s(%d) -> %p", ns, klass, method, argc, addr);
    return addr;
}

/* ------------------------------------------------------------------
 * Install an x86-64 trampoline detour (MOV RAX,imm64 / JMP RAX)
 * ------------------------------------------------------------------ */
struct DetourSlot { uint8_t saved[12]; void *target; bool active; };
static DetourSlot g_detours[8];
static int g_n_detours = 0;

/* v10.01g: make [addr, addr+len) RWX. On SceShellUI plain mprotect() fails (the pages are not userland-
 * writable), so the detour wrote onto a read-only page and crashed the process - which is exactly the
 * restart loop (PPH injects, shellui faults on first use, the system restarts it). HYPERHEN's fix: try
 * userland mprotect first, then fall back to kernel_mprotect via kstuff, which always works. */
static bool pph_make_rwx(void *addr, size_t len)
{
    const uintptr_t start = (uintptr_t)addr & ~0xFFFULL;
    const size_t span = (((uintptr_t)addr + len - 1) & ~0xFFFULL) + 0x1000 - start;
    if (mprotect((void *)start, span, PROT_READ | PROT_WRITE | PROT_EXEC) == 0)
        return true;
    return kernel_mprotect(getpid(), (intptr_t)start, span, PROT_READ | PROT_WRITE | PROT_EXEC) == 0;
}

/* A process-lifetime RWX arena for trampolines (malloc memory is not reliably executable). */
static uint8_t *pph_tramp_arena()
{
    static uint8_t *arena = nullptr;
    static size_t used = 0;
    if (!arena)
    {
        arena = (uint8_t *)mmap(nullptr, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC,
                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (arena == MAP_FAILED) { arena = nullptr; return nullptr; }
        if (!pph_make_rwx(arena, 0x10000)) { /* best effort */ }
        used = 0;
    }
    if (used + 32 > 0x10000) return nullptr;
    uint8_t *slot = arena + used;
    used += 32;
    return slot;
}

static bool install_detour(void *target, void *hook, void **orig_out)
{
    if (!target || !hook) return false;
    if (!pph_make_rwx(target, 12))
    {
        MLOG("detour: could not make %p writable - SKIPPED (would crash SceShellUI)", target);
        return false; /* v10.01g: never write to a read-only page */
    }
    /* trampoline: the original 12 bytes, then an absolute JMP back to target+12 */
    uint8_t *tramp = pph_tramp_arena();
    if (!tramp) return false;
    memcpy(tramp, target, 12);
    const uintptr_t cont = (uintptr_t)target + 12;
    tramp[12] = 0x48; tramp[13] = 0xB8;
    memcpy(tramp + 14, &cont, 8);
    tramp[22] = 0xFF; tramp[23] = 0xE0;
    if (orig_out) *orig_out = tramp;
    if (g_n_detours < 8) {
        memcpy(g_detours[g_n_detours].saved, target, 12);
        g_detours[g_n_detours].target = target;
        g_detours[g_n_detours].active = true;
        ++g_n_detours;
    }
    /* write the hook (MOV RAX,imm64 / JMP RAX). The page is now RWX. */
    uint8_t patch[12] = {0x48,0xB8,0,0,0,0,0,0,0,0,0xFF,0xE0};
    memcpy(patch + 2, &hook, 8);
    memcpy(target, patch, 12);
    MLOG("detour %p -> %p (tramp %p)", target, hook, tramp);
    return true;
}

/* ------------------------------------------------------------------
 * The two hooks
 * (implementations are in pph_shellui.cpp, declared extern here)
 * ------------------------------------------------------------------ */
extern "C" int pph_ioctl_hook(int, unsigned long, void *); /* pph_toolbox.cpp, v10.01 */
extern GamePadData GetData_hook(int);
extern void OnRender_hook(void *);
GamePadData (*GetData)(int) = nullptr;
void (*OnRender_orig)(void *) = nullptr;

/* ------------------------------------------------------------------
 * Phase 2 bootstrap: called from pph_shellui_entry after a short delay
 * ------------------------------------------------------------------ */
/* The SceShellUI assembly paths that carry the hooks we need (fw 4.00) */
static const char kAsmCore[]    = "/system/priv/mono/assemblies/Sce.PlayStation.Core.dll";
static const char kAsmAppSys[]  = "/system/priv/mono/assemblies/Sce.Vsh.ShellUI.AppSystem.dll";
static const char kAsmLegacy[]  = "/system/priv/mono/assemblies/Sce.Vsh.ShellUI.dll";
static const char kAsmRN[]      = "/system/priv/mono/assemblies/ReactNative.Modules.ShellUI.dll";

/* alternative paths for slightly different firmware layouts */
static const char kAsmCore2[]   = "/system/priv/libmonosgen/assemblies/Sce.PlayStation.Core.dll";
static const char kAsmAppSys2[] = "/system/priv/libmonosgen/assemblies/Sce.Vsh.ShellUI.AppSystem.dll";

static void *try_method(const char *ns, const char *klass, const char *method, int argc)
{
    void *addr = nullptr;
    const char *const core_paths[] = {kAsmCore, kAsmCore2, nullptr};
    for (int i = 0; core_paths[i]; ++i) { addr = get_method_addr(core_paths[i], ns, klass, method, argc); if (addr) return addr; }
    const char *const other_paths[] = {kAsmAppSys, kAsmAppSys2, kAsmLegacy, kAsmRN, nullptr};
    for (int i = 0; other_paths[i]; ++i) { addr = get_method_addr(other_paths[i], ns, klass, method, argc); if (addr) return addr; }
    return nullptr;
}

extern "C" bool pph_phase2_install(void)
{
    MLOG("Phase 2: resolving Mono hooks for SceShellUI");
    if (!resolve_mono_symbols()) return false;

    /* v10.01g: attach THIS thread to the Mono root domain before any Mono call. The inject worker is a native
     * thread SceShellUI's runtime doesn't know about; calling mono_class_from_name / method lookups from an
     * unattached thread corrupts Mono's per-thread state and faults SceShellUI (the restart loop). HYPERHEN
     * does mono_thread_attach(Root_Domain) first for exactly this reason. */
    MonoDomain *root = mono_get_root_domain ? mono_get_root_domain() : nullptr;
    if (!root) { MLOG("Phase 2: no Mono root domain - aborting (won't risk SceShellUI)"); return false; }
    if (mono_thread_attach) mono_thread_attach(root);
    else { MLOG("Phase 2: mono_thread_attach missing - aborting"); return false; }

    /* Hook 1: GamePad.GetData — controller input, touchpad detection */
    void *get_data_addr = try_method("Sce.PlayStation.Core.Input", "GamePad", "GetData", 1);
    if (get_data_addr)
        install_detour(get_data_addr, reinterpret_cast<void *>(GetData_hook), reinterpret_cast<void **>(&GetData));
    else MLOG("GamePad.GetData not found — touchpad/L3+R3 will not work");

    /* Hook 2: Application.Update — the per-frame render callback */
    void *on_render_addr = try_method("Sce.Vsh.ShellUI.AppSystem", "Application", "Update", 0);
    if (!on_render_addr)
        on_render_addr = try_method("Sce.Vsh.ShellUI", "Application", "Update", 0);
    if (on_render_addr)
        install_detour(on_render_addr, reinterpret_cast<void *>(OnRender_hook), reinterpret_cast<void **>(&OnRender_orig));
    else MLOG("Application.Update not found — overlay will not draw");

    /* ── Hook 3: GetManifestResourceStream (Settings Toolbox page) ── */
    static const char *const kMscorlib[] = {
        "/system/priv/mono/assemblies/mscorlib.dll",
        "/system/priv/libmonosgen/assemblies/mscorlib.dll", nullptr };
    void *manifest_addr = nullptr;
    for (int i = 0; kMscorlib[i] && !manifest_addr; ++i)
        for (const char *klass : {"Assembly", "RuntimeAssembly"})
            if (!manifest_addr) manifest_addr = get_method_addr(kMscorlib[i], "System.Reflection", klass, "GetManifestResourceStream", 1);
    extern uint64_t pph_manifest_hook(uint64_t, void *);
    extern uint64_t (*g_manifest_orig)(uint64_t, void *);
    if (manifest_addr) install_detour(manifest_addr, reinterpret_cast<void *>(pph_manifest_hook), reinterpret_cast<void **>(&g_manifest_orig));
    else MLOG("GetManifestResourceStream not found - no Settings page");

    /* ── Hook 4: CxmlUri (Settings gear icon → PS Play logo) ── */
    void *cxmluri_addr = try_method("Sce.Vsh.ShellUI.Settings.CoreUI3", "SettingsPlugin", "CxmlUri", 1);
    if (!cxmluri_addr) cxmluri_addr = try_method("Sce.Vsh.ShellUI.Legacy", "SettingsPlugin", "CxmlUri", 1);
    extern MonoObject *pph_cxmluri_hook(void *, void *);
    extern void *(*g_cxmluri_orig)(void *, void *);
    if (cxmluri_addr) install_detour(cxmluri_addr, reinterpret_cast<void *>(pph_cxmluri_hook), reinterpret_cast<void **>(&g_cxmluri_orig));
    else MLOG("CxmlUri not found - Settings icon unchanged");

    /* ── Hook 5: uri_boot_hook_2 (PSPlay?NavUI=1 → open toolbox) ── */
    void *uriboot_addr = try_method("Sce.Vsh.ShellUI.AppSystem", "BootHelper", "Boot", 3);
    extern bool pph_uriboot_hook(void *, int);
    extern bool (*g_uriboot_orig)(void *, int);
    if (uriboot_addr) install_detour(uriboot_addr, reinterpret_cast<void *>(pph_uriboot_hook), reinterpret_cast<void **>(&g_uriboot_orig));
    else MLOG("uri_boot_hook not found - Home button will not open toolbox");

    /* ── Init toolbox Mono helpers ── */
    extern void pph_toolbox_init_mono(void *, void *(*)(void *, const char *), char *(*)(void *)); // toolbox init
    if (mono_get_root_domain && mono_string_new && mono_string_to_utf8)
        pph_toolbox_init_mono(mono_get_root_domain(), mono_string_new, mono_string_to_utf8);

    /* v10.01: the RNPS decrypt path (Home shortcut) - libkernel's ioctl, handle 0x2001 as OnionHEN */
    {
        void *ioctl_addr = dlsym(0x2001, "ioctl");
        void *unused = nullptr;
        const bool ok = ioctl_addr && install_detour(ioctl_addr, reinterpret_cast<void *>(pph_ioctl_hook), &unused);
        MLOG("ioctl hook (Home shortcut): %s (ioctl at %p) - the patch applies the next time the Home bundle loads",
             ok ? "installed" : "NOT installed", ioctl_addr);
    }
    MLOG("Phase 2 complete: %s GetData, %s OnRender, %s Manifest, %s CxmlUri, %s UriBoot",
         GetData ? "OK" : "SKIP", OnRender_orig ? "OK" : "SKIP",
         manifest_addr ? "OK" : "SKIP", cxmluri_addr ? "OK" : "SKIP",
         uriboot_addr ? "OK" : "SKIP");
    return GetData || OnRender_orig || manifest_addr; /* partial success */
}
