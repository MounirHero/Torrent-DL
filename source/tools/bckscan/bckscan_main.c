/* PS Play v1.004 - standalone elevated browser-scan payload.
 *
 * Why this exists: the download service (ppdl) scans the system WebKit's memory to pull the Cloudflare cookie after the
 * user passes the check. On log #71 it failed with "WebKit memory not readable: a payload's privileges are needed" -
 * ppdl did not elevate, and rebuilding ppdl means rebuilding libtransmission too. This is a tiny payload that does ONLY
 * the scan: it elevates (uid 0, full caps, root vnode) and then runs the same pp_browser_cookie scanner, exposing it on
 * a loopback port with the same BSCAN/BSTAT/BSTOP protocol ppdl used. PS Play sends this ELF to the loader and talks to
 * it exactly as it talked to ppdl's browser commands.
 *
 * It links only pp_browser_cookie.c + mbedtls (for the auth-replay TLS) - no download engine, no torrent.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/mount.h>
#include <sys/time.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>

#include <ps5/kernel.h>
#include "pp_browser_cookie.h"

#define PORT 9022 /* ppdl is 9021; the scan payload listens next to it */

static FILE *g_log;
static void lg(const char *fmt, ...)
{
    if (!g_log) g_log = fopen("/data/ps_play/logs/bckscan.log", "a");
    if (!g_log) return;
    char ts[32];
    time_t t = time(NULL);
    strftime(ts, sizeof ts, "%H:%M:%S", localtime(&t));
    fprintf(g_log, "%s ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}
/* v1.005: a console system notification (toast), like the download service shows. */
extern int sceKernelSendNotificationRequest(int, void *, unsigned long, int);
static void notify(const char *fmt, ...)
{
    struct { char pad[45]; char message[3075]; } r;
    memset(&r, 0, sizeof r);
    va_list ap; va_start(ap, fmt);
    vsnprintf(r.message, sizeof r.message, fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

/* v1.005: pp_bck_close_browser is defined in pp_browser_cookie.c (real sysctl+kill impl) - not duplicated here */

static void reply(int fd, const char *s) { send(fd, s, strlen(s), 0); }

/* v1.005 b38: the console's live numbers for the web panel (INFO) - the same libkernel calls as ps5-payload-shsrv's
 * hardware info, without its open telnet shell. */
extern int sceKernelGetCpuTemperature(int *temp);
extern int sceKernelGetSocSensorTemperature(int sensor, int *temp);
extern long sceKernelGetCpuFrequency(void);
extern int sceKernelGetHwModelName(char *name);
extern int sceKernelGetSystemSwVersion(void *ver);
extern size_t sceKernelGetDirectMemorySize(void);   /* b49: the RAM the kernel hands out (the sysctls give 0 here) */
extern int sceKernelAvailableDirectMemorySize(off_t start, off_t end, size_t align, off_t *phys, size_t *size);
#define BCK_VERSION 49   /* b49: PS Play replaces an older running copy (PING / INFO "ver") */
static void info_json(char *o, size_t cap)
{
    int ct = 0, st = 0;
    const int cok = sceKernelGetCpuTemperature(&ct) == 0, sok = sceKernelGetSocSensorTemperature(0, &st) == 0;
    const long hz = sceKernelGetCpuFrequency();
    char model[128] = {0};   /* sceKernelGetHwModelName: short names (CFI-...), room to spare */
    const int mok = sceKernelGetHwModelName(model) == 0;
    struct { size_t size; char str[0x1C]; unsigned ver; } sw; memset(&sw, 0, sizeof sw); sw.size = sizeof sw;
    const int vok = sceKernelGetSystemSwVersion(&sw) == 0;
    unsigned long phys = 0; size_t l = sizeof phys; int mib[2] = {6 /*CTL_HW*/, 5 /*HW_PHYSMEM*/};
    if (sysctl(mib, 2, &phys, &l, NULL, 0) != 0) phys = 0;
    unsigned freep = 0, pgs = 4096; size_t l2 = sizeof freep, l3 = sizeof pgs;
    if (sysctlbyname("vm.stats.vm.v_free_count", &freep, &l2, NULL, 0) != 0) freep = 0;
    if (sysctlbyname("hw.pagesize", &pgs, &l3, NULL, 0) != 0) pgs = 4096;
    /* b42: the panel showed no RAM (HW_PHYSMEM gave 0 on the console): other ways, and where the value came from */
    const char *ram_src = phys ? "hw_physmem" : "none";
    if (!phys) { unsigned long v = 0; size_t lv = sizeof v; if (sysctlbyname("hw.physmem", &v, &lv, NULL, 0) == 0 && v) { phys = v; ram_src = "hw.physmem"; } }
    if (!phys) { unsigned long v = 0; size_t lv = sizeof v; if (sysctlbyname("hw.realmem", &v, &lv, NULL, 0) == 0 && v) { phys = v; ram_src = "hw.realmem"; } }
    if (!phys) { unsigned v = 0; size_t lv = sizeof v; if (sysctlbyname("vm.stats.vm.v_page_count", &v, &lv, NULL, 0) == 0 && v) { phys = (unsigned long)v * pgs; ram_src = "v_page_count"; } }
    if (!phys) { unsigned long v = 0; size_t lv = sizeof v; int m[2] = {6 /*CTL_HW*/, 12 /*HW_REALMEM*/}; if (sysctl(m, 2, &v, &lv, NULL, 0) == 0 && v) { phys = v; ram_src = "hw_realmem"; } }
    unsigned long long dm_free = 0;
    int dm_used = 0;
    if (!phys || !freep)
    {   /* b49 (the panel showed RAM 0/0 on this console: every sysctl above answers 0): the Sony memory API - the
           direct memory pool and its free areas, summed by walking the pool (each call finds a free block in
           [start, end); the next search starts after it) */
        const size_t dm_total = sceKernelGetDirectMemorySize();
        if (dm_total > 0)
        {
            off_t start = 0;
            for (int i = 0; i < 256 && start < (off_t)dm_total; i++)
            {
                off_t ph = 0; size_t sz = 0;
                if (sceKernelAvailableDirectMemorySize(start, (off_t)dm_total, 0, &ph, &sz) != 0 || sz == 0) break;
                dm_free += sz;
                start = ph + (off_t)sz;
            }
            if (!phys) { phys = dm_total; ram_src = "direct_memory"; dm_used = 1; }
        }
    }
    if (!phys && mok && !strncmp(model, "CFI-", 4)) { phys = 16ULL << 30; ram_src = "model (16 GB, usage not exposed)"; }   /* every PS5 */
    {   /* free = free + inactive + cache pages (what the system can hand out) */
        unsigned v = 0; size_t lv = sizeof v;
        if (sysctlbyname("vm.stats.vm.v_inactive_count", &v, &lv, NULL, 0) == 0) freep += v;
        v = 0; lv = sizeof v;
        if (sysctlbyname("vm.stats.vm.v_cache_count", &v, &lv, NULL, 0) == 0) freep += v;
    }
    struct timeval bt; size_t l4 = sizeof bt; int mib2[2] = {1 /*CTL_KERN*/, 21 /*KERN_BOOTTIME*/};
    long up = -1;
    if (sysctl(mib2, 2, &bt, &l4, NULL, 0) == 0 && bt.tv_sec > 0) up = (long)(time(NULL) - bt.tv_sec);
    struct statfs fs; unsigned long long dt = 0, df = 0;
    if (statfs("/user", &fs) == 0) { dt = (unsigned long long)fs.f_blocks * fs.f_bsize; df = (unsigned long long)fs.f_bavail * fs.f_bsize; }
    char fw[16] = "", fw_sw[16] = "";
    if (vok) snprintf(fw_sw, sizeof fw_sw, "%x.%02x", (sw.ver >> 24) & 0xFF, (sw.ver >> 16) & 0xFF);
    /* b42: the panel showed 99.99 = the version kstuff reports to games. kern.sdk_version is the console's own. */
    unsigned sdk = 0; size_t lsdk = sizeof sdk;
    if (sysctlbyname("kern.sdk_version", &sdk, &lsdk, NULL, 0) == 0 && sdk && ((sdk >> 24) & 0xFF) != 0x99)
        snprintf(fw, sizeof fw, "%x.%02x", (sdk >> 24) & 0xFF, (sdk >> 16) & 0xFF);
    else
        snprintf(fw, sizeof fw, "%s", fw_sw);
    for (char *p = model; *p; ++p) if (*p == '"' || *p == '\\' || (unsigned char)*p < 32) *p = ' ';
    char cs[16] = "null", ss[16] = "null";   /* a reading the console refuses is null, never a made-up number */
    if (cok) snprintf(cs, sizeof cs, "%d", ct);
    if (sok) snprintf(ss, sizeof ss, "%d", st);
    /* v1.005 b38: every mounted drive (download destinations: /data, USB, extended storage) with its space */
    char drv[900] = "";
    {
        const char *const mp[] = {"/data", "/user", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5",
                                  "/mnt/usb6", "/mnt/usb7", "/mnt/ext0", "/mnt/ext1", NULL};
        size_t k = 0;
        for (int i = 0; mp[i] && k < sizeof drv - 120; ++i)
        {
            struct statfs f;
            if (statfs(mp[i], &f) != 0 || f.f_blocks == 0) continue;
            k += (size_t)snprintf(drv + k, sizeof drv - k, "%s{\"path\":\"%s\",\"total\":%llu,\"free\":%llu}", k ? "," : "", mp[i],
                                  (unsigned long long)f.f_blocks * f.f_bsize, (unsigned long long)f.f_bavail * f.f_bsize);
        }
    }
    snprintf(o, cap, "{\"cpu\":%s,\"soc\":%s,\"mhz\":%ld,\"model\":\"%s\",\"fw\":\"%s\",\"ramTotal\":%lu,\"ramFree\":%llu,"
             "\"uptime\":%ld,\"diskTotal\":%llu,\"diskFree\":%llu,\"drives\":[%s],\"ramSrc\":\"%s\",\"fwSw\":\"%s\",\"ver\":%d}\n",
             cs, ss, hz > 0 ? hz / 1000000 : 0, mok ? model : "", fw, phys, dm_used ? dm_free : (unsigned long long)freep * pgs, up, dt, df, drv,
             ram_src, fw_sw, BCK_VERSION);   /* b42: where RAM came from, and the version games are told (for diagnosis) */
}
static void handle(int fd)
{
    char line[2304] = {0};
    int n = (int)recv(fd, line, sizeof line - 1, 0);
    if (n <= 0) return;
    line[n] = 0;
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;

    if (!strncmp(line, "PING", 4)) { char pb[40]; snprintf(pb, sizeof pb, "PONG bckscan %d\n", BCK_VERSION); reply(fd, pb); return; }
    if (!strncmp(line, "QUIT", 4)) { reply(fd, "OK bye\n"); lg("QUIT: replaced by a newer copy"); exit(0); }   /* b49 */
    if (!strncmp(line, "INFO", 4)) { char o[1800]; info_json(o, sizeof o); reply(fd, o); return; }   /* v1.005 b38 */
    if (!strncmp(line, "KILL ", 5)) /* v1.005 b36: Payload Hub > Running stops payloads through this elevated service -
                                           the app itself must not touch the kernel (no HEN: that is what crashed it) */
    {
        int pid = 0, sig = 15;
        if (sscanf(line + 5, "%d %d", &pid, &sig) < 1 || pid <= 1 || pid == getpid()) { reply(fd, "ERR pid\n"); return; }
        if (sig != 9 && sig != 15) sig = 15;
        if (kill(pid, sig) == 0) { reply(fd, "OK\n"); lg("KILL %d %d: ok", pid, sig); }
        else { char e[48]; snprintf(e, sizeof e, "ERR %d\n", errno); reply(fd, e); lg("KILL %d %d: errno %d", pid, sig, errno); }
        return;
    }
    if (!strncmp(line, "PROCS", 5)) /* v1.005 b36: the process list for Payload Hub > Running - the app's own sysctl sees
                                         only itself (sandbox); this payload is elevated. One "pid ppid name" per line, then END */
    {
        int mib[3] = {1 /*CTL_KERN*/, 14 /*KERN_PROC*/, 100 /*KERN_PROC_PROC*/};
        size_t sz = 0;
        if (sysctl(mib, 3, NULL, &sz, NULL, 0) || !sz) { reply(fd, "ERR sysctl\n"); return; }
        sz *= 2;
        unsigned char *buf = (unsigned char *)malloc(sz);
        if (!buf || sysctl(mib, 3, buf, &sz, NULL, 0)) { free(buf); reply(fd, "ERR sysctl\n"); return; }
        char row[300];
        int n = 0;
        for (size_t off = 0; off + 4 <= sz;)
        {
            unsigned int esz = 0; memcpy(&esz, buf + off, 4);
            if (!esz || off + esz > sz) break;
            int pid = 0, ppid = 0; memcpy(&pid, buf + off + 0x48, 4); memcpy(&ppid, buf + off + 0x4C, 4);
            char comm[20] = {0}; if (off + 447 + 19 <= sz) memcpy(comm, buf + off + 447, 19);   /* b39: ki_comm @447 (as pprelaunch: correct names); 0xBD gave garbage */
            /* b49: the executable's path too - system processes run from /system..., a payload sent to elfldr has no file
               (or the loader's): that tells payloads apart even when their name is not "*.elf" */
            char path[160] = "-";
            {
                int pm[4] = {1 /*CTL_KERN*/, 14 /*KERN_PROC*/, 12 /*KERN_PROC_PATHNAME*/, pid};
                size_t pl = sizeof path - 1;
                if (sysctl(pm, 4, path, &pl, NULL, 0) != 0 || pl <= 1) snprintf(path, sizeof path, "-");
                else path[pl < sizeof path ? pl : sizeof path - 1] = 0;
                for (char *q = path; *q; q++) if (*q == ' ' || *q == '\n') *q = '_';
            }
            for (char *q = comm; *q; q++) if (*q == ' ') *q = '_';
            snprintf(row, sizeof row, "%d %d %s %s\n", pid, ppid, comm[0] ? comm : "?", path);
            reply(fd, row);
            ++n;
            off += esz;
        }
        free(buf);
        reply(fd, "END\n");
        lg("PROCS: %d processes", n);
        return;
    }
    if (!strncmp(line, "BSCAN", 5)) { pp_bck_start(); reply(fd, "OK\n"); lg("BSCAN: scanner started"); return; }
    if (!strncmp(line, "BSTOP", 5)) { pp_bck_stop(); reply(fd, "OK\n"); lg("BSTOP: scanner stopped"); return; }
    if (!strncmp(line, "BKILL", 5)) { /* v1.005: close the system web browser once the download link is captured */
        int killed = pp_bck_close_browser();
        reply(fd, killed ? "OK\n" : "NO\n");
        lg("BKILL: closed %d browser process(es)", killed);
        notify(killed ? "PS Play: browser closed\ndownload started" : "PS Play: no browser to close");
        return;
    }
    if (!strncmp(line, "BSTAT", 5))
    {
        pp_bck_stats_t st;
        memset(&st, 0, sizeof st);
        pp_bck_get_stats(&st);
        char link[2048] = "-";
        pp_bck_get_link(link, sizeof link); /* the download link seen in the browser after the check, as ppdl did */
        char out[2200];
        snprintf(out, sizeof out, "BSTAT %llu %d %d %s\n", (unsigned long long)st.passes,
                 st.has_cf_clearance, st.has_user_agent, link[0] ? link : "-");
        reply(fd, out);
        return;
    }
    if (!strncmp(line, "BRESOLVE ", 9)) /* v1.004: auth-replay - the host page with the browser's Cloudflare cookie + UA */
    {
        char out[2048] = {0};
        const int rc = pp_bck_resolve_url(line + 9, out, sizeof out);
        lg("BRESOLVE %.120s -> rc %d %.160s", line + 9, rc, out[0] ? out : "-");
        notify(rc == 0 && out[0] ? "Filehost link resolved\nDownload can start" : "Filehost link not resolved\nComplete the check in the browser");
        char msg[2200];
        snprintf(msg, sizeof msg, "%s %s\n", rc == 0 && out[0] ? "OK" : "NO", out[0] ? out : "-");
        reply(fd, msg);
        return;
    }
    reply(fd, "ERR\n");
}

int main(void)
{
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    lg("=== bckscan starting (pid %d) ===", (int)getpid());

    /* elevate so mdbg_copyout + sysctl KERN_PROC_VMMAP can read the system browser's memory.
       v1.005 (log #73: every COPYOUT failed, letti=0K): the DEBUG AUTHID is what mdbg checks, not the uid - the old
       code set uid 0 (which even stayed 1) but never the authid, so the kernel refused every read. Set the debugger
       authid (0x4800000000010003) exactly as the SDK's test_privileges sample does, then full caps + root. */
    uint8_t caps[16];
    memset(caps, 0xFF, sizeof caps);
    int a_rc = kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
    int c_rc = kernel_set_ucred_caps(getpid(), caps);
    kernel_set_ucred_uid(getpid(), 0);
    intptr_t root = kernel_get_root_vnode();
    if (root) kernel_set_proc_rootdir(getpid(), root);
    {   /* b100: Settings > Notifications > File-host scanner (PS Play writes 0 or 1 here) */
        int show = 1;
        FILE *nf = fopen("/data/ps_play/config/notify_scanner.txt", "rb");
        if (nf) { int c = fgetc(nf); if (c == '0') show = 0; fclose(nf); }
        if (show) notify("PS Play filehost scanner\nService started");
    }
    lg("elevated: uid=%d authid=0x%llx (set authid rc=%d caps rc=%d)",
       (int)getuid(), (unsigned long long)kernel_get_ucred_authid(getpid()), a_rc, c_rc);

    const int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    if (ls >= 0) setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (ls >= 0 && bind(ls, (struct sockaddr *)&a, sizeof a) != 0)
    {   /* b49: the port is taken. A copy of this version or newer: leave it. An older one (it answers "PONG bckscan 1"):
           QUIT (a b49+ copy) or, for the old ones that have no QUIT, its pid from this log and kill - then take the port */
        int theirs = 0;
        {
            const int c = socket(AF_INET, SOCK_STREAM, 0);
            if (c >= 0 && connect(c, (struct sockaddr *)&a, sizeof a) == 0) {
                struct timeval tv = {2, 0};
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                send(c, "PING\n", 5, 0);
                char rb[64] = {0};
                if (recv(c, rb, sizeof rb - 1, 0) > 0 && !strncmp(rb, "PONG bckscan ", 13)) theirs = atoi(rb + 13);
            }
            if (c >= 0) close(c);
        }
        if (theirs >= BCK_VERSION || theirs == 0) { lg("port %d busy: bckscan %d is running, exiting", PORT, theirs); return 0; }
        int oldpid = 0;
        FILE *lf = fopen("/data/ps_play/logs/bckscan.log", "rb");
        if (lf) {   /* the last copy that got the port */
            char ln[256]; int cand = 0;
            while (fgets(ln, sizeof ln, lf)) {
                const char *q = strstr(ln, "bckscan starting (pid ");
                if (q) cand = atoi(q + 22);
                if (strstr(ln, "listening on 127.0.0.1") && cand && cand != (int)getpid()) oldpid = cand;
            }
            fclose(lf);
        }
        lg("an older bckscan (%d, pid %d) has the port: replacing it", theirs, oldpid);
        if (oldpid > 1) kill(oldpid, 9);
        int ok = 0;
        for (int i = 0; i < 20 && !ok; i++) { usleep(250 * 1000); ok = bind(ls, (struct sockaddr *)&a, sizeof a) == 0; }
        if (!ok) { lg("port %d still busy, exiting", PORT); return 0; }
    }
    if (ls < 0 || listen(ls, 8) != 0)
    {
        lg("port %d busy: another scan payload is running, exiting", PORT);
        return 0;
    }
    lg("listening on 127.0.0.1:%d", PORT);
    for (;;)
    {
        const int c = accept(ls, NULL, NULL);
        if (c < 0) { if (errno == EINTR) continue; break; }
        handle(c);
        close(c);
    }
    return 0;
}

/* pp_browser_cookie.c logs through pp_log_level; here it goes to the same file as lg() */
void pp_log_level(const char *page, const char *fn, char level, const char *fmt, ...)
{
    (void)fn; (void)level;
    if (!g_log) g_log = fopen("/data/ps_play/logs/bckscan.log", "a");
    if (!g_log) return;
    fprintf(g_log, "[%s] ", page ? page : "bck");
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
