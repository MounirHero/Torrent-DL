/* PS Play b100: apply an uploaded LAPY47000.ffpkg. Run it with PS Play CLOSED.
 * ShadowMountPlus keeps the image it mounted (the old file, renamed .bak by the update) even after the new
 * LAPY47000.ffpkg is in place, and LoadExec (the panel's "relaunch") reuses the same mount: the old build comes back.
 * This payload unmounts PS Play's title, waits for ShadowMountPlus to mount the new image at its next scan, then
 * starts PS Play for the real user. Log: /data/ps_play/logs/ppremount.log (the web panel: /api/logs?p=ppremount). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <dlfcn.h>
#include <sys/param.h>
#include <sys/mount.h>

#define TID   "PSPL47000"   /* b102: one ID for folder and image (was LAPY47000) */
#define LOGF  "/data/ps_play/logs/ppremount.log"
#define WATCH "/data/ps_play/relaunch2.txt"
#define SYS_UNMOUNT   22
#define SYS_GETFSSTAT 395   /* FreeBSD 11 getfsstat (the PS5 kernel) */

static void lg(const char *fmt, ...)
{
    FILE *f = fopen(LOGF, "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    fprintf(f, "%02d:%02d:%02d ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static struct statfs g_fs[256];
/* the mount points that mention the title; returns how many (-1: getfsstat failed) */
static int title_mounts(char out[][MNAMELEN], int max, int log_them)
{
    long n = syscall(SYS_GETFSSTAT, g_fs, (long)sizeof(g_fs), 2 /* MNT_NOWAIT */);
    if (n < 0) { lg("getfsstat failed: errno %d", errno); return -1; }
    int c = 0;
    for (long i = 0; i < n && i < 256; ++i)
    {
        if (!strstr(g_fs[i].f_mntonname, TID) && !strstr(g_fs[i].f_mntfromname, TID)) continue;
        if (log_them) lg("  mount: %s on %s (%s)", g_fs[i].f_mntfromname, g_fs[i].f_mntonname, g_fs[i].f_fstypename);
        if (out && c < max && strstr(g_fs[i].f_mntonname, TID)) { strncpy(out[c], g_fs[i].f_mntonname, MNAMELEN - 1); out[c][MNAMELEN - 1] = 0; ++c; }
        else if (!out) ++c;
    }
    return c;
}

static int user_id(void)
{   /* the user PS Play runs for: line 5 of the watcher's file (PS Play writes it when it starts a game) */
    FILE *f = fopen(WATCH, "rb");
    if (!f) return -1;
    char line[64];
    int uid = -1;
    for (int i = 1; i <= 5 && fgets(line, sizeof(line), f); ++i)
        if (i == 5 && line[0] >= '0' && line[0] <= '9') uid = atoi(line);
    fclose(f);
    return uid;
}

static int launch(const char *tid, int uid)
{
    void *lib = dlopen("libSceSystemService.sprx", RTLD_LAZY | RTLD_GLOBAL);
    if (!lib) { lg("dlopen libSceSystemService failed"); return -1; }
    int (*lnc)(const char *, const char **, void *) = (int (*)(const char *, const char **, void *))dlsym(lib, "sceLncUtilLaunchApp");
    const int is_lnc = lnc != NULL;
    if (!lnc) lnc = (int (*)(const char *, const char **, void *))dlsym(lib, "sceSystemServiceLaunchApp");
    if (!lnc) { lg("no launch function"); return -1; }
    struct { uint32_t size; int32_t user_id; uint32_t app_opt; uint64_t crash; uint32_t check; } pr = { sizeof(pr), uid, 0, 0, 0 };
    const char *argv_t[2] = { tid, NULL };
    const char *argv_e[1] = { NULL };
    const int rc = lnc(tid, is_lnc ? argv_t : argv_e, &pr);
    lg("launch %s for user %d via %s: rc=0x%x", tid, uid, is_lnc ? "LncUtil" : "SystemService", (unsigned)rc);
    return rc;
}

int main(void)
{
    lg("---- ppremount (PS Play b100): apply the new LAPY47000.ffpkg");
    lg("before:");
    char mp[16][MNAMELEN];
    int n = title_mounts(mp, 16, 1);
    if (n <= 0) lg("no mount of %s now (%d)", TID, n);
    /* unmount every mount point of the title; a mount under another one goes in a later pass */
    for (int pass = 0; pass < 4 && n > 0; ++pass)
    {
        for (int i = 0; i < n; ++i)
        {
            const long r = syscall(SYS_UNMOUNT, mp[i], (long)MNT_FORCE);
            lg("pass %d: unmount %s -> %ld (errno %d)", pass + 1, mp[i], r, r ? errno : 0);
        }
        n = title_mounts(mp, 16, 0);
    }
    lg("after unmount: %d mount(s) of %s left", n, TID);
    /* ShadowMountPlus mounts the image again at its next scan - now the file at LAPY47000.ffpkg, the new one */
    int back = 0;
    for (int s = 0; s < 120; s += 2)
    {
        sleep(2);
        if (title_mounts(NULL, 0, 0) > 0) { back = 1; lg("mounted again after %d s:", s + 2); title_mounts(NULL, 0, 1); break; }
    }
    if (!back) lg("not mounted again in 120 s: starting PS Play anyway");
    sleep(3);   /* the mount service registers the title */
    const int uid = user_id();
    if (launch(TID, uid) != 0) launch("PSPL47000", uid);
    lg("---- done");
    return 0;
}
