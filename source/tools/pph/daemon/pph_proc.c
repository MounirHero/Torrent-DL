/* PPH — process utilities (v10.01r)
 * Primary: sceKernelGetProcessName(pid) iteration — firmware-agnostic, same method as etaHEN.
 * Fallback: allproc kernel walk (requires correct fw offsets, used for proc_enumerate only).
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>

#ifdef __cplusplus
extern "C" {
#endif
int sceKernelGetProcessName(int pid, char *name);
#ifdef __cplusplus
}
#endif

#define PTRACE_AUTHID 0x4800000000000003ULL

uintptr_t set_ucred_to_ptrace(void)
{
    const uint64_t prev = kernel_get_ucred_authid(getpid());
    kernel_set_ucred_authid(getpid(), PTRACE_AUTHID);
    return prev;
}

void restore_authid(uintptr_t prev)
{
    kernel_set_ucred_authid(getpid(), prev);
}

/* Firmware-agnostic: iterate PIDs 1..9999 calling sceKernelGetProcessName.
 * Matches etaHEN's get_shellui_pid() exactly. Works on all firmware. */
pid_t find_proc_by_name_simple(const char *name)
{
    char buf[64];
    for (int pid = 1; pid < 10000; ++pid) {
        buf[0] = 0;
        if (sceKernelGetProcessName(pid, buf) == 0 && buf[0]) {
            if (strncmp(buf, name, 63) == 0)
                return (pid_t)pid;
        }
    }
    return -1;
}

/* Return the name of a single known PID (for the single-instance check) */
int proc_name_of(pid_t want, char out[32])
{
    out[0] = 0;
    if (sceKernelGetProcessName((int)want, out) == 0 && out[0])
        return 0;
    return -1;
}

/* Diagnostic list of visible processes */
int proc_enumerate(char names[32][20], int *pids, int max)
{
    int n = 0;
    char buf[64];
    for (int pid = 1; pid < 10000 && n < max; ++pid) {
        buf[0] = 0;
        if (sceKernelGetProcessName(pid, buf) == 0 && buf[0]) {
            strncpy(names[n], buf, 19);
            names[n][19] = 0;
            pids[n] = pid;
            ++n;
        }
    }
    return n;
}
