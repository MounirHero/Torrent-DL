/* PS Play b100: read-only diagnosis - every mount on the console and the foreground user, in
 * /data/ps_play/logs/ppmounts.log (the web panel: /api/logs?p=ppmounts). Changes nothing. */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <dlfcn.h>
#include <sys/param.h>
#include <sys/mount.h>
#define LOGF "/data/ps_play/logs/ppmounts.log"
static void lg(const char *fmt, ...)
{
    FILE *f = fopen(LOGF, "a");
    if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}
static struct statfs g_fs[512];
int main(void)
{
    time_t t = time(NULL); struct tm tmv; localtime_r(&t, &tmv);
    lg("---- ppmounts %02d:%02d:%02d (statfs %d bytes)", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (int)sizeof(struct statfs));
    long n = syscall(395, g_fs, (long)sizeof(g_fs), 2);
    lg("getfsstat(395): %ld (errno %d)", n, n < 0 ? errno : 0);
    for (long i = 0; i < n && i < 512; ++i)
        lg("%3ld %-8s %s -> %s", i, g_fs[i].f_fstypename, g_fs[i].f_mntfromname, g_fs[i].f_mntonname);
    int uid = -1, rc_i = -1, rc_g = -1;
    void *us = dlopen("libSceUserService.sprx", RTLD_LAZY | RTLD_GLOBAL);
    if (us)
    {
        int (*init)(void *) = (int (*)(void *))dlsym(us, "sceUserServiceInitialize");
        int (*fg)(int *) = (int (*)(int *))dlsym(us, "sceUserServiceGetForegroundUser");
        if (init) rc_i = init(NULL);
        if (fg) rc_g = fg(&uid);
    }
    lg("user service: %s, init 0x%x, foreground 0x%x, user %d", us ? "loaded" : "not loaded", (unsigned)rc_i, (unsigned)rc_g, uid);
    lg("---- end");
    return 0;
}
