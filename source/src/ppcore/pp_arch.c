/* PS PLAY 3.0 v76 — archivi via libarchive (zip/rar/7z/tar) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <archive.h>
#include <archive_entry.h>
#include "pp_arch.h"

int pp_arch_is_archive(const char *path)
{
    if (!path) return 0;
    const char *e = strrchr(path, '.');
    if (!e) return 0;
    e++;
    /* v9.84: everything libarchive reads in this build (formats and compressions) */
    static const char *const ext[] = {"zip", "zipx", "rar", "r00", "7z", "001", "tar", "gz", "tgz", "bz2", "tbz", "tbz2", "xz", "txz",
                                      "lzma", "tlz", "zst", "tzst", "z", "taz", "iso", "cab", "lzh", "lha", "cpio", "xar", "ar", "deb",
                                      "jar", "apk", "cbz", "cbr", "cb7", "cbt", "pkg_tar", 0};
    for (int i = 0; ext[i]; i++) if (!strcasecmp(e, ext[i])) return 1;
    return 0;
}

int pp_arch_list(const char *path, PpArchEntry *out, int max)
{
    if (!path || !out || max <= 0) return -1;
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, path, 10240) != ARCHIVE_OK) {
        archive_read_free(a);
        return -1;
    }
    struct archive_entry *e;
    int n = 0;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK && n < max) {
        PpArchEntry en;
        memset(&en, 0, sizeof(en));
        const char *p = archive_entry_pathname(e);
        if (!p) continue;
        snprintf(en.name, sizeof(en.name), "%s", p);
        en.size = (long)archive_entry_size(e);
        en.is_dir = (archive_entry_filetype(e) == AE_IFDIR);
        /* salta le directory vuote di intestazione */
        if (!en.name[0]) continue;
        out[n++] = en;
        archive_read_data_skip(a);
    }
    archive_read_free(a);
    return n;
}

static char g_arch_err[256] = "";
const char *pp_arch_last_error(void) { return g_arch_err[0] ? g_arch_err : "unknown"; }

/* estrai in dest_dir, opzionalmente una sola voce (entry==NULL = tutto) */
/* v101.66: dimensione totale (entry richiesta o tutto l'archivio) */
static long long arch_total_size(const char *arch, const char *entry)
{
    struct archive *a = archive_read_new();
    struct archive_entry *e;
    long long sum = 0;
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, arch, 10240) != ARCHIVE_OK) {
        archive_read_free(a); return 0;
    }
    while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
        if (entry && strcmp(archive_entry_pathname(e), entry)) {
            archive_read_data_skip(a);
            continue;
        }
        sum += (long long)archive_entry_size(e);
        if (entry) break;
        archive_read_data_skip(a);
    }
    archive_read_free(a);
    return sum;
}

/* v10.02: mkdir -p */
static void arch_mkdirs(const char *path)
{
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; ++p)
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    mkdir(tmp, 0777);
}
/* v10.02: a safe relative path inside the destination: no leading '/', no "..", no "./" pieces, '\\' -> '/' */
static int arch_safe_rel(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    const char *p = in;
    while (*p == '/' || *p == '\\') ++p;
    while (*p && o + 1 < cap)
    {
        const char *seg = p;
        while (*p && *p != '/' && *p != '\\') ++p;
        const size_t len = (size_t)(p - seg);
        if (len == 2 && seg[0] == '.' && seg[1] == '.') return 0;          /* climbing out: refused */
        if (!(len == 0 || (len == 1 && seg[0] == '.')))
        {
            if (o && o + 1 < cap) out[o++] = '/';
            for (size_t k = 0; k < len && o + 1 < cap; ++k) out[o++] = seg[k];
        }
        while (*p == '/' || *p == '\\') ++p;
    }
    out[o] = 0;
    return o > 0;
}

/* v10.02: the files are written here with plain stdio. archive_write_disk failed silently on the PS5 (its header step
 * returns WARN/FAILED for times/permissions the sandbox refuses, and the data was then skipped): the user got only the
 * "<name>_estratto" folder, empty. */
static int arch_extract(const char *arch, const char *entry, const char *dest_dir)
{
    extern volatile long long g_fm_op_done, g_fm_op_total, g_fm_op_start;
    extern volatile int g_fm_progress;
    extern char g_fm_op_cur[256];
    if (!arch || !dest_dir) return -1;
    {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        g_fm_op_start = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        g_fm_op_done = 0;
        g_fm_op_total = arch_total_size(arch, entry);
    }
    arch_mkdirs(dest_dir);
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, arch, 65536) != ARCHIVE_OK) {
        snprintf(g_arch_err, sizeof(g_arch_err), "%s", archive_error_string(a));
        archive_read_free(a);
        return -1;
    }
    static char buf[1 << 18];
    struct archive_entry *e;
    int files = 0, failed = 0, r;
    g_arch_err[0] = 0;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
        const char *p = archive_entry_pathname(e);
        if (!p) { archive_read_data_skip(a); continue; }
        if (entry && strcmp(p, entry) != 0) { archive_read_data_skip(a); continue; }
        char rel[900], full[1024];
        if (!arch_safe_rel(entry ? (strrchr(p, '/') ? strrchr(p, '/') + 1 : p) : p, rel, sizeof rel)) { archive_read_data_skip(a); continue; }
        snprintf(full, sizeof full, "%s/%s", dest_dir, rel);
        snprintf(g_fm_op_cur, 256, "%s", p);
        const int type = archive_entry_filetype(e);
        if (type == AE_IFDIR) { arch_mkdirs(full); archive_read_data_skip(a); continue; }
        if (type != AE_IFREG && type != 0) { archive_read_data_skip(a); continue; } /* links, devices: skipped */
        { char parent[1024]; snprintf(parent, sizeof parent, "%s", full); char *sl = strrchr(parent, '/'); if (sl && sl != parent) { *sl = 0; arch_mkdirs(parent); } }
        FILE *f = fopen(full, "wb");
        if (!f) { ++failed; snprintf(g_arch_err, sizeof g_arch_err, "cannot write %s", rel); archive_read_data_skip(a); continue; }
        la_ssize_t n;
        int bad = 0;
        while ((n = archive_read_data(a, buf, sizeof buf)) > 0) {
            if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { bad = 1; break; }
            g_fm_op_done += (long long)n;
            if (g_fm_op_total > 0) g_fm_progress = (int)(g_fm_op_done * 100 / g_fm_op_total);
        }
        fclose(f);
        if (n < 0 || bad) {
            ++failed;
            snprintf(g_arch_err, sizeof g_arch_err, "%s: %s", rel, n < 0 ? archive_error_string(a) : "write error (disk full?)");
            if (n == ARCHIVE_FATAL) break;
        }
        else ++files;
        if (entry) break;
    }
    if (r == ARCHIVE_FATAL && !g_arch_err[0]) snprintf(g_arch_err, sizeof g_arch_err, "%s", archive_error_string(a));
    g_fm_progress = 0;
    archive_read_free(a);
    if (files == 0 && !g_arch_err[0]) snprintf(g_arch_err, sizeof g_arch_err, "%s", "no file in the archive (or a password is needed)");
    return files > 0 ? 0 : -1;
}

int pp_arch_extract_here(const char *arch, const char *dest_dir)
{
    return arch_extract(arch, NULL, dest_dir);
}
int pp_arch_extract_entry(const char *arch, const char *entry, const char *dest_dir)
{
    return arch_extract(arch, entry, dest_dir);
}
