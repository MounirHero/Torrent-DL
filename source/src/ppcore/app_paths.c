/*
 * PS Play Native GL v7.18 - asset dell'app leggibili da tutto il codice.
 *
 * Log console v7.15-v7.17: le letture di PS Play in /app0/assets (fopen, access, opendir)
 * falliscono, mentre il kit legge i suoi file di /app0 (font, audio) con ::open e funzionano.
 * Effetti: icone fornite mai mostrate, shop senza cataloghi ("cataloghi integrati: 0"),
 * DB dei cheat mai estratto.
 *
 * Soluzione:
 *  1. all'avvio gli asset elencati in assets/manifest.txt (generato dalla build, perche' sulla
 *     console le cartelle di /app0 non si possono elencare) vengono copiati con open/read in
 *     <root>/appassets, solo se la dimensione e' cambiata. Piccoli subito, grandi
 *     (cheats_db.zip, ps5sx2/) su un thread.
 *  2. fopen/access/opendir/stat sono avvolti dal linker (--wrap, tools/build.sh): un percorso
 *     /app0/assets/... diventa la copia in <root>/appassets se esiste. Vale per tutto il
 *     codice statico dell'app, moduli dell'ELF compresi.
 *  3. diagnostica nel log: open contro fopen sullo stesso file di /app0.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <dirent.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include "psplay/zlib/zlib.h"
#include "../emu/psx2/deps/libchdr/deps/lzma-26.02/include/LzmaDec.h" /* v9.78: the Windows kit's files */

static void *lz_alloc(ISzAllocPtr p, size_t size) { (void)p; return malloc(size); }
static void lz_free(ISzAllocPtr p, void *a) { (void)p; free(a); }
/* LZMA "alone": 5 bytes of properties, 8 of size (unknown here), the stream */
static int lzma_alone(unsigned char *dst, size_t dlen, const unsigned char *src, size_t slen)
{
    if (slen < 13) return 0;
    const ISzAlloc alloc = {lz_alloc, lz_free};
    SizeT out = dlen, in = slen - 13;
    ELzmaStatus status;
    const SRes r = LzmaDecode(dst, &out, src + 13, &in, src, LZMA_PROPS_SIZE, LZMA_FINISH_ANY, &status, &alloc);
    return r == SZ_OK && out == dlen;
}

typedef struct
{
    const char *name;
    const unsigned char *data;
    unsigned int csize;
    unsigned int size;
    unsigned int crc;
    int vol;  /* v9.78: 0 assets.pak, n wine-n.pak */
    int mode; /* v9.78: permission bits to restore (0 = default) */
    int codec; /* v9.78: 0 zlib or stored (csize == size), 2 LZMA "alone" (the Windows kit) */
} ppemb_entry;
extern const ppemb_entry g_ppemb[];
extern const int g_ppemb_count;

void pp_log_write(const char *tag, const char *func, const char *fmt, ...);
FILE *__real_fopen(const char *path, const char *mode);
int __real_access(const char *path, int mode);
DIR *__real_opendir(const char *path);
int __real_stat(const char *path, struct stat *st);

static char g_base[512];
static char g_src[512] = "/app0/assets";
static volatile int g_ready;

static const char *map_path(const char *p, char *buf, size_t cap)
{
    static const char kPrefix[] = "/app0/assets";
    const size_t n = sizeof(kPrefix) - 1;
    if (!g_ready || !p || strncmp(p, kPrefix, n) != 0 || (p[n] != '/' && p[n] != 0))
        return p;
    snprintf(buf, cap, "%s%s", g_base, p + n);
    struct stat st;
    return __real_stat(buf, &st) == 0 ? buf : p;
}

/* v9.54: open() too - audio and fonts are read with ::open, and /app0/assets no longer ships those files */
int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
    char b[1024];
    int mode = 0;
    if (flags & O_CREAT)
    {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return __real_open(map_path(path, b, sizeof(b)), flags, mode);
}
FILE *__wrap_fopen(const char *path, const char *mode)
{
    char b[1024];
    return __real_fopen(map_path(path, b, sizeof(b)), mode);
}
int __wrap_access(const char *path, int mode)
{
    char b[1024];
    return __real_access(map_path(path, b, sizeof(b)), mode);
}
DIR *__wrap_opendir(const char *path)
{
    char b[1024];
    return __real_opendir(map_path(path, b, sizeof(b)));
}
int __wrap_stat(const char *path, struct stat *st)
{
    char b[1024];
    return __real_stat(map_path(path, b, sizeof(b)), st);
}

int pp_mkdirs_for(const char *file)
{
    char d[1024];
    snprintf(d, sizeof(d), "%s", file);
    for (char *p = d + 1; *p; ++p)
        if (*p == '/')
        {
            *p = 0;
            mkdir(d, 0777);
            *p = '/';
        }
    return 0;
}
static void mkdirs_for(const char *file) { pp_mkdirs_for(file); }

/* copia con le chiamate di sistema (la via che funziona su /app0) */
static int copy_file(const char *src, const char *dst)
{
    const int in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.part", dst);
    mkdirs_for(dst);
    const int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0)
    {
        close(in);
        return -1;
    }
    char *buf = (char *)malloc(64 * 1024);
    int ok = buf != NULL;
    while (ok)
    {
        const ssize_t r = read(in, buf, 64 * 1024);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
        {
            ok = r == 0;
            break;
        }
        if (write(out, buf, (size_t)r) != r)
        {
            ok = 0;
            break;
        }
    }
    free(buf);
    close(in);
    close(out);
    if (!ok || rename(tmp, dst) != 0)
    {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int is_big(const char *rel, long long size)
{
    return size > (8LL << 20) || strncmp(rel, "ps5sx2/", 7) == 0 || strcmp(rel, "cheats_db.zip") == 0;
}

static char g_data_root[512] = "/data/ps_play"; // v1.005: the real data root (web panel reads config from here)
void ppapp_set_base(const char *data_root)
{
    snprintf(g_base, sizeof(g_base), "%s/appassets", data_root);
    snprintf(g_data_root, sizeof(g_data_root), "%s", data_root);
    mkdir(g_base, 0777);
}
/* v1.005: the data root (same as psplay::data_root); the web panel uses it so the PIN set on the console
 * (written via dp() -> data_root) is found instead of the fixed /data/ps_play. */
const char *ppdata_root(void) { return g_data_root[0] ? g_data_root : "/data/ps_play"; }

FILE *__real_fopen(const char *path, const char *mode);
/* v9.58: progress of the extraction (shown by the boot screen) */
volatile int g_ppemb_done = 0, g_ppemb_total = 0;
void ppapp_extract_progress(int *done, int *total) { *done = g_ppemb_done; *total = g_ppemb_total; }
/* v9.71: freshness by CRC. v9.54-v9.70 compared only the file SIZE: an asset rebuilt with the same size (ppbt.elf is 185200 bytes
 * in every version) was never replaced, so the console kept running the first, broken, Bluetooth helper. */
static void find_asset_source(void);
const char *ppapp_install_dir(void); /* b47: below */
/* v9.72: assets.pak sits next to the assets/ folder of the INSTALLATION. v9.59-v9.71 opened /app0/assets.pak only, but the console
 * runs the app from /data/homebrew/PSPL47000 (/app0 does not point there): the v9.71 log says "scritti 0, falliti 304".
 * Every asset added or changed since v9.59 - the Bluetooth helper included - never reached the console. */
static int g_pak_missing = 0; /* v1.005 b38: set when assets.pak is found nowhere */
/* b47: any pack of the installation (assets.pak, wine-N.pak, bootanim.pak) found the same way; found = its path */
static FILE *open_pack_ex(int vol, const char *fname, char *found, size_t fcap)
{
    char cand[8][600], name[32];
    int n = 0;
    if (fname) snprintf(name, sizeof(name), "%s", fname);
    else if (vol) snprintf(name, sizeof(name), "wine-%d.pak", vol); /* v9.78: the Windows kit's volumes */
    else snprintf(name, sizeof(name), "assets.pak");
    if (found && fcap) found[0] = 0;
    if (fname)
    {   /* b47: another thread (the boot animation) - the install folder from the executable, not g_src (shared state) */
        const char *idir = ppapp_install_dir();
        if (idir && idir[0]) snprintf(cand[n++], sizeof(cand[0]), "%s/%s", idir, name);
    }
    else find_asset_source(); /* g_src starts as "/app0/assets": always look for the real installation folder */
    if (!fname && g_src[0])
    {
        snprintf(cand[n], sizeof(cand[0]), "%s", g_src);
        char *sl = strrchr(cand[n], '/');
        if (sl)
        {
            snprintf(sl, sizeof(cand[0]) - (size_t)(sl - cand[n]), "/%s", name);
            ++n;
        }
    }
    snprintf(cand[n++], sizeof(cand[0]), "/app0/%s", name);
    snprintf(cand[n++], sizeof(cand[0]), "/data/homebrew/PSPL47000/%s", name);
    snprintf(cand[n++], sizeof(cand[0]), "/mnt/usb0/homebrew/PSPL47000/%s", name);
    snprintf(cand[n++], sizeof(cand[0]), "/mnt/usb0/PSPL47000/%s", name);
    snprintf(cand[n++], sizeof(cand[0]), "/data/PSPL47000/%s", name);
    for (int i = 0; i < n; ++i)
    {
        FILE *f = __real_fopen(cand[i], "rb");
        if (f)
        {
            pp_log_write("assets", __func__, "%s: %s", name, cand[i]);
            if (found && fcap) snprintf(found, fcap, "%s", cand[i]);
            return f;
        }
    }
    /* v1.005 b38: the build 36 logs - "/app0" held eboot.bin but no assets.pak / bootanim.pak and the install folder was
     * unknown, so all 600 assets failed and the old extracted copies stayed. Look in every homebrew folder that holds an
     * eboot.bin next to the pak (data and USB); a pak of another build is harmless: each file is CRC-checked. */
    {
        /* b39: also installed apps (/user/app/<ID>, /system_ex/app/<ID>) - build 38 found the pak in none of the homebrew
         * folders: the running PSPL47000 is likely an installed app whose eboot is updated by hand */
        {
            const char *const inst[] = {"/user/app/PSPL47000/", "/system_ex/app/PSPL47000/", "/user/app/LAPY47000/", "/system_ex/app/LAPY47000/", NULL};
            for (int i = 0; inst[i]; ++i)
            {
                char pk[300];
                snprintf(pk, sizeof pk, "%s%s", inst[i], name);
                FILE *f = __real_fopen(pk, "rb");
                if (f) { pp_log_write("assets", __func__, "%s: %s (installed app)", name, pk); if (found && fcap) snprintf(found, fcap, "%s", pk); return f; }
            }
            /* what /app0 really holds (a listing returns nothing on the console, but stat works) */
            const char *const probe[] = {"/app0/eboot.bin", "/app0/sce_sys/param.json", "/app0/assets.pak", "/app0/bootanim.pak", "/app0/helper", NULL};
            char seen[400] = ""; struct stat st;
            for (int i = 0; probe[i]; ++i) { strncat(seen, probe[i], sizeof seen - strlen(seen) - 1); strncat(seen, __real_stat(probe[i], &st) == 0 ? "=yes " : "=no ", sizeof seen - strlen(seen) - 1); }
            pp_log_write("assets", __func__, "/app0: %s", seen);
        }
        /* b39: + ShadowMountPlus mount points - the user runs the .ffpkg (LAPY47000): the image's files live under its mount */
        const char *const hb[] = {"/mnt/shadowmnt", "/mnt/shadowmount", "/data/homebrew", "/mnt/usb0/homebrew", "/mnt/usb1/homebrew",
                                  "/mnt/usb2/homebrew", "/mnt/usb3/homebrew", "/data", NULL};
        for (int r = 0; hb[r]; ++r)
        {
            DIR *d = opendir(hb[r]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL)
            {
                if (e->d_name[0] == '.') continue;
                char pk[700], eb[700];
                snprintf(pk, sizeof pk, "%s/%s/%s", hb[r], e->d_name, name);
                snprintf(eb, sizeof eb, "%s/%s/eboot.bin", hb[r], e->d_name);
                struct stat st;
                if (__real_stat(eb, &st) != 0 || __real_stat(pk, &st) != 0) continue;
                FILE *f = __real_fopen(pk, "rb");
                if (f) { closedir(d); pp_log_write("assets", __func__, "%s: %s (found by scanning %s)", name, pk, hb[r]); if (found && fcap) snprintf(found, fcap, "%s", pk); return f; }
            }
            closedir(d);
        }
    }
    {
        char tried[1200] = "";
        for (int i = 0; i < n; ++i) { strncat(tried, i ? ", " : "", sizeof tried - strlen(tried) - 1); strncat(tried, cand[i], sizeof tried - strlen(tried) - 1); }
        pp_log_write("assets", __func__, "%s non trovato (provati: %s; poi le cartelle homebrew; assets: %s)", name, tried, g_src[0] ? g_src : "?");
    }
    if (!vol && !fname) g_pak_missing = 1;
    return NULL;
}
static FILE *open_pak_vol(int vol) { return open_pack_ex(vol, NULL, NULL, 0); }
static FILE *open_pak(void) { return open_pak_vol(0); }
/* b47: the boot animation's pack, searched like assets.pak (before: a short fixed list, so an install that assets.pak
 * was found in by the b38/b39 search - installed app, ShadowMount image, another homebrew folder - had no animation).
 * 1 = found (path in out). Safe from any thread (no shared state besides the log). */
int ppapp_find_pack(const char *fname, char *out, size_t cap)
{
    FILE *f = open_pack_ex(0, fname, out, cap);
    if (!f) return 0;
    fclose(f);
    return out && out[0];
}
static void emb_manifest_add(char **buf, size_t *len, size_t *cap, const ppemb_entry *e)
{
    const size_t need = strlen(e->name) + 16;
    if (*len + need + 1 > *cap)
    {
        size_t ncap = *cap ? *cap * 2 : 8192;
        while (*len + need + 1 > ncap)
            ncap *= 2;
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb)
            return;
        *buf = nb;
        *cap = ncap;
    }
    *len += (size_t)snprintf(*buf + *len, *cap - *len, "%s\t%08x\n", e->name, e->crc);
}
/* v9.78: the Windows kit's progress (its own thread, its own CRC list) */
volatile int g_wine_done = 0, g_wine_total = 0, g_wine_state = 0; /* state: 0 idle, 1 running, 2 ready, 3 failures, 4 no kit */
void ppapp_wine_progress(int *done, int *total, int *state) { *done = g_wine_done; *total = g_wine_total; *state = g_wine_state; }
const char *ppapp_base(void) { return g_base; }
/* v1.005: the folder the app really runs from (where eboot.bin, assets.pak and bootanim.pak sit). /app0 does NOT point
 * there on the console (it runs from /data/homebrew/PSPL47000): derived from the executable's own path, like
 * find_asset_source(), without touching its shared state (safe from any thread). Empty string if unknown. */
const char *ppapp_install_dir(void)
{
    static char dir[512];
    if (dir[0]) return dir;
    char exe[512] = "";
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t len = sizeof(exe) - 1;
    if (sysctl(mib, 4, exe, &len, NULL, 0) == 0 && len > 0)
    {
        exe[len < sizeof(exe) ? len : sizeof(exe) - 1] = 0;
        char *sl = strrchr(exe, '/');
        if (sl) { *sl = 0; snprintf(dir, sizeof(dir), "%s", exe); }
    }
    return dir;
}
static int is_wine(const ppemb_entry *e) { return strncmp(e->name, "wine-kit/", 9) == 0; }
/* v7.19: asset incorporati nell'eboot -> <root>/appassets (solo se mancano o sono cambiati).
 * v9.78: part 0 = the app's assets (at the start, the boot screen waits), part 1 = the Windows kit (on a thread). */
static int g_pak_mismatch = 0; /* v1.005 b36: entries whose pak content does not match this eboot */
int ppapp_pak_mismatch(void) { return g_pak_mismatch; }
int ppapp_pak_missing(void) { return g_pak_missing; } /* v1.005 b38: assets.pak found nowhere */
static int extract_part(int part, char *index, size_t *ilen_out, int *failed_out)
{
    int written = 0, failed = 0;
    size_t ilen = 0;
    if (index) index[0] = 0;
    int total = 0;
    for (int i = 0; i < g_ppemb_count; ++i) total += is_wine(&g_ppemb[i]) == part;
    if (part) { g_wine_total = total; g_wine_done = 0; } else g_ppemb_total = total;
    int done = 0;
    char mpath[1100];
    snprintf(mpath, sizeof(mpath), part ? "%s/.ppemb_crc_wine" : "%s/.ppemb_crc2", g_base); /* v1.005 b36: crc2 = content-verified */
    char *oldm = NULL, *newm = NULL;
    size_t nlen = 0, ncap = 0;
    {
        FILE *mf = __real_fopen(mpath, "rb");
        if (mf)
        {
            fseek(mf, 0, SEEK_END);
            const long msz = ftell(mf);
            fseek(mf, 0, SEEK_SET);
            if (msz > 0 && msz < (4 << 20) && (oldm = (char *)malloc((size_t)msz + 2)) != NULL)
            {
                oldm[0] = '\n';
                const size_t got = fread(oldm + 1, 1, (size_t)msz, mf);
                oldm[got + 1] = 0;
            }
            fclose(mf);
        }
    }
    FILE *paks[64] = {0};
    int tried[64] = {0};
    for (int i = 0; i < g_ppemb_count; ++i)
    {
        const ppemb_entry *e = &g_ppemb[i];
        if (is_wine(e) != part) continue;
        if (part) g_wine_done = ++done; else g_ppemb_done = ++done;
        char dst[1100];
        snprintf(dst, sizeof(dst), "%s/%s", g_base, e->name);
        if (index && strncmp(e->name, "catalogs/", 9) == 0 && ilen + strlen(e->name) + 2 < 4096)
            ilen += (size_t)snprintf(index + ilen, 4096 - ilen, "%s\n", e->name + 9);
        struct stat st;
        char key[1200];
        snprintf(key, sizeof(key), "\n%s\t%08x\n", e->name, e->crc);
        if (__real_stat(dst, &st) == 0 && (unsigned long long)st.st_size == e->size && oldm && strstr(oldm, key))
        {
            emb_manifest_add(&newm, &nlen, &ncap, e);
            continue;
        }
        unsigned char *buf = (unsigned char *)malloc(e->size ? e->size : 1);
        if (!buf)
        {
            ++failed;
            pp_log_write("assets", __func__, "estrazione fallita (memoria): %s (%u byte)", e->name, e->size);
            continue;
        }
        uLongf out_len = e->size;
        int ok = 0;
        /* v9.59: read from /app0/assets.pak (data holds the offset) */
        unsigned char *src = (unsigned char *)malloc(e->csize ? e->csize : 1);
        const int vol = e->vol >= 0 && e->vol < 64 ? e->vol : 0;
        if (!paks[vol] && !tried[vol])
        {
            paks[vol] = open_pak_vol(vol);
            tried[vol] = 1;
        }
        FILE *pak = paks[vol];
        if (src && pak && fseeko(pak, (off_t)(uintptr_t)e->data, SEEK_SET) == 0 && fread(src, 1, e->csize, pak) == e->csize)
        {
            if (e->codec == 2)
                ok = lzma_alone(buf, e->size, src, e->csize);
            else if (e->csize == e->size)
            {
                memcpy(buf, src, e->size);
                ok = 1;
            }
            else
                ok = uncompress(buf, &out_len, src, e->csize) == Z_OK && out_len == e->size;
        }
        free(src);
        /* v1.005 (build 36): the table (in the eboot) and the pak (next to it) must come from the SAME build. With an
         * older assets.pak an offset can land on an older copy of the same file that still decompresses (the cheat
         * engine was re-extracted as its previous version that way) - so the content is checked against this eboot's
         * CRC and never written when it does not match. */
        int crc_bad = 0;
        if (ok && (unsigned int)crc32(0L, buf, e->size) != e->crc) { ok = 0; crc_bad = 1; ++g_pak_mismatch; }
        const int read_ok = ok || crc_bad; /* v9.72: tell a pak read failure from a write failure */
        if (ok)
        {
            char tmp[1110];
            snprintf(tmp, sizeof(tmp), "%s.part", dst);
            mkdirs_for(dst);
            const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            ok = fd >= 0 && write(fd, buf, e->size) == (ssize_t)e->size;
            if (fd >= 0)
                close(fd);
            if (ok && e->mode) chmod(tmp, (mode_t)e->mode); /* v9.78: the kit's executables keep 0755 */
            ok = ok && rename(tmp, dst) == 0;
            if (!ok)
                unlink(tmp);
        }
        free(buf);
        if (ok)
        {
            ++written;
            emb_manifest_add(&newm, &nlen, &ncap, e);
        }
        else
        {
            ++failed;
            pp_log_write("assets", __func__, "estrazione fallita (%s): %s",
                         crc_bad ? "contenuto diverso da questo eboot: assets.pak di un'altra build" : read_ok ? "scrittura" : "lettura del pak", e->name);
        }
    }
    for (int v = 0; v < 64; ++v)
        if (paks[v]) fclose(paks[v]);
    {
        const int mfd = open(mpath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (mfd >= 0)
        {
            if (newm && nlen)
                (void)write(mfd, newm, nlen);
            close(mfd);
        }
        free(newm);
        free(oldm);
    }
    if (ilen_out) *ilen_out = ilen;
    if (failed_out) *failed_out = failed;
    return written;
}
/* v1.005: files left in appassets by OLDER packages are never removed by the extraction, which only writes what the
 * current package has. In the folders the package fully owns, a stale file is not harmless: the avatar picker listed
 * the old crops of the same artwork next to the new ones (rows of "clones"), an old icon pack could shadow a new one.
 * Remove every file under <base>/<sub> that is not an entry of the current package. */
static int is_packaged(const char *rel)
{
    for (int i = 0; i < g_ppemb_count; ++i)
        if (g_ppemb[i].name && strcmp(g_ppemb[i].name, rel) == 0) return 1;
    return 0;
}
static int prune_dir(const char *abs, const char *rel, int depth)
{
    if (depth > 4) return 0;
    DIR *d = opendir(abs);
    if (!d) return 0;
    int removed = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL)
    {
        if (de->d_name[0] == '.') continue;
        char a[1100], r[600];
        snprintf(a, sizeof(a), "%s/%s", abs, de->d_name);
        snprintf(r, sizeof(r), "%s/%s", rel, de->d_name);
        struct stat st;
        if (stat(a, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))
        {
            removed += prune_dir(a, r, depth + 1);
            rmdir(a); /* only succeeds when it is now empty */
        }
        else if (!is_packaged(r) && unlink(a) == 0)
        {
            ++removed;
            pp_log_write("assets", __func__, "stale asset removed: %s", r);
        }
    }
    closedir(d);
    return removed;
}
static int prune_stale_assets(void)
{
    static const char *const kOwned[] = {"avatars", "sysicons", "inferno"};
    int removed = 0;
    for (unsigned k = 0; k < sizeof(kOwned) / sizeof(kOwned[0]); ++k)
    {
        /* never prune when the package carries nothing of that folder (an old/partial package must not wipe it) */
        char pre[64];
        snprintf(pre, sizeof(pre), "%s/", kOwned[k]);
        int has = 0;
        for (int i = 0; i < g_ppemb_count && !has; ++i) has = g_ppemb[i].name && strncmp(g_ppemb[i].name, pre, strlen(pre)) == 0;
        if (!has) continue;
        char abs[600];
        snprintf(abs, sizeof(abs), "%s/%s", g_base, kOwned[k]);
        removed += prune_dir(abs, kOwned[k], 0);
    }
    return removed;
}

int ppapp_extract_embedded(void)
{
    char index[4096];
    size_t ilen = 0;
    int failed = 0;
    const int written = extract_part(0, index, &ilen, &failed);
    /* indice dei cataloghi (sulla console le cartelle non si possono elencare) */
    char ipath[1100];
    snprintf(ipath, sizeof(ipath), "%s/catalogs/index.txt", g_base);
    mkdirs_for(ipath);
    const int fd = open(ipath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        write(fd, index, ilen);
        close(fd);
    }
    const int pruned = prune_stale_assets(); /* v1.005 */
    pp_log_write("assets", __func__, "asset incorporati: %d, scritti %d, falliti %d, obsoleti rimossi %d -> %s", g_ppemb_total,
                 written, failed, pruned, g_base);
    return written;
}
/* v9.78: the Windows kit -> <root>/appassets/wine-kit/<id>, on a thread after the start */
int ppapp_extract_wine(void)
{
    int has = 0;
    for (int i = 0; i < g_ppemb_count && !has; ++i) has = is_wine(&g_ppemb[i]);
    if (!has) { g_wine_state = 4; pp_log_write("assets", __func__, "nessun kit di Windows nel pacchetto"); return 0; }
    g_wine_state = 1;
    int failed = 0;
    const int written = extract_part(1, NULL, NULL, &failed);
    g_wine_state = failed ? 3 : 2;
    pp_log_write("assets", __func__, "kit di Windows: %d file, scritti %d, falliti %d -> %s/wine-kit", g_wine_total, written, failed, g_base);
    return written;
}

/* cartella degli asset dell'installazione: /app0/assets, cartella dell'eseguibile, posizioni comuni */
static void find_asset_source(void)
{
    char exe[512] = "", cand[16][512]; /* v8.32: 13 candidates now */
    int n = 0;
    snprintf(cand[n++], sizeof(cand[0]), "/app0/assets");
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t len = sizeof(exe) - 1;
    if (sysctl(mib, 4, exe, &len, NULL, 0) == 0 && len > 0)
    {
        exe[len < sizeof(exe) ? len : sizeof(exe) - 1] = 0;
        char *sl = strrchr(exe, '/');
        if (sl)
        {
            *sl = 0;
            snprintf(cand[n++], sizeof(cand[0]), "%s/assets", exe);
            *sl = '/';
        }
    }
    /* v8.32: the app is PSPL47000 now (only the old PPSA01475 folders were searched) */
    static const char *kCommon[] = {"/data/homebrew/PSPL47000/assets", "/mnt/usb0/homebrew/PSPL47000/assets",
                                    "/mnt/usb0/PSPL47000/assets", "/data/PSPL47000/assets",
                                    "/mnt/ext0/homebrew/PSPL47000/assets", "/mnt/usb1/homebrew/PSPL47000/assets",
                                    "/data/homebrew/PPSA01475/assets", "/mnt/usb0/homebrew/PPSA01475/assets",
                                    "/mnt/usb0/PPSA01475/assets", "/data/PPSA01475/assets",
                                    "/mnt/ext0/homebrew/PPSA01475/assets"};
    for (unsigned i = 0; i < sizeof(kCommon) / sizeof(kCommon[0]) && n < 16; ++i)
        snprintf(cand[n++], sizeof(cand[0]), "%s", kCommon[i]);
    for (int i = 0; i < n; ++i)
    {
        char m[600];
        snprintf(m, sizeof(m), "%s/manifest.txt", cand[i]);
        const int fd = open(m, O_RDONLY);
        if (fd >= 0)
        {
            close(fd);
            snprintf(g_src, sizeof(g_src), "%s", cand[i]);
            pp_log_write("assets", __func__, "asset dell'installazione in %s (eseguibile: %s)", g_src,
                         exe[0] ? exe : "?");
            return;
        }
    }
    pp_log_write("assets", __func__, "nessun manifest.txt trovato (eseguibile: %s): restano gli asset incorporati",
                 exe[0] ? exe : "?");
}

void ppapp_ready(void)
{
    g_ready = 1;
}

/* big = 0: asset piccoli (subito), 1: grandi (su un thread). Ritorna i file copiati, -1 se
 * il manifesto non e' leggibile. */
int ppapp_sync(int big)
{
    if (!big)
        find_asset_source();
    char kManifest[600];
    snprintf(kManifest, sizeof(kManifest), "%s/manifest.txt", g_src);
    if (!big)
    {
        /* diagnostica: la stessa lettura con open e con fopen */
        const int fd = open(kManifest, O_RDONLY);
        const int open_errno = fd < 0 ? errno : 0;
        if (fd >= 0)
            close(fd);
        FILE *f = __real_fopen(kManifest, "rb");
        const int fopen_errno = f ? 0 : errno;
        if (f)
            fclose(f);
        pp_log_write("assets", __func__, "%s: open %s (errno %d), fopen %s (errno %d)", g_src, fd >= 0 ? "ok" : "FALLITA",
                     open_errno, f ? "ok" : "FALLITA", fopen_errno);
    }
    const int fd = open(kManifest, O_RDONLY);
    if (fd < 0)
    {
        if (!big)
            pp_log_write("assets", __func__,
                         "manifest.txt assente in %s: uso gli asset incorporati nell'eboot", g_src);
        return -1;
    }
    char *text = NULL;
    size_t len = 0, cap = 0;
    for (;;)
    {
        if (len + 4096 + 1 > cap)
        {
            cap = cap ? cap * 2 : 65536;
            char *n = (char *)realloc(text, cap);
            if (!n)
                break;
            text = n;
        }
        const ssize_t r = read(fd, text + len, 4096);
        if (r <= 0)
            break;
        len += (size_t)r;
    }
    close(fd);
    if (!text)
        return -1;
    text[len] = 0;
    int copied = 0, failed = 0, total = 0;
    char *save = NULL;
    for (char *line = strtok_r(text, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save))
    {
        char *bar = strrchr(line, '|');
        if (!bar)
            continue;
        *bar = 0;
        const long long size = atoll(bar + 1);
        if (is_big(line, size) != big || strstr(line, ".."))
            continue;
        ++total;
        char src[1024], dst[1100];
        snprintf(src, sizeof(src), "%s/%s", g_src, line);
        snprintf(dst, sizeof(dst), "%s/%s", g_base, line);
        struct stat st;
        if (__real_stat(dst, &st) == 0 && (long long)st.st_size == size)
            continue;
        if (copy_file(src, dst) == 0)
            ++copied;
        else
            ++failed;
    }
    free(text);
    pp_log_write("assets", __func__, "%s: %d file nel manifesto, %d copiati, %d falliti -> %s",
                 big ? "asset grandi" : "asset", total, copied, failed, g_base);
    return copied;
}

/* v8.32: the install folder found at startup ("" when only the copy inside the executable exists) */
const char *pp_assets_src(void) { return g_src; }
