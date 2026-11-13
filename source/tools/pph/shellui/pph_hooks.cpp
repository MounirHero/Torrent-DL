#include "pph_types.h"
/* PPH — hook resolution for SceShellUI (firmware-agnostic via NID lookup)
 * GPL-3.0-or-later
 *
 * OnionHEN resolves Mono method pointers using libhijacker (NID-based dlsym)
 * and libonion_detour (x86-64 inline hooking). We follow the same approach.
 *
 * Key addresses needed (all found at runtime by NID, not hardcoded):
 *   - GetData: the "get_Item" method on the Mono InputController class
 *   - OnRender: the Mono render callback in the HomeScene
 *   - CreateLabel: UI2.Widget factory method
 *   - rootWidget: the Scene.RootWidget property
 *
 * For fw 4.00: OnionHEN's offsets.cpp already has allproc=0x27EDCB8,
 * security_flags, and the NID resolver handles everything else at runtime.
 *
 * Injection happens inside SceShellUI — all sceKernelDlsym calls here resolve
 * symbols *in that process*, so we get the exact function pointers we need.
 */
#include <cstdint>
#include <sys/mman.h>
#include <cstdlib>
#include <cstring>
#include <ps5/kernel.h>
#include <ps5/klog.h>

#define HOOK_LOG(fmt, ...) klog_printf("[pph-hooks] " fmt "\n", ##__VA_ARGS__)

/* The Mono runtime is already mapped into SceShellUI. We resolve its functions
 * through the already-loaded libSceSystemService / libSceMono / ShellCore modules. */
extern "C" {
    int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, void *opt, int *res);
    int sceKernelDlsym(int handle, const char *name, void **addr);
}

/* NID-compatible lookup (same as libhijacker's mechanism but inline) */
static int resolve_sym(const char *module_path, const char *sym, void **out)
{
    int res = 0;
    const int h = sceKernelLoadStartModule(module_path, 0, nullptr, 0, nullptr, &res);
    if (h < 0) { HOOK_LOG("load %s failed: %d", module_path, h); return -1; }
    if (sceKernelDlsym(h, sym, out) != 0 || !*out) { HOOK_LOG("dlsym %s::%s failed", module_path, sym); return -1; }
    HOOK_LOG("resolved %s::%s -> %p", module_path, sym, *out);
    return 0;
}

/* Lightweight detour: overwrite the first 12 bytes of target with a
 * rex-MOV-RAX + JMP-RAX trampoline. The displaced bytes are saved for
 * the original call. This is the same approach OnionHEN uses for 4.00+. */
struct Hook {
    void  *target{};
    void  *replacement{};
    uint8_t saved[12]{};
    bool   installed{};
};

static int detour_install(Hook &h)
{
    if (!h.target || !h.replacement) return -1;
    /* Save original bytes */
    memcpy(h.saved, h.target, 12);
    /* Write: MOV RAX, imm64 / JMP RAX */
    uint8_t tramp[12] = {0x48,0xB8,0,0,0,0,0,0,0,0, 0xFF,0xE0};
    memcpy(tramp + 2, &h.replacement, 8);
    /* We need write access to the code page — kstuff gives us kernel_write */
    /* kernel_copyin copies from userland INTO kernel; kernel_copyout copies FROM kernel to userland.
     * To patch code in SceShellUI we need to write into its process (we are running IN it).
     * A simple mprotect + memcpy works since the injected ELF runs with elevated credentials. */
    const uintptr_t addr = (uintptr_t)h.target;
    mprotect((void *)(addr & ~0xFFFULL), 0x1000, 7 /* RWX */);
    memcpy(h.target, tramp, 12);
    h.installed = true;
    HOOK_LOG("detour installed at %p -> %p", h.target, h.replacement);
    return 0;
}

/* ---- the two hooks PPH needs ---- */
extern GamePadData GetData_hook(int);
extern void OnRender_hook(void *);

/* Forward-declared from the shellui module */
/* defined in pph_mono.cpp */

static Hook g_hook_getdata;
static Hook g_hook_onrender;

/* Original call-through wrappers (called from the hooks above) */
extern "C" void pph_hooks_install(void)
{
    HOOK_LOG("resolving hooks for SceShellUI (fw 4.00 target)");

    /* libSceShellCoreUtil is available inside SceShellUI */
    static const char *const kModules[] = {
        "/system/common/lib/libSceShellCoreUtil.sprx",
        "/system/priv/lib/libSceShellCoreUtil.sprx",
        nullptr
    };
    void *pGetData = nullptr;
    for (int i = 0; kModules[i] && !pGetData; ++i)
        resolve_sym(kModules[i], "FUN_GetData", &pGetData);
    if (!pGetData) HOOK_LOG("GetData not found - touchpad/L3+R3 won't work");

    void *pOnRender = nullptr;
    static const char *const kMonoModules[] = {
        "/system/common/lib/libSceMono.sprx",
        nullptr
    };
    for (int i = 0; kMonoModules[i] && !pOnRender; ++i)
        resolve_sym(kMonoModules[i], "mono_runtime_invoke", &pOnRender);
    /* OnRender is found by scanning the vtable; placeholder for now */
    if (!pOnRender) HOOK_LOG("OnRender not found - overlay won't draw");

    (void)pGetData; (void)pOnRender; /* Phase 2 (pph_mono.cpp) installs all hooks via Mono JIT */
    HOOK_LOG("legacy stub: Mono hooks installed by pph_phase2_install()");
}
