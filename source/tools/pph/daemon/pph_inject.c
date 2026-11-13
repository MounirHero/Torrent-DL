/* PPH — ELF injector wrapper (v10.01f)
 * GPL-3.0-or-later
 *
 * The old pph_inject.c was a stub that never loaded the module ("injection failed: -3", log #56).
 * This calls the real OnionHEN/HYPERHEN injector (injector.c/elfldr.c/pt.c/proc.cpp/ucred.cpp, all
 * compiled as C), which allocates RWX in SceShellUI, loads our shellui ELF from the embedded buffer
 * and starts it on a remote thread. This file is compiled as C++ with the rest of the daemon, so the
 * injector's C symbols are declared extern "C", and Inject_Elf keeps C++ linkage to match pph_daemon.c. */
#include <stdlib.h>
#include <ps5/klog.h>
#include <sys/types.h>

struct proc;
extern "C" int inject_elf(struct proc *proc, void *elf);   /* injector.c (C) */
extern "C" struct proc *get_proc_by_pid(pid_t pid);        /* proc.cpp exports C linkage */

int Inject_Elf(pid_t pid, unsigned char *elf, unsigned long elf_sz)
{
    (void)elf_sz;
    if (!elf) return -1;
    struct proc *proc = get_proc_by_pid(pid);
    if (!proc) {
        klog_printf("[pph-inject] get_proc_by_pid(%d) failed\n", (int)pid);
        return -2;
    }
    const int ok = inject_elf(proc, (void *)elf); /* true on success */
    free(proc);
    klog_printf("[pph-inject] inject_elf(pid %d) -> %s\n", (int)pid, ok ? "ok" : "FAILED");
    return ok ? 0 : -3;
}
