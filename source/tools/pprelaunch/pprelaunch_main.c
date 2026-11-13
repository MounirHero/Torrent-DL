/*
 * pprelaunch (v8.16; v1.005: relaunches PS Play by the title ID it reports) - watches the game PS Play just launched.
 *
 * PS Play is suspended while a game is in the foreground, so everything that must happen
 * during the game lives here, in a separate payload started just before the launch:
 *   1. find the game's process: its name contains the Title ID, or it is the newest "eboot.bin"
 *      that is not PS Play itself (PS Play writes its own pid in relaunch.txt). v8.29: the old
 *      "not running before the launch" test failed because the request is read every 3 s and the
 *      game was usually already running by then. The process list is logged when nothing matches.
 *   2. cheats at launch: 20 s after the game starts, apply every cheat file listed for this
 *      Title ID in /data/ps_play/config/autocheat.txt ("TID|/path/file.json")
 *   3. play time: when the game closes, append "TID start end" to /data/ps_play/stats/games.log
 *   4. return to PS Play when the game closes, unless /data/ps_play/relaunch.txt says "norelaunch"
 */
#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <stdint.h>
#include <dlfcn.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "pp_cheats.h"

/* v1.005: a NEW request file and lock port. The v8.29 watcher stays resident (6 h idle) and holds port 2127, so the
 * new copy exited at once and the old one kept relaunching the fixed PSPL47000; it now gets no request and exits alone */
#define WATCH "/data/ps_play/relaunch2.txt"
#define LOGF  "/data/ps_play/logs/pprelaunch.log"
#define SELF  "PSPL47000"

static void rl_log(const char *fmt, ...)
{
    FILE *f = fopen(LOGF, "a");
    if (!f) return;
    time_t t = time(NULL); struct tm tmv; localtime_r(&t, &tmv);
    fprintf(f, "%02d:%02d:%02d ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

/* list processes: calls cb(pid, comm) for each */
static void each_proc(void (*cb)(int, const char *, void *), void *ud)
{
    int mib[4] = { 1, 14, 8, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0) return;
    uint8_t *buf = (uint8_t *)malloc(sz + 4096);
    if (!buf) return;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) { free(buf); return; }
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        if (p + 447 + 20 <= buf + sz) {
            char nm[20]; memcpy(nm, p + 447, 19); nm[19] = 0;
            cb((int)*(pid_t *)(p + 72), nm, ud);
        }
        p += ksz;
    }
    free(buf);
}

struct find { const char *tid; int self; int by_tid; int newest; };
static void find_cb(int pid, const char *nm, void *ud)
{
    struct find *f = (struct find *)ud;
    if (pid == f->self) return;                        /* PS Play itself */
    if (strstr(nm, f->tid)) { f->by_tid = pid; return; }
    if (strcmp(nm, "eboot.bin") == 0 && pid > f->newest) f->newest = pid;
}
static void dump_cb(int pid, const char *nm, void *ud) { (void)ud; rl_log("  proc %d %s", pid, nm); }
struct alive { int pid; int found; };
static void alive_cb(int pid, const char *nm, void *ud) { (void)nm; struct alive *a = (struct alive *)ud; if (pid == a->pid) a->found = 1; }
static int is_alive(int pid) { struct alive a = { pid, 0 }; each_proc(alive_cb, &a); return a.found; }

/* cheat file (GoldHEN JSON): every "address":"..." with the following "value":"..." */
static int apply_cheat_file(int pid, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { rl_log("cheat: cannot open %s", path); return 0; }
    static char js[512 * 1024];
    size_t n = fread(js, 1, sizeof(js) - 1, f);
    fclose(f);
    js[n] = 0;
    const unsigned long base = pp_cheats_game_base(pid);
    pp_cheat_poke pokes[256];
    int np = 0;
    for (char *p = js; np < 256 && (p = strstr(p, "\"address\"")); ) {
        char *q = strchr(p + 9, '"');            /* opening quote of the value */
        if (!q) break;
        unsigned long off = strtoul(q + 1, NULL, 16);
        char *v = strstr(q, "\"value\"");
        if (!v) break;
        char *vq = strchr(v + 7, '"');
        if (!vq) break;
        char hex[40] = {0};
        int k = 0;
        for (char *h = vq + 1; *h && *h != '"' && k < 32; ++h) if (*h != ' ') hex[k++] = *h;
        const char *hx = (hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) ? hex + 2 : hex;
        int nb = (int)(strlen(hx) + 1) / 2;
        if (nb < 1 || nb > 16 || off == 0) { p = vq + 1; continue; }
        pp_cheat_poke pk; memset(&pk, 0, sizeof(pk));
        pk.offset = off; pk.len = nb;
        for (int b = 0; b < nb; ++b) { char by[3] = { hx[b * 2], hx[b * 2 + 1] ? hx[b * 2 + 1] : '0', 0 }; pk.bytes[b] = (unsigned char)strtoul(by, NULL, 16); }
        pokes[np++] = pk;
        p = vq + 1;
    }
    const int done = pp_cheats_apply(pid, base, pokes, np, 0);
    rl_log("cheat %s: %d/%d patches (pid %d, base 0x%lx)", path, done, np, pid, base);
    return done;
}

/* v1.005: PS Play's own title ID comes from relaunch.txt (line 4): it runs as PSPL47000 (folder) or LAPY47000 (the
 * .ffpkg image for ShadowMountPlus) - the fixed SELF relaunched an app that was not installed */
static char g_self[16] = SELF;
static int g_uid = -1;   /* v1.005 b36: line 5 of the watch file - the user PS Play runs for */
static int tid_ok(const char *t)
{
    if (strlen(t) != 9) return 0;
    for (int i = 0; i < 9; ++i) if (i < 4 ? !(t[i] >= 'A' && t[i] <= 'Z') : !(t[i] >= '0' && t[i] <= '9')) return 0;
    return 1;
}
static void relaunch_psplay(void)
{
    void *lib = dlopen("libSceSystemService.sprx", RTLD_LAZY | RTLD_GLOBAL);
    if (!lib) { rl_log("dlopen libSceSystemService failed"); return; }
    int (*lnc)(const char *, const char **, void *) = (int (*)(const char *, const char **, void *))dlsym(lib, "sceLncUtilLaunchApp");
    if (!lnc) lnc = (int (*)(const char *, const char **, void *))dlsym(lib, "sceSystemServiceLaunchApp");
    if (!lnc) { rl_log("no launch function"); return; }
    /* v1.005 b36: the same call PS Play makes for games - the REAL user (user_id -1 gave 0x80940031, "could not find");
     * sceLncUtilLaunchApp takes the title in argv, sceSystemServiceLaunchApp an empty argv */
    struct { uint32_t size; int32_t user_id; uint32_t app_opt; uint64_t crash; uint32_t check; } pr = { sizeof(pr), g_uid, 0, 0, 0 };
    const int is_lnc = dlsym(lib, "sceLncUtilLaunchApp") != NULL;
    const char *argv_t[2] = { g_self, NULL };
    const char *argv_e[1] = { NULL };
    const int rc = lnc(g_self, is_lnc ? argv_t : argv_e, &pr);
    rl_log("relaunch PS Play %s for user %d via %s: rc=0x%x", g_self, g_uid, is_lnc ? "LncUtil" : "SystemService", (unsigned)rc);
}

int main(void)
{
    /* one instance only: the port is the lock (a second copy exits at once) */
    const int lk = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in la; memset(&la, 0, sizeof(la));
    la.sin_family = AF_INET; la.sin_port = htons(2128); la.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (lk < 0 || bind(lk, (struct sockaddr *)&la, sizeof(la)) != 0 || listen(lk, 1) != 0) return 0;
    rl_log("service started (v1.005 b36)");
    time_t idle_since = time(NULL);
    for (;;) {
        char tid[64] = {0}, mode[32] = {0}, selfs[32] = {0}, selftid[32] = {0}, uids[32] = {0};
        FILE *f = fopen(WATCH, "rb");
        if (f) {
            if (fgets(tid, sizeof(tid), f)) tid[strcspn(tid, "\r\n")] = 0;
            if (fgets(mode, sizeof(mode), f)) mode[strcspn(mode, "\r\n")] = 0;
            if (fgets(selfs, sizeof(selfs), f)) selfs[strcspn(selfs, "\r\n")] = 0;
            if (fgets(selftid, sizeof(selftid), f)) selftid[strcspn(selftid, "\r\n")] = 0;
            if (fgets(uids, sizeof(uids), f) && uids[0] >= '0' && uids[0] <= '9') g_uid = atoi(uids);   /* v1.005 b36: line 5 */
            fclose(f);
            if (tid_ok(selftid)) snprintf(g_self, sizeof g_self, "%s", selftid);
        }
        if (!tid[0]) {
            if (time(NULL) - idle_since > 6 * 3600) { rl_log("6 hours idle: exit"); break; }
            sleep(3);
            continue;
        }
        idle_since = time(NULL);
        remove(WATCH);
        struct find fd = { tid, atoi(selfs), 0, 0 };
        int game = 0;
        for (int i = 0; i < 60 && game <= 0; ++i) {
            fd.by_tid = 0; fd.newest = 0;
            each_proc(find_cb, &fd);
            game = fd.by_tid > 0 ? fd.by_tid : fd.newest;
            if (game <= 0) sleep(1);
        }
        if (game <= 0) {
            rl_log("game %s not seen in 60 s (PS Play pid %d); processes:", tid, fd.self);
            each_proc(dump_cb, NULL);
            continue;
        }
        const time_t start = time(NULL);
        rl_log("game %s running (pid %d)", tid, game);
        /* cheats at launch */
        FILE *ac = fopen("/data/ps_play/config/autocheat.txt", "rb");
        if (ac) {
            char line[700];
            int waited = 0;
            while (fgets(line, sizeof(line), ac)) {
                line[strcspn(line, "\r\n")] = 0;
                char *bar = strchr(line, '|');
                if (!bar) continue;
                *bar = 0;
                if (strcmp(line, tid) != 0) continue;
                if (!waited) { sleep(20); waited = 1; } /* let the game load its code */
                if (is_alive(game)) apply_cheat_file(game, bar + 1);
            }
            fclose(ac);
        }
        while (is_alive(game)) sleep(2);
        const time_t end = time(NULL);
        mkdir("/data/ps_play/stats", 0777);
        FILE *st = fopen("/data/ps_play/stats/games.log", "a");
        if (st) { fprintf(st, "%s %ld %ld\n", tid, (long)start, (long)end); fclose(st); }
        rl_log("game %s closed after %ld s", tid, (long)(end - start));
        if (strcmp(mode, "norelaunch") != 0) relaunch_psplay();
    }
    rl_log("service closed");
    return 0;
}
