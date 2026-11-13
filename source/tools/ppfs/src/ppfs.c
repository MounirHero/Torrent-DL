/* ppfs - PS Play's resident file service (payload): long COPIES and ARCHIVE EXTRACTIONS that keep running after PS
 * Play is closed. Modelled on ppd (the background-music service): launched via elfldr :9021, one instance (flock),
 * driven by command files, reports progress in a state file, and shows PS5 system toast notifications.
 *
 * IPC  /data/ps_play/ppfs/:
 *   cmd      one command per write, deleted once read:
 *       extract <archive> <dest_dir>      extract an archive into a folder
 *       copy    <src> <dest>              copy a file (or a folder, recursively)
 *       cancel                            stop the current job
 *       quit                              exit the service
 *   state    written ~twice a second: "status|done|total|name"  (status: idle/working/done/error)
 *   ppfs.log rolling log
 *
 * Extraction uses libarchive (the same library PS Play's pp_arch.c uses), so every format PS Play reads is covered.
 * v1.005 - first version.
 */
#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <ps5/kernel.h> /* elevation, like the other payloads */

#define DIR_PPFS "/data/ps_play/ppfs"
#define VER "1"

typedef struct { char unused[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);
void sceKernelSetProcessName(const char *name);

/* ---- logging + notifications ---- */
static FILE *g_log;
static void plog(const char *fmt, ...)
{
    if (!g_log) g_log = fopen(DIR_PPFS "/ppfs.log", "a");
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
static void notify(const char *fmt, ...)
{
    notify_request_t r;
    memset(&r, 0, sizeof r);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r.message, sizeof r.message, fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

/* ---- shared job state ---- */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_quit = 0;
static volatile int g_cancel = 0;
static volatile long long g_done = 0, g_total = 0;
static char g_name[256] = "";       /* the file/archive being processed */
static char g_status[16] = "idle";  /* idle | working | done | error */

static void set_status(const char *s) { pthread_mutex_lock(&g_mx); snprintf(g_status, sizeof g_status, "%s", s); pthread_mutex_unlock(&g_mx); }
static void set_name(const char *s)   { pthread_mutex_lock(&g_mx); snprintf(g_name, sizeof g_name, "%s", s); pthread_mutex_unlock(&g_mx); }

static void write_state(void)
{
    FILE *f = fopen(DIR_PPFS "/state.tmp", "wb");
    if (!f) return;
    pthread_mutex_lock(&g_mx);
    fprintf(f, "%s|%lld|%lld|%s\n", g_status, g_done, g_total, g_name);
    pthread_mutex_unlock(&g_mx);
    fclose(f);
    rename(DIR_PPFS "/state.tmp", DIR_PPFS "/state");
}

/* ---- make the parent directories of a path ---- */
static void mkparents(const char *path)
{
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; ++p)
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
}

/* ---- a single file copy with progress ---- */
static int copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    if (!in) { plog("copy: cannot open %s (%s)", src, strerror(errno)); return -1; }
    mkparents(dst);
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); plog("copy: cannot create %s (%s)", dst, strerror(errno)); return -1; }
    struct stat st;
    if (stat(src, &st) == 0) { pthread_mutex_lock(&g_mx); g_total = st.st_size; g_done = 0; pthread_mutex_unlock(&g_mx); }
    static char buf[1 << 20];
    size_t n;
    int rc = 0;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
    {
        if (g_cancel) { rc = -2; break; }
        if (fwrite(buf, 1, n, out) != n) { rc = -1; plog("copy: write failed on %s", dst); break; }
        pthread_mutex_lock(&g_mx); g_done += (long long)n; pthread_mutex_unlock(&g_mx);
    }
    fclose(in);
    fclose(out);
    return rc;
}

/* ---- recursive copy (file or directory) ---- */
static int copy_recursive(const char *src, const char *dst)
{
    struct stat st;
    if (stat(src, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode))
    {
        mkdir(dst, 0777);
        DIR *d = opendir(src);
        if (!d) return -1;
        struct dirent *e;
        int rc = 0;
        while ((e = readdir(d)) && !g_cancel)
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char s2[1024], d2[1024];
            snprintf(s2, sizeof s2, "%s/%s", src, e->d_name);
            snprintf(d2, sizeof d2, "%s/%s", dst, e->d_name);
            if (copy_recursive(s2, d2) < 0) rc = -1;
        }
        closedir(d);
        return g_cancel ? -2 : rc;
    }
    return copy_file(src, dst);
}

/* ---- archive extraction via libarchive (same formats as PS Play) ---- */
static long long archive_total(const char *arch)
{
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, arch, 1 << 16) != ARCHIVE_OK) { archive_read_free(a); return 0; }
    struct archive_entry *e;
    long long total = 0;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK)
    {
        total += archive_entry_size(e);
        archive_read_data_skip(a);
    }
    archive_read_free(a);
    return total;
}

static int do_extract(const char *arch, const char *dest)
{
    pthread_mutex_lock(&g_mx); g_total = archive_total(arch); g_done = 0; pthread_mutex_unlock(&g_mx);
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, arch, 1 << 16) != ARCHIVE_OK)
    {
        plog("extract: cannot open %s: %s", arch, archive_error_string(a));
        archive_read_free(a);
        return -1;
    }
    mkdir(dest, 0777);
    struct archive_entry *e;
    int rc = 0;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK)
    {
        if (g_cancel) { rc = -2; break; }
        const char *name = archive_entry_pathname(e);
        if (!name || !name[0]) { archive_read_data_skip(a); continue; }
        char out[2048];
        snprintf(out, sizeof out, "%s/%s", dest, name);
        if (archive_entry_filetype(e) == AE_IFDIR) { mkdir(out, 0777); continue; }
        mkparents(out);
        FILE *f = fopen(out, "wb");
        if (!f) { plog("extract: cannot create %s", out); rc = -1; continue; }
        const void *block;
        size_t size;
        la_int64_t offset;
        int r;
        while ((r = archive_read_data_block(a, &block, &size, &offset)) == ARCHIVE_OK)
        {
            if (g_cancel) { rc = -2; break; }
            fwrite(block, 1, size, f);
            pthread_mutex_lock(&g_mx); g_done += (long long)size; pthread_mutex_unlock(&g_mx);
        }
        fclose(f);
        if (rc == -2) break;
    }
    archive_read_free(a);
    return rc;
}

/* ---- the worker: one job at a time ---- */
static char g_job[4096];
static volatile int g_have_job = 0;

static void *worker(void *arg)
{
    (void)arg;
    while (!g_quit)
    {
        if (!g_have_job) { usleep(100000); continue; }
        char job[4096];
        pthread_mutex_lock(&g_mx);
        snprintf(job, sizeof job, "%s", g_job);
        g_have_job = 0;
        pthread_mutex_unlock(&g_mx);
        g_cancel = 0;

        char verb[16], a1[1920], a2[1920];
        if (sscanf(job, "%15s %1919s %1919s", verb, a1, a2) < 2) continue;
        const char *base = strrchr(a1, '/'); base = base ? base + 1 : a1;
        set_name(base);
        set_status("working");

        int rc = 0;
        if (!strcmp(verb, "extract"))
        {
            plog("extract %s -> %s", a1, a2);
            notify("PS Play: extracting %s\nin the background", base);
            rc = do_extract(a1, a2);
        }
        else if (!strcmp(verb, "copy"))
        {
            plog("copy %s -> %s", a1, a2);
            notify("PS Play: copying %s\nin the background", base);
            rc = copy_recursive(a1, a2);
        }
        else { plog("unknown job: %s", job); continue; }

        if (rc == 0) { set_status("done"); notify("PS Play: %s complete\n%s", (!strcmp(verb, "extract") ? "extraction" : "copy"), base); }
        else if (rc == -2) { set_status("idle"); notify("PS Play: %s cancelled", (!strcmp(verb, "extract") ? "extraction" : "copy")); }
        else { set_status("error"); notify("PS Play: %s failed\n%s", (!strcmp(verb, "extract") ? "extraction" : "copy"), base); }
    }
    return NULL;
}

/* ---- command reader ---- */
static void handle_cmd(const char *c)
{
    plog("cmd: %s", c);
    if (!strncmp(c, "quit", 4)) { g_quit = 1; return; }
    if (!strncmp(c, "cancel", 6)) { g_cancel = 1; return; }
    if (!strncmp(c, "extract", 7) || !strncmp(c, "copy", 4))
    {
        pthread_mutex_lock(&g_mx);
        snprintf(g_job, sizeof g_job, "%s", c);
        g_have_job = 1;
        pthread_mutex_unlock(&g_mx);
    }
}

int main(void)
{
    sceKernelSetProcessName("psplay-ppfs");
    mkdir(DIR_PPFS, 0777);
    const int lock = open(DIR_PPFS "/lock", O_CREAT | O_RDWR, 0666);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) { plog("another ppfs is running - this copy exits"); return 0; }
    plog("ppfs " VER " started (pid %d)", getpid());

    /* v1.005: elevate so the service can read/write across /data, USB and the share, like the other payloads. */
    {
        uint8_t caps[16];
        memset(caps, 0xFF, sizeof caps);
        int a_rc = kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
        int c_rc = kernel_set_ucred_caps(getpid(), caps);
        kernel_set_ucred_uid(getpid(), 0);
        intptr_t root = kernel_get_root_vnode();
        if (root) kernel_set_proc_rootdir(getpid(), root);
        plog("elevated: uid=%d authid rc=%d caps rc=%d", (int)getuid(), a_rc, c_rc);
    }

    notify("PS Play: file service ready\ncopies and extractions keep running");

    pthread_t tw;
    pthread_create(&tw, NULL, worker, NULL);

    /* create the sentinel the app looks for */
    FILE *sf = fopen(DIR_PPFS "/state", "wb");
    if (sf) { fputs("idle|0|0|\n", sf); fclose(sf); }

    char line[4160];
    while (!g_quit)
    {
        FILE *cf = fopen(DIR_PPFS "/cmd", "rb");
        if (cf)
        {
            if (fgets(line, sizeof line, cf)) { line[strcspn(line, "\r\n")] = 0; handle_cmd(line); }
            fclose(cf);
            remove(DIR_PPFS "/cmd");
        }
        write_state();
        usleep(300000); /* ~3x a second */
    }

    g_quit = 1;
    pthread_join(tw, NULL);
    remove(DIR_PPFS "/state");
    plog("ppfs exiting");
    notify("PS Play: file service stopped");
    return 0;
}
