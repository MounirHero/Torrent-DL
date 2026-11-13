/* pp_savedata.c - PS Play v1.005: PS5 save data export / import (decrypted), as a payload.
 * Mechanism from ps5-sd-tool (c0w-ar, GPL-3.0; PS Play is GPL-3.0-or-later): the save image's key (0x60 bytes at 0x800
 * of sdimg_<name>) is decrypted by /dev/pfsmgr (ioctl 0xc0845302), the image is mounted with sceFsMountSaveData, the files
 * are plain files there; a save is re-signed by writing the account ID at 0x1B8 and the user ID at 0x660 of its
 * sce_sys/param.sfo. Users from the registry (user ID / account ID keys as in ps5-sd-tool's helpers.h).
 * Request: /data/ps_play/saves/request.txt  "export <TITLE>" or "import <TITLE>" (+ "user <hex id>" on line 2).
 *   export: every slot of the title for that user -> /data/ps_play/saves/decrypted/<TITLE>/<slot>/ (+ _meta: sfo, icon)
 *   import: /data/ps_play/saves/decrypted/<TITLE>/<slot>/ into the user's EXISTING slot of the same name only, after
 *           a backup of its encrypted image + meta in /data/ps_play/saves/backup/<TITLE>/<slot>_<time>/; the slot's own
 *           account and user IDs are written back into the imported param.sfo (re-signed for this user).
 * Result: /data/ps_play/saves/result.txt  "ok <n>" or "error <message>", then one line per slot. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { uint8_t reserved; char *budgetid; } MountOpt;
typedef struct { uint8_t dummy; } UmountOpt;
int sceFsInitMountSaveDataOpt(MountOpt *opt);
int sceFsMountSaveData(MountOpt *opt, const char *path, const char *mount, uint8_t *key);
int sceFsInitUmountSaveDataOpt(UmountOpt *opt);
int sceFsUmountSaveData(UmountOpt *opt, const char *mount, int handle, int ignore);
typedef struct { uint8_t encrypted_key[0x60]; uint8_t key[0x20]; uint32_t result; } pfsmgr_buffer;
typedef struct { char unk[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

#define ROOT "/data/ps_play/saves"
#define MNT ROOT "/.mnt"
static FILE *g_res;
static char g_lines[8192]; static size_t g_ln;

static void notify(const char *m) { notify_request_t r; memset(&r, 0, sizeof r); snprintf(r.message, sizeof r.message, "%s", m); sceKernelSendNotificationRequest(0, &r, sizeof r, 0); }
static void line(const char *fmt, const char *a, const char *b)
{
    if (g_ln < sizeof g_lines - 300) g_ln += (size_t)snprintf(g_lines + g_ln, sizeof g_lines - g_ln, fmt, a, b);
}
static void mkdirs(const char *p)
{
    char t[1024]; snprintf(t, sizeof t, "%s", p);
    for (char *s = t + 1; *s; ++s) if (*s == '/') { *s = 0; mkdir(t, 0777); *s = '/'; }
    mkdir(t, 0777);
}
static int copy_file(const char *from, const char *to)
{
    int in = open(from, O_RDONLY), out = in < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (in < 0 || out < 0) { if (in >= 0) close(in); return -1; }
    static char buf[1 << 16]; ssize_t n; int rc = 0;
    while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, (size_t)n) != n) { rc = -1; break; }
    if (n < 0) rc = -1;
    close(in); if (close(out) != 0) rc = -1;
    return rc;
}
static int copy_tree(const char *from, const char *to)   /* files and folders, recursively; -1 on the first error */
{
    DIR *d = opendir(from); if (!d) return -1;
    mkdirs(to);
    struct dirent *e; int rc = 0;
    while (rc == 0 && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char a[1024], b[1024]; snprintf(a, sizeof a, "%s/%s", from, e->d_name); snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        struct stat st; if (stat(a, &st) != 0) { rc = -1; break; }
        rc = S_ISDIR(st.st_mode) ? copy_tree(a, b) : copy_file(a, b);
    }
    closedir(d);
    return rc;
}
static int mount_sd(const char *img)
{
    pfsmgr_buffer pb; memset(&pb, 0, sizeof pb);
    int fd = open(img, O_RDONLY); if (fd < 0) return -1;
    const ssize_t r = pread(fd, pb.encrypted_key, 0x60, 0x800); close(fd);
    if (r != 0x60) return -2;
    int pm = open("/dev/pfsmgr", 2); if (pm < 0) return -3;
    const int k = ioctl(pm, 0xc0845302, &pb); close(pm);
    if (k == -1) return -4;
    mkdirs(MNT);
    MountOpt mo; memset(&mo, 0, sizeof mo); sceFsInitMountSaveDataOpt(&mo); mo.budgetid = "system";
    return sceFsMountSaveData(&mo, img, MNT, pb.key) < 0 ? -5 : 0;
}
static void umount_sd(void) { UmountOpt u; memset(&u, 0, sizeof u); sceFsInitUmountSaveDataOpt(&u); sceFsUmountSaveData(&u, MNT, 0, 0); }
static const char *why(int m)
{
    return m == -1 ? "cannot open the save image" : m == -2 ? "cannot read the save image's key" : m == -3 ? "no access to /dev/pfsmgr"
         : m == -4 ? "the key could not be decrypted" : "the save could not be mounted";
}
int main(void)
{
    mkdirs(ROOT);
    char op[16] = "", title[16] = "", l2[64] = ""; unsigned user = 0;
    FILE *q = fopen(ROOT "/request.txt", "rb");
    if (q) { if (fscanf(q, "%15s %15s", op, title) != 2) op[0] = 0; if (fscanf(q, "%63s %x", l2, &user) != 2) user = 0; fclose(q); }
    g_res = fopen(ROOT "/result.txt.tmp", "wb");
    int done = 0; const char *err = NULL; static char errbuf[300];
    if (!op[0] || strlen(title) != 9 || !user) err = "bad request";
    else {
        char base[256], meta[256]; snprintf(base, sizeof base, "/user/home/%08x/savedata_prospero/%s", user, title);
        snprintf(meta, sizeof meta, "/user/home/%08x/savedata_prospero_meta/user/%s", user, title);
        DIR *d = opendir(base);
        if (!d) err = "no save data of this game for this user";
        else {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (strncmp(e->d_name, "sdimg_", 6)) continue;
                const char *slot = e->d_name + 6;
                char img[512]; snprintf(img, sizeof img, "%s/%s", base, e->d_name);
                char dec[512]; snprintf(dec, sizeof dec, ROOT "/decrypted/%s/%s", title, slot);
                if (!strcmp(op, "export")) {
                    const int m = mount_sd(img);
                    if (m) { line("fail %s %s\n", slot, why(m)); continue; }
                    const int c = copy_tree(MNT, dec); umount_sd();
                    if (c) { line("fail %s %s\n", slot, "copy failed"); continue; }
                    char md[600], a[600], b[600]; snprintf(md, sizeof md, "%s/_meta", dec); mkdirs(md);
                    snprintf(a, sizeof a, "%s/sce_bu_%s.sfo", meta, slot); snprintf(b, sizeof b, "%s/sce_bu_%s.sfo", md, slot); copy_file(a, b);
                    snprintf(a, sizeof a, "%s/%s_icon0.png", meta, slot); snprintf(b, sizeof b, "%s/%s_icon0.png", md, slot); copy_file(a, b);
                    line("ok %s %s\n", slot, dec); ++done;
                } else if (!strcmp(op, "import")) {
                    struct stat st; if (stat(dec, &st) != 0) continue;   /* nothing to import for this slot */
                    char bk[600], a[700]; snprintf(bk, sizeof bk, ROOT "/backup/%s/%s_%ld", title, slot, (long)time(NULL)); mkdirs(bk);
                    snprintf(a, sizeof a, "%s/%s", bk, e->d_name);
                    if (copy_file(img, a)) { line("fail %s %s\n", slot, "backup failed - nothing imported"); continue; }
                    char ms[600]; snprintf(ms, sizeof ms, "%s/sce_bu_%s.sfo", meta, slot); snprintf(a, sizeof a, "%s/sce_bu_%s.sfo", bk, slot); copy_file(ms, a);
                    const int m = mount_sd(img);
                    if (m) { line("fail %s %s\n", slot, why(m)); continue; }
                    /* the slot's own owner, then the files, then the owner written back (re-signed for this user) */
                    uint64_t acc = 0; uint32_t uid = 0; int ok = 0;
                    int fd = open(MNT "/sce_sys/param.sfo", O_RDONLY);
                    if (fd >= 0) { ok = pread(fd, &acc, 8, 0x1B8) == 8 && pread(fd, &uid, 4, 0x660) == 4; close(fd); }
                    if (!ok) { umount_sd(); line("fail %s %s\n", slot, "the slot has no readable param.sfo - nothing imported"); continue; }
                    int c = copy_tree(dec, MNT);   /* _meta is copied too: harmless inside the save, but skip it */
                    char junk[700]; snprintf(junk, sizeof junk, MNT "/_meta"); { DIR *jd = opendir(junk); if (jd) { struct dirent *je; while ((je = readdir(jd))) { char jf[900]; snprintf(jf, sizeof jf, "%s/%s", junk, je->d_name); unlink(jf); } closedir(jd); rmdir(junk); } }
                    if (c == 0) { fd = open(MNT "/sce_sys/param.sfo", O_RDWR); c = fd < 0 || pwrite(fd, &acc, 8, 0x1B8) != 8 || pwrite(fd, &uid, 4, 0x660) != 4 ? -1 : 0; if (fd >= 0) close(fd); }
                    umount_sd();
                    if (c) { line("fail %s %s\n", slot, "copy failed - restore the backup"); continue; }
                    line("ok %s %s\n", slot, bk); ++done;
                }
            }
            closedir(d);
            if (!done && !err) { snprintf(errbuf, sizeof errbuf, "%s", !strcmp(op, "import") ? "no slot to import into (export first, or the slot does not exist on this console)" : "no slot could be exported"); err = errbuf; }
        }
    }
    if (g_res) {
        if (err && !done) fprintf(g_res, "error %s\n", err); else fprintf(g_res, "ok %d\n", done);
        fputs(g_lines, g_res); fclose(g_res);
        rename(ROOT "/result.txt.tmp", ROOT "/result.txt");
    }
    char m[160]; snprintf(m, sizeof m, "PS Play saves: %s %d slot(s)%s", op, done, err && !done ? " - failed" : "");
    notify(m);
    return 0;
}
