/* ppweb - PS Play's web-panel keep-alive helper (payload).
 *
 * The web panel runs inside PS Play, so closing the app normally kills it. This resident helper keeps the panel
 * reachable with the app closed: while /data/ps_play/ppweb/keep exists, it watches for PS Play exiting and relaunches
 * it (which restarts the panel). Launched via elfldr :9021, one instance (flock). PS5 toast notifications on start,
 * relaunch and stop. Modelled on pprelaunch (the game-watch helper) and ppd (the resident music service).
 *
 * IPC  /data/ps_play/ppweb/:
 *   keep     presence file: while it exists the helper keeps PS Play alive; delete it (or write "stop") to let it exit
 *   cmd      "stop" | "quit"
 *   ppweb.log
 *
 * v1.005 - first version.
 */
#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <ps5/kernel.h>

#define DIR_PPWEB "/data/ps_play/ppweb"
#define KEEP      DIR_PPWEB "/keep"
#define SELF      "PSPL47000"
#define WEB_PORT  2124 /* PP_WEBUI_PORT - the panel listen port */

typedef struct { char unused[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);
void sceKernelSetProcessName(const char *name);

static FILE *g_log;
static void wlog(const char *fmt, ...)
{
    if (!g_log) g_log = fopen(DIR_PPWEB "/ppweb.log", "a");
    if (!g_log) return;
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(g_log, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}
static void notify(const char *msg)
{
    notify_request_t r;
    memset(&r, 0, sizeof r);
    snprintf(r.message, sizeof r.message, "%s", msg);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

/* is PS Play currently running? scan the process list for its title id. */
static int psplay_running(void)
{
    int mib[3] = {1 /*CTL_KERN*/, 14 /*KERN_PROC*/, 0 /*KERN_PROC_ALL*/};
    size_t len = 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0 || len == 0) return 1; /* unknown: assume yes, don't relaunch */
    char *buf = malloc(len);
    if (!buf) return 1;
    if (sysctl(mib, 3, buf, &len, NULL, 0) != 0) { free(buf); return 1; }
    /* kinfo_proc is large; the command name sits at a fixed offset. Rather than parse the struct, search the buffer
     * for the title id string, which appears in the process path/name. */
    int found = 0;
    for (size_t i = 0; i + 9 < len; ++i)
        if (memcmp(buf + i, SELF, 9) == 0) { found = 1; break; }
    free(buf);
    return found;
}

/* is the web panel answering on its port? a quick loopback connect. */
static int web_up(void)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return 0;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(WEB_PORT);
    a.sin_addr.s_addr = htonl(0x7f000001); /* 127.0.0.1 */
    struct timeval tv = {0, 300000};
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    const int ok = connect(s, (struct sockaddr *)&a, sizeof a) == 0;
    close(s);
    return ok;
}

static void relaunch_psplay(void)
{
    void *lib = dlopen("libSceSystemService.sprx", RTLD_LAZY | RTLD_GLOBAL);
    if (!lib) { wlog("dlopen libSceSystemService failed"); return; }
    int (*lnc)(const char *, const char **, void *) =
        (int (*)(const char *, const char **, void *))dlsym(lib, "sceSystemServiceLaunchApp");
    if (!lnc) { wlog("no launch function"); return; }
    struct { uint32_t size; int32_t user_id; uint32_t app_opt; uint64_t crash; uint32_t check; } pr = {sizeof pr, -1, 0, 0, 0};
    const char *argv[3] = {SELF, "-webonly", NULL}; /* -webonly: the app may start minimised to just the services */
    wlog("relaunch PS Play: rc=0x%x", (unsigned)lnc(SELF, argv, &pr));
    notify("PS Play: web panel kept alive\nrelaunched in the background");
}

static int read_cmd(void)
{
    FILE *f = fopen(DIR_PPWEB "/cmd", "rb");
    if (!f) return 0;
    char line[64] = {0};
    if (fgets(line, sizeof line, f)) {}
    fclose(f);
    remove(DIR_PPWEB "/cmd");
    return strncmp(line, "stop", 4) == 0 || strncmp(line, "quit", 4) == 0;
}

int main(void)
{
    sceKernelSetProcessName("psplay-ppweb");
    mkdir(DIR_PPWEB, 0777);
    const int lock = open(DIR_PPWEB "/lock", O_CREAT | O_RDWR, 0666);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) { wlog("another ppweb is running - this copy exits"); return 0; }
    wlog("ppweb started (pid %d)", getpid());

    {
        uint8_t caps[16];
        memset(caps, 0xFF, sizeof caps);
        kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
        kernel_set_ucred_caps(getpid(), caps);
        kernel_set_ucred_uid(getpid(), 0);
        intptr_t root = kernel_get_root_vnode();
        if (root) kernel_set_proc_rootdir(getpid(), root);
        wlog("elevated: uid=%d", (int)getuid());
    }

    notify("PS Play: web panel helper ready\nthe panel stays reachable with the app closed");

    int grace = 0; /* give a relaunch time to come up before trying again */
    for (;;)
    {
        if (read_cmd()) { wlog("stop requested"); break; }
        if (access(KEEP, F_OK) != 0) { wlog("keep file gone - exiting"); break; }

        if (grace > 0) { grace--; sleep(1); continue; }

        if (!psplay_running())
        {
            wlog("PS Play not running - relaunching to keep the web panel up");
            relaunch_psplay();
            grace = 12; /* ~12 s for the app + panel to come back before re-checking */
        }
        else if (!web_up())
        {
            /* app is up but the panel port is not answering yet - just wait, it is still starting */
            wlog("app up, panel not answering yet");
        }
        sleep(3);
    }

    remove(KEEP);
    wlog("ppweb exiting");
    notify("PS Play: web panel helper stopped");
    return 0;
}
