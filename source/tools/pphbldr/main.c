/* pphbldr - PS Play's homebrew launcher payload (b89). Launches a payload-SDK ELF as a real PS5 "big app"
 * (sandbox + display + process spawn rights) by the websrv/hbldr method: start the fake app FAKE00000, catch its
 * process, replace its image with the ELF (ptrace). Reads /data/ps_play/wk/launch.txt: line 1 = ELF path,
 * line 2 (optional) = args. Log: /data/ps_play/logs/pphbldr.txt. Built on hbldr/pt/elfldr from ps5-payload-dev/websrv
 * (GPL-3, John Tornblom) - this launcher is a separate GPL program, started over the local ELF loader socket. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "hbldr.h"
#include <signal.h>
extern const char* hb_step; void hb_mark(const char*); extern int hb_uid;
static void on_sig(int sig) { char b[160]; snprintf(b, sizeof b, "!!! signal %d during step: %s", sig, hb_step); hb_mark(b); _exit(100 + sig); }

uint8_t* fs_readfile(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f); b[n] = 0; if (size) *size = (size_t)n; return b;
}
extern int sceKernelSendNotificationRequest(int, void*, size_t, int);
static void notify(const char* txt) {
    struct { char req[44]; int32_t unk1; int32_t use_icon; char msg[1024]; char icon[1024]; char pad[2]; } n;
    memset(&n, 0, sizeof n); snprintf(n.msg, sizeof n.msg, "%s", txt); sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
}
#include <ps5/kernel.h>
int elfldr_raise_privileges(pid_t pid);
/* what elfldr's own main() does before it may ptrace another process: QA flags with the debug bits, and full
 * privileges (root dir, no jail, uid 0, all caps) on itself. Without this PT_ATTACH on the big app silently fails
 * (waitpid -> ECHILD), which is where the first run stopped. */
static void hb_enable_ptrace(void) {
    uint8_t qa[16]; pid_t me = getpid();
    if (kernel_get_qaflags(qa) == 0) { printf("qaflags[1]=0x%02x", qa[1]); if (!(qa[1] & 0x03)) { qa[1] |= 0x03; printf(" -> set 0x%02x rc=%d", qa[1], kernel_set_qaflags(qa)); } puts(""); }
    else puts("kernel_get_qaflags failed");
    printf("raise own privileges (pid %d): rc=%d, authid 0x%llx\n", (int)me, elfldr_raise_privileges(me), (unsigned long long)kernel_get_ucred_authid(me));
}
int main(void) {
    mkdir("/data/ps_play", 0777); mkdir("/data/ps_play/logs", 0777);
    FILE* lg = freopen("/data/ps_play/logs/pphbldr.txt", "w", stdout); (void)lg; setvbuf(stdout, NULL, _IONBF, 0); dup2(1, 2);
    { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_sig; int sg[] = {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGSYS, SIGTRAP, 0}; for (int i = 0; sg[i]; ++i) sigaction(sg[i], &sa, NULL); }
    unlink("/data/ps_play/logs/pphbldr_steps.txt"); hb_mark("main");
    char path[512] = "", args[1024] = "";
    FILE* f = fopen("/data/ps_play/wk/launch.txt", "rb");
    if (f) { if (fgets(path, sizeof path, f)) path[strcspn(path, "\r\n")] = 0; if (fgets(args, sizeof args, f)) args[strcspn(args, "\r\n")] = 0; char u[32]; if (fgets(u, sizeof u, f)) hb_uid = atoi(u); fclose(f); }
    if (!path[0]) { puts("pphbldr: no /data/ps_play/wk/launch.txt"); notify("PS Play: launch.txt mancante"); return 1; }
    printf("pphbldr: launching %s as a big app (args '%s', uid %d)\n", path, args, hb_uid);
    char* argv[8] = {path, NULL}; int ac = 1;
    for (char* t = strtok(args, " "); t && ac < 7; t = strtok(NULL, " ")) argv[ac++] = t;
    argv[ac] = NULL;
    char* envp[] = {NULL};
    hb_mark("enable ptrace"); hb_enable_ptrace();
    pid_t pid = hbldr_launch("/data/ps_play/wk", path, -1, argv, envp);
    printf("pphbldr: hbldr_launch -> pid %d\n", (int)pid);
    if (pid < 0) notify("PS Play: avvio app fallito (vedi logs/pphbldr.txt)");
    return pid < 0 ? 2 : 0;
}
