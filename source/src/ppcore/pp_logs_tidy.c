/* b63: every log in /data/ps_play/logs. Earlier builds (and old test payloads) left diagnostics in /data/ps_play itself;
 * at start they are moved into logs/ (a newer copy already in logs/ wins: the stray one is dropped). Settings are never
 * touched - only the names below. */
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

void pp_logs_tidy(void)
{
    static const char *const kStray[] = {"webkit_probe.txt", "webkit_probe2.txt", "webkit_frame1.png", "webkit_frame2.png",
        "jit_probe.txt", "jit_probe.running", "wkprobe.log", "wktest.log", "musictest.log", "jscdom.log", "ladybird_probe.log",
        "nstest.log", "netsurf.log", NULL};   /* klog.txt / psplay.log stay: the web panel reads them there */
    mkdir("/data/ps_play/logs", 0777);
    for (int i = 0; kStray[i]; ++i) {
        char from[256], to[256];
        snprintf(from, sizeof from, "/data/ps_play/%s", kStray[i]);
        snprintf(to, sizeof to, "/data/ps_play/logs/%s", kStray[i]);
        struct stat st;
        if (stat(from, &st) != 0) continue;
        if (stat(to, &st) == 0) unlink(from);   /* logs/ already has a newer one */
        else rename(from, to);
    }
}
