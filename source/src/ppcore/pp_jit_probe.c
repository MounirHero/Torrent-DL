/* b51: JIT probe - what this console lets PS Play do with executable memory (the first step of bringing a JIT to the
 * PS5). Run once in the background; everything goes to the log (tag "jit") and to /data/ps_play/jit_probe.txt.
 *   1. anonymous RWX memory (mmap PROT_READ|WRITE|EXEC)
 *   2. RW memory made RX with mprotect
 *   3. Sony's JIT shared memory: sceKernelJitCreateSharedMemory + an alias, mapped twice (RX view + RW view)
 * Each mapping that succeeds gets a tiny function written into it ("mov eax, 42; ret") and called: 42 = it runs.
 * A fault while calling is caught (SIGSEGV / SIGBUS / SIGILL -> siglongjmp) - and a marker file is written before the
 * calls, so if the app ever went down during the probe the next start skips it and says so. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <stdint.h>
#include <errno.h>

extern void pp_log_write(const char *page, const char *fn, const char *fmt, ...);
int sceKernelJitCreateSharedMemory(const char *name, size_t len, int max_prot, int *fd) __attribute__((weak));
int sceKernelJitCreateAliasOfSharedMemory(int fd, int max_prot, int *fd_alias) __attribute__((weak));
int sceKernelJitMapSharedMemory(int fd, int prot, void **start) __attribute__((weak));

#define JIT_MARK "/data/ps_play/logs/jit_probe.running"   /* b63: in logs/ */
#define JIT_OUT "/data/ps_play/logs/jit_probe.txt"
static sigjmp_buf g_jb;
static volatile int g_in_call = 0;
static void on_fault(int sig) { if (g_in_call) siglongjmp(g_jb, sig); _exit(128 + sig); }
static const unsigned char k_code[] = {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3};   /* mov eax, 42 ; ret */
static FILE *g_out;
static void say(const char *fmt, const char *a, long b) {
    char line[256]; snprintf(line, sizeof line, fmt, a, b);
    pp_log_write("jit", "probe", "%s", line);
    if (g_out) { fprintf(g_out, "%s\n", line); fflush(g_out); }
}
/* call code at exec; -1 = it faulted */
static int try_call(void *exec) {
    struct sigaction sa, o1, o2, o3;
    memset(&sa, 0, sizeof sa); sa.sa_handler = on_fault; sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &o1); sigaction(SIGBUS, &sa, &o2); sigaction(SIGILL, &sa, &o3);
    int r;
    const int sig = sigsetjmp(g_jb, 1);
    if (sig == 0) { g_in_call = 1; r = ((int (*)(void))exec)(); g_in_call = 0; }
    else { g_in_call = 0; r = -1000 - sig; }
    sigaction(SIGSEGV, &o1, NULL); sigaction(SIGBUS, &o2, NULL); sigaction(SIGILL, &o3, NULL);
    return r;
}
void pp_jit_probe(void) {
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);   /* b63 */
    if (access(JIT_MARK, F_OK) == 0) {   /* the last probe never finished: the app went down during a call */
        pp_log_write("jit", "probe", "skipped: the previous probe did not finish (it took the app down) - see %s", JIT_OUT);
        return;
    }
    if (access(JIT_OUT, F_OK) == 0) { pp_log_write("jit", "probe", "already done - results in %s", JIT_OUT); return; }
    int mk = open(JIT_MARK, O_CREAT | O_WRONLY, 0666); if (mk >= 0) close(mk);
    g_out = fopen(JIT_OUT ".part", "w");
    const size_t len = 0x4000;
    /* 1. RWX anonymous */
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED) say("1 RWX anonymous: mmap refused%s (errno %ld)", "", (long)errno);
    else { memcpy(p, k_code, sizeof k_code); const int r = try_call(p); say("1 RWX anonymous: mapped, call -> %s%ld", r == 42 ? "RUNS, " : "", (long)r); munmap(p, len); }
    /* 2. RW then mprotect RX */
    p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED) say("2 RW->RX: mmap RW refused%s (errno %ld)", "", (long)errno);
    else {
        memcpy(p, k_code, sizeof k_code);
        if (mprotect(p, len, PROT_READ | PROT_EXEC) != 0) say("2 RW->RX: mprotect refused%s (errno %ld)", "", (long)errno);
        else { const int r = try_call(p); say("2 RW->RX: mprotect ok, call -> %s%ld", r == 42 ? "RUNS, " : "", (long)r); }
        munmap(p, len);
    }
    /* 3. Sony's JIT shared memory, two views */
    if (!sceKernelJitCreateSharedMemory) say("3 JIT shared memory: %sthe function is not in this libkernel (%ld)", "", 0);
    else {
        int fd = -1, fd2 = -1;
        int r = sceKernelJitCreateSharedMemory(NULL, len, PROT_READ | PROT_WRITE | PROT_EXEC, &fd);
        say("3 sceKernelJitCreateSharedMemory: %sret 0x%lx", r == 0 ? "ok, " : "", (long)(unsigned)r);
        if (r == 0 && sceKernelJitCreateAliasOfSharedMemory) {
            r = sceKernelJitCreateAliasOfSharedMemory(fd, PROT_READ | PROT_WRITE, &fd2);
            say("3 sceKernelJitCreateAliasOfSharedMemory: %sret 0x%lx", r == 0 ? "ok, " : "", (long)(unsigned)r);
            void *rx = MAP_FAILED, *rw = MAP_FAILED;
            if (r == 0) {
                rx = mmap(NULL, len, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
                rw = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd2, 0);
                if (rx == MAP_FAILED && sceKernelJitMapSharedMemory) { void *s = NULL; if (sceKernelJitMapSharedMemory(fd, PROT_READ | PROT_EXEC, &s) == 0) rx = s; }
                if (rw == MAP_FAILED && sceKernelJitMapSharedMemory) { void *s = NULL; if (sceKernelJitMapSharedMemory(fd2, PROT_READ | PROT_WRITE, &s) == 0) rw = s; }
                say("3 views: RX %s, RW %s", rx != MAP_FAILED ? "mapped" : "refused", (long)0);
                say("3 views: RW %s%ld", rw != MAP_FAILED ? "mapped " : "refused ", (long)errno);
            }
            if (rx != MAP_FAILED && rw != MAP_FAILED) {
                memcpy(rw, k_code, sizeof k_code);
                const int c = try_call(rx);
                say("3 JIT (write in RW, run in RX): call -> %s%ld", c == 42 ? "RUNS, " : "", (long)c);
            }
            if (rx != MAP_FAILED) munmap(rx, len);
            if (rw != MAP_FAILED) munmap(rw, len);
            if (fd2 >= 0) close(fd2);
        }
        if (fd >= 0) close(fd);
    }
    if (g_out) { fclose(g_out); g_out = NULL; rename(JIT_OUT ".part", JIT_OUT); }
    unlink(JIT_MARK);
    pp_log_write("jit", "probe", "done - results in %s (delete it to probe again)", JIT_OUT);
}
