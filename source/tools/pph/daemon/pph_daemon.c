/* PS Play HEN (PPH) — daemon (payload sent to elfldr :9021 after kstuff)
 * GPL-3.0-or-later (based on OnionHEN by LightningMods, see COPYING)
 *
 * What this does:
 *   1. Waits for SceShellUI (NPXS40002 / pshome) to be running
 *   2. Injects pph_shellui.elf into it so our overlay runs in the UI process
 *   3. Stays alive in a watchdog loop: if SceShellUI restarts, re-injects
 *
 * After injection our shellui module:
 *   - Draws the PS Play control panel (music, downloads) on a Mono label bar
 *   - Intercepts the touchpad tap on the Home screen to open the panel
 *   - Intercepts L3+R3 held 1 s as a fallback (works during games too)
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <signal.h>
#include <fcntl.h>
#include <pthread.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include "../common/pph_hen_check.h"

#define PPHDIR       "/data/ps_play/pph"
typedef struct { char _pad[45]; char message[3075]; } pph_notif_req_t;
/* sceKernelSendNotificationRequest is in libkernel_sys, C linkage (no mangling in C files) */
#define SHELLUI_PROC "SceShellUI"
#define MAX_WAIT_S   120

/* v10.01: the daemon's log goes to /data/ps_play/logs, which PS Play exports in psplay-logs.tar (log #52 had none) */
#include <stdarg.h>
#include <time.h>
static void pph_log(const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    klog_printf("[pph] %s\n", msg);
    mkdir("/data/ps_play/logs", 0777);
    struct stat st;
    const char *path = "/data/ps_play/logs/pph_daemon.log";
    FILE *f = fopen(path, (stat(path, &st) == 0 && st.st_size > 512 * 1024) ? "w" : "a");
    if (!f) return;
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(f, "%02d:%02d:%02d [pid %d] %s\n", tm.tm_hour, tm.tm_min, tm.tm_sec, (int)getpid(), msg);
    fclose(f);
}
#define PPH_LOG(fmt, ...) pph_log(fmt, ##__VA_ARGS__)

/* v10.01d: a console pop-up, so pph.elf launched on its own reports its result without the log being pulled.
 * The struct is OrbisNotificationRequest (from HYPERHEN/etaHEN): total size 0xC30, text at offset 0x2D. The earlier
 * 0x2d0-byte version was too small and sceKernelSendNotificationRequest read past it - that crash killed the daemon
 * before any notification appeared (log #55: pph.elf showed nothing at all). */
#ifdef __cplusplus
extern "C" int sceKernelSendNotificationRequest(int, void *, size_t, int);
#else
extern int sceKernelSendNotificationRequest(int, void *, size_t, int);
#endif
typedef struct {
    int32_t type, req_id, priority, msg_id, target_id, user_id, unk1, unk2, app_id, error_num, unk3;
    char use_icon_image_uri;  /* 0x2C */
    char message[1024];       /* 0x2D */
    char uri[1024];           /* 0x42D */
    char unkstr[1024];        /* 0x82D */
} OrbisNotificationRequest;   /* 0xC30 */
static void pph_notify(const char *msg)
{
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof req);
    req.type = 0;
    req.user_id = -1;
    req.target_id = -1;
    snprintf(req.message, sizeof req.message, "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

/* v10.01d: catch a crash so pph.elf reports it instead of dying silently (inspired by HYPERHEN's fault handler). */
#include <signal.h>
static void pph_fault(int sig)
{
    char b[96];
    snprintf(b, sizeof b, "PS Play HEN crashed (signal %d) - see pph_daemon.log", sig);
    pph_notify(b);
    pph_log("FATAL: signal %d - daemon aborting", sig);
    _exit(1);
}
static void pph_install_fault_handler(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = pph_fault;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS,  &sa, NULL);
    sigaction(SIGILL,  &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGFPE,  &sa, NULL);
}

/* The shellui ELF is embedded by the linker (assembled alongside this file) */
extern uint8_t pph_shellui_elf_start[];
extern uint8_t pph_shellui_elf_end[];

/* Injector from libNineS — just declare it, the .c is compiled alongside */
int Inject_Elf(pid_t pid, uint8_t *elf, size_t elf_sz);

/* --- find a process by name using sysctl + kernel_read on allproc --- */
/* find_process is in pph_proc.c */
pid_t find_proc_by_name_simple(const char *name);
int proc_name_of(pid_t pid, char out[32]); /* pph_proc.c, v10.01 */

/* v10.01: PS Play sends the daemon at every start (9 times in log #52) and every copy injected SceShellUI again while
 * the older ones kept running (3 payload.elf at once): the hooks were installed twice on the same functions.
 * Another daemon is running when the pid in pph_daemon.pid is alive AND has our own process name. */
static int other_instance_alive(void)
{
    FILE *f = fopen(PPHDIR "/pph_daemon.pid", "rb");
    if (!f) return 0;
    int other = 0;
    const int n = fscanf(f, "%d", &other);
    fclose(f);
    if (n != 1 || other <= 1 || other == (int)getpid()) return 0;
    char theirs[32], mine[32];
    if (proc_name_of((pid_t)other, theirs) != 0) return 0; /* no such process: a stale file */
    if (proc_name_of(getpid(), mine) != 0) return 0;
    return strncmp(theirs, mine, 15) == 0 ? other : 0;
}

/* --- wait for SceShellUI and then inject --- */
static pid_t g_last_shellui = -1;
static int g_give_up = 0; /* v10.01g: stop re-injecting after repeated failures */

static int inject_shellui(void)
{
    PPH_LOG("looking for SceShellUI...");
    pid_t pid = -1;
    for (int i = 0; i < MAX_WAIT_S * 2; ++i)
    {
        pid = find_proc_by_name_simple(SHELLUI_PROC);
        if (pid > 0 && pid != g_last_shellui) break;
        usleep(500000);
    }
    if (pid <= 0)
    {
        PPH_LOG("SceShellUI not found after %d s", MAX_WAIT_S);
        char names[32][20]; int pids[32];
        extern int proc_enumerate(char[32][20], int *, int);
        const int n = proc_enumerate(names, pids, 32);
        if (n < 0) PPH_LOG("proc_enumerate failed: rc=%d (sysctl denied or empty under elfldr?)", n);
        else { PPH_LOG("proc_enumerate: %d processes visible, first ones:", n);
               for (int i = 0; i < n && i < 24; ++i) PPH_LOG("  pid %d  %s", pids[i], names[i]); }
        pph_notify("PS Play HEN: SceShellUI not found (see pph_daemon.log)");
        return -1;
    }
    /* Wait a bit more for its libraries to load (same guard OnionHEN uses) */
    sleep(3);
    PPH_LOG("injecting shellui module into PID %d", (int)pid);
    const size_t elf_sz = (size_t)(pph_shellui_elf_end - pph_shellui_elf_start);
    PPH_LOG("shellui ELF size: %zu bytes", elf_sz);
    const int rc = Inject_Elf(pid, pph_shellui_elf_start, elf_sz);
    g_last_shellui = pid; /* v10.01g: remember it even on failure, so the watchdog does not re-inject every 10 s */
    if (rc != 0)
    {
        static int fail_count = 0;
        ++fail_count;
        PPH_LOG("injection failed: %d (attempt %d)", rc, fail_count);
        pph_notify("PS Play HEN: injection FAILED");
        if (fail_count >= 3)
        {
            PPH_LOG("giving up after %d failed injections - not re-injecting (avoids a SceShellUI restart loop)", fail_count);
            pph_notify("PS Play HEN: stopped after repeated failures (see log)");
            g_give_up = 1;
        }
        return -1;
    }
    PPH_LOG("injection OK");
    pph_notify("PS Play HEN: injected into SceShellUI - toolbox ready");
    return 0;
}

int main(void)
{
    /* v10.01i: a breadcrumb on disk as the VERY first thing, before even the fault handler or a notification,
     * so if the daemon reaches main at all we can tell. Written with raw open/write, no libc state needed. */
    { int fd = open("/data/ps_play/pph_alive.txt", O_WRONLY|O_CREAT|O_TRUNC, 0777);
      if (fd >= 0) { write(fd, "main reached\n", 13); close(fd); } }
    /* v1.005: "PS Play HEN starting" toast removed (was stuck on screen, only diagnostic) */
    pph_install_fault_handler();
    mkdir(PPHDIR, 0777);
    /* v10.01e: elevate BEFORE any kernel read. kernel_copyout (used to walk allproc) needs kstuff, and the HEN-conflict
     * check and SceShellUI lookup both read kernel memory. At uid 1 the old sysctl path was denied (log #55). */
    { uint8_t caps[16]; memset(caps, 0xFF, 16); kernel_set_ucred_caps(getpid(), caps); }
    kernel_set_ucred_uid(getpid(), 0);
    PPH_LOG("elevated: uid now %d euid %d", (int)getuid(), (int)geteuid());
    PPH_LOG("================ PS Play HEN (pph.elf) ================");
    PPH_LOG("built %s %s, pid %d, uid %d euid %d", __DATE__, __TIME__, getpid(), (int)getuid(), (int)geteuid());
    {
        const int other = other_instance_alive();
        if (other) { PPH_LOG("already running as pid %d - this copy exits (no second injection)", other);
                     pph_notify("PS Play HEN was already running - this copy exited"); return 0; }
    }

    /* ---- HEN conflict detection ---- */
    const char *conflict = pph_hen_detect();
    if (conflict)
    {
        PPH_LOG("conflict: %s already active - PPH exiting to avoid kernel panic", conflict);
        { char nb[96]; snprintf(nb, sizeof nb, "PS Play HEN stopped: %s is active", conflict); pph_notify(nb); }
        /* A pop-up would need C++ extern wrapper for sceKernelSendNotificationRequest;
         * the log is sufficient - PS Play shows pph_status_ from the missing pid file. */
        return 0;
    }
    PPH_LOG("HEN conflict check OK - no other HEN detected");
    /* v10.01: the pid only now - a daemon that left for a conflict must not look like a running one */
    {
        FILE *pf = fopen(PPHDIR "/pph_daemon.pid", "wb");
        if (pf) { fprintf(pf, "%d\n", getpid()); fclose(pf); }
    }

    inject_shellui();

    /* Watchdog: re-inject after SceShellUI restarts */
    for (;;)
    {
        sleep(10);
        if (g_give_up) continue; /* v10.01g: injection keeps failing - don't feed the restart loop */
        const pid_t current = find_proc_by_name_simple(SHELLUI_PROC);
        if (current > 0 && current != g_last_shellui)
        {
            PPH_LOG("SceShellUI restarted (pid %d -> %d), re-injecting", (int)g_last_shellui, (int)current);
            sleep(4); /* let it finish loading */
            inject_shellui();
        }
        /* Also keep ppd running if the user asked for music */
        if (access(PPHDIR "/want_ppd", F_OK) == 0 && access("/data/ps_play/ppd/state", F_OK) != 0)
        {
            PPH_LOG("ppd is not running, restarting it");
            unlink(PPHDIR "/want_ppd");
        }
    }
    return 0;
}
