/*
 * pp_classics.c — PS Play v1.005 "PKG Matrix": PS1 / PS2 / PSP games as PS4 "Classics" app folders.
 * Same layout as PS-Classics-fPKG-Builder (SvenGDK), which drives Sony's emulators:
 *   PS1  <emu ps1hd>  + data/disc1.bin + data/disc1.cue + config-title.txt (--image="data/disc1.bin", --ps1-title-id)
 *   PS2  <emu ps2>    + image/disc01.iso + config-emu-ps4.txt (--ps2-title-id, gs/host options, --rom from the emu)
 *   PSP  <emu psphd>  + data/USER_L0.IMG (the ISO)
 *   all  sce_sys/param.sfo (PS4: APP_TYPE 1, CATEGORY gd, CONTENT_ID UP9000-<ID>_00-<16>, TITLE, TITLE_ID...)
 * The emulator template is the USER's (taken from a Classics title they own): PS Play ships none of Sony's files.
 * The app folder then becomes a PS4 fake package with pp_pkg_build (LibOrbisPkg port = orbis-pub-cmd img_create, the
 * disc added from where it is and zlib-compressed, like the GP4 pfs_compression="enable" of the original), or an app
 * folder in /data/homebrew.
 * Not done (yet): PS1 CDDA .toc (cue2toc), LibCrypt patch, PS2 per-game configs/patches, PSP EBOOT decryption.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pp_classics.h"
#include "pp_chd.h"

typedef unsigned long long u64;
static int rd(int fd, u64 off, void *b, u64 n) { u64 g = 0; while (g < n) { ssize_t r = pread(fd, (char *)b + g, n - g, (off_t)(off + g)); if (r <= 0) return 0; g += (u64)r; } return 1; }

/* ---------------------------------------------------------------- ISO9660 over 2048 / raw 2352 sectors */
struct iso { int fd; u64 ssz, data_off; pp_chd *chd; };   /* user data of sector n at n*ssz + data_off (2048 bytes) */
static int iso_rd(struct iso *s, u64 off, void *b, u64 n) { return s->chd ? pp_chd_read(s->chd, 1, off, b, (size_t)n) == 0 : rd(s->fd, off, b, n); }
static void iso_close(struct iso *s) { if (s->fd >= 0) close(s->fd); s->fd = -1; pp_chd_close(s->chd); s->chd = NULL; }
static int iso_open(struct iso *s, const char *path)
{
    s->chd = NULL;
    if (pp_chd_is_chd_path(path)) {   /* v1.005: CHD (chdman createcd / createdvd): its data track read as a 2048-byte ISO */
        char e[160]; unsigned char v[8];
        s->fd = -1; s->ssz = 2048; s->data_off = 0;
        if (!(s->chd = pp_chd_open(path, e, sizeof e))) return -1;
        if (iso_rd(s, 16 * 2048, v, 8) && v[0] == 1 && !memcmp(v + 1, "CD001", 5)) return 0;
        iso_close(s);
        return -1;
    }
    s->fd = open(path, O_RDONLY);
    if (s->fd < 0) return -1;
    const u64 cand[3][2] = {{2048, 0}, {2352, 24}, {2352, 16}};   /* ISO, raw mode2 form1, raw mode1 */
    for (int k = 0; k < 3; ++k) {
        unsigned char v[8];
        if (rd(s->fd, 16 * cand[k][0] + cand[k][1], v, 8) && v[0] == 1 && !memcmp(v + 1, "CD001", 5)) { s->ssz = cand[k][0]; s->data_off = cand[k][1]; return 0; }
    }
    close(s->fd); s->fd = -1;
    return -1;
}
static int iso_read(struct iso *s, uint32_t lba, u64 off, void *buf, u64 len)
{   /* reads len bytes of the extent starting at lba, from byte off */
    u64 done = 0;
    while (done < len) {
        const u64 o = off + done, sec = lba + o / 2048, so = o % 2048;
        u64 take = 2048 - so; if (take > len - done) take = len - done;
        if (!iso_rd(s, sec * s->ssz + s->data_off + so, (char *)buf + done, take)) return 0;
        done += take;
    }
    return 1;
}
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* finds "A/B/C" (case-insensitive, ";1" ignored) from the root; returns 1 + extent/size */
static int iso_find(struct iso *s, const char *path, uint32_t *lba, uint32_t *size)
{
    unsigned char pvd[2048];
    if (!iso_read(s, 16, 0, pvd, 2048)) return 0;
    uint32_t dl = le32(pvd + 156 + 2), ds = le32(pvd + 156 + 10);
    char comp[256]; const char *p = path;
    while (*p) {
        int n = 0; while (*p && *p != '/' && n < 255) comp[n++] = *p++;
        comp[n] = 0; if (*p == '/') ++p;
        if (ds > (16u << 20)) return 0;
        unsigned char *d = malloc(ds ? ds : 1);
        if (!d || !iso_read(s, dl, 0, d, ds)) { free(d); return 0; }
        int found = 0;
        for (uint32_t o = 0; o < ds;) {
            const unsigned len = d[o];
            if (len == 0) { o = (o / 2048 + 1) * 2048; continue; }   /* records never cross a sector */
            if (o + len > ds || len < 34) break;
            const unsigned nl = d[o + 32];
            char name[256]; unsigned k = 0;
            for (; k < nl && k < 255 && o + 33 + k < ds; ++k) { char c = (char)d[o + 33 + k]; if (c == ';') break; name[k] = c; }
            name[k] = 0;
            if (k && name[k - 1] == '.') name[k - 1] = 0;
            if (!strcasecmp(name, comp)) { dl = le32(d + o + 2); ds = le32(d + o + 10); found = 1; break; }
            o += len;
        }
        free(d);
        if (!found) return 0;
    }
    *lba = dl; *size = ds;
    return 1;
}
static char *iso_slurp(struct iso *s, const char *path, uint32_t max, uint32_t *size)
{
    uint32_t l, n;
    if (!iso_find(s, path, &l, &n) || n > max) return NULL;
    char *b = malloc(n + 1);
    if (!b || !iso_read(s, l, 0, b, n)) { free(b); return NULL; }
    b[n] = 0; if (size) *size = n;
    return b;
}

/* ---------------------------------------------------------------- param.sfo */
static int sfo_get(const unsigned char *b, uint32_t n, const char *key, char *out, int cap)
{
    out[0] = 0;
    if (n < 20 || memcmp(b, "\0PSF", 4)) return 0;
    const uint32_t kt = le32(b + 8), dt = le32(b + 12), cnt = le32(b + 16);
    for (uint32_t i = 0; i < cnt && 20 + 16 * i + 16 <= n; ++i) {
        const unsigned char *e = b + 20 + 16 * i;
        const uint32_t ko = (uint32_t)(e[0] | e[1] << 8), fmt = (uint32_t)(e[2] | e[3] << 8), len = le32(e + 4), dof = le32(e + 12);
        if (kt + ko >= n || strcmp((const char *)b + kt + ko, key)) continue;
        if (fmt == 0x0404 && dt + dof + 4 <= n) { snprintf(out, (size_t)cap, "%u", le32(b + dt + dof)); return 1; }
        if (dt + dof + len > n) return 0;
        int k = 0; for (; k < (int)len && k < cap - 1 && b[dt + dof + k]; ++k) out[k] = (char)b[dt + dof + k];
        out[k] = 0;
        return 1;
    }
    return 0;
}
struct sfov { const char *key; int is_int; const char *s; uint32_t i; uint32_t max; };
static int sfov_cmp(const void *a, const void *b) { return strcmp(((const struct sfov *)a)->key, ((const struct sfov *)b)->key); }
/* LibOrbisPkg's ParamSfo.Write: keys sorted, 16-byte index, key table, data table aligned to 4, each value padded to max */
int pp_sfo_write(const char *out_path, const char *title, const char *title_id, const char *content_id)
{
    struct sfov v[] = {
        {"APP_TYPE", 1, NULL, 1, 4}, {"APP_VER", 0, "01.00", 0, 8}, {"ATTRIBUTE", 1, NULL, 0, 4}, {"CATEGORY", 0, "gd", 0, 4},
        {"CONTENT_ID", 0, content_id, 0, 48}, {"DOWNLOAD_DATA_SIZE", 1, NULL, 0, 4}, {"FORMAT", 0, "obs", 0, 4},
        {"PARENTAL_LEVEL", 1, NULL, 5, 4}, {"SYSTEM_VER", 1, NULL, 0, 4}, {"TITLE", 0, title, 0, 128},
        {"TITLE_ID", 0, title_id, 0, 12}, {"VERSION", 0, "01.00", 0, 8}};
    const int n = (int)(sizeof v / sizeof v[0]);
    qsort(v, (size_t)n, sizeof v[0], sfov_cmp);
    const uint32_t kto = 0x14 + 0x10 * (uint32_t)n;
    uint32_t ks = 0, dsz = 0;
    for (int i = 0; i < n; ++i) { ks += (uint32_t)strlen(v[i].key) + 1; dsz += v[i].max; }
    uint32_t dto = kto + ks; if (dto % 4) dto += 4 - dto % 4;
    const uint32_t size = dto + dsz;
    unsigned char *b = calloc(1, size);
    if (!b) return -1;
    b[0] = 0; b[1] = 'P'; b[2] = 'S'; b[3] = 'F';
#define W32(o, x) do { uint32_t _x = (x); b[(o)] = (unsigned char)_x; b[(o) + 1] = (unsigned char)(_x >> 8); b[(o) + 2] = (unsigned char)(_x >> 16); b[(o) + 3] = (unsigned char)(_x >> 24); } while (0)
    W32(4, 0x101); W32(8, kto); W32(12, dto); W32(16, (uint32_t)n);
    uint32_t ko = 0, dof = 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t e = 0x14 + 0x10 * (uint32_t)i;
        const uint32_t fmt = v[i].is_int ? 0x0404 : 0x0204;
        uint32_t len = v[i].is_int ? 4 : (uint32_t)strlen(v[i].s ? v[i].s : "") + 1;
        if (len > v[i].max) len = v[i].max;
        b[e] = (unsigned char)ko; b[e + 1] = (unsigned char)(ko >> 8); b[e + 2] = (unsigned char)fmt; b[e + 3] = (unsigned char)(fmt >> 8);
        W32(e + 4, len); W32(e + 8, v[i].max); W32(e + 12, dof);
        memcpy(b + kto + ko, v[i].key, strlen(v[i].key) + 1);
        if (v[i].is_int) W32(dto + dof, v[i].i);
        else memcpy(b + dto + dof, v[i].s ? v[i].s : "", len - 1);
        ko += (uint32_t)strlen(v[i].key) + 1; dof += v[i].max;
    }
#undef W32
    FILE *f = fopen(out_path, "wb");
    if (!f) { free(b); return -1; }
    const int ok = fwrite(b, 1, size, f) == size;
    fclose(f); free(b);
    return ok ? 0 : -1;
}

/* ---------------------------------------------------------------- probe */
static void game_id_from_cnf(const char *cnf, char *out, int cap)
{   /* BOOT2 = cdrom0:\SLUS_215.89;1   or   BOOT = cdrom:\SCUS_944.26;1 */
    out[0] = 0;
    const char *p = strstr(cnf, "cdrom");
    if (!p) return;
    p = strchr(p, ':'); if (!p) return;
    ++p; while (*p == '\\' || *p == '/') ++p;
    int k = 0; while (*p && *p != ';' && *p != '\r' && *p != '\n' && *p != ' ' && k < cap - 1) out[k++] = *p++;
    out[k] = 0;
    char *last = NULL;   /* keep the file name only (BOOT2 = cdrom0:\\DIR\\SLUS_215.89;1) */
    for (char *q = out; *q; ++q) if (*q == '\\' || *q == '/') last = q;
    if (last) memmove(out, last + 1, strlen(last + 1) + 1);
}
int pp_classic_probe(const char *path, struct pp_classic_info *o, const char *icon_out)
{
    memset(o, 0, sizeof *o);
    struct stat st; if (stat(path, &st)) return -1;
    o->size = (u64)st.st_size;
    struct iso s;
    if (iso_open(&s, path)) return -1;
    uint32_t n = 0;
    char *sfo = iso_slurp(&s, "PSP_GAME/PARAM.SFO", 1u << 20, &n);
    if (sfo) {
        o->platform = PP_CL_PSP;
        sfo_get((unsigned char *)sfo, n, "TITLE", o->title, sizeof o->title);
        sfo_get((unsigned char *)sfo, n, "DISC_ID", o->game_id, sizeof o->game_id);
        free(sfo);
        uint32_t el, es; unsigned char m[4] = {0};
        if (iso_find(&s, "PSP_GAME/SYSDIR/EBOOT.BIN", &el, &es) && iso_read(&s, el, 0, m, 4)) o->encrypted = !memcmp(m, "~PSP", 4);
        if (icon_out && *icon_out) {
            uint32_t isz = 0; char *ic = iso_slurp(&s, "PSP_GAME/ICON0.PNG", 4u << 20, &isz);
            if (ic) { FILE *f = fopen(icon_out, "wb"); if (f) { fwrite(ic, 1, isz, f); fclose(f); } free(ic); }
        }
    } else {
        char *cnf = iso_slurp(&s, "SYSTEM.CNF", 64u << 10, &n);
        if (cnf) {
            game_id_from_cnf(cnf, o->game_id, sizeof o->game_id);
            o->platform = strstr(cnf, "BOOT2") ? PP_CL_PS2 : PP_CL_PS1;
            free(cnf);
        } else o->platform = s.ssz == 2352 || pp_chd_is_cd(s.chd) ? PP_CL_PS1 : PP_CL_UNKNOWN;
        if (o->platform == PP_CL_PS2 && s.ssz != 2048) o->platform = PP_CL_UNKNOWN;   /* raw PS2 images are not supported */
    }
    if (s.chd) {   /* the disc the emulator gets: PS1 the raw BIN of the data track, PS2 / PSP the ISO */
        const u64 bin = pp_chd_size(s.chd, 0);
        o->size = o->platform == PP_CL_PS1 && bin ? bin : pp_chd_size(s.chd, 1);
        if (o->platform == PP_CL_PS1 && !bin) o->platform = PP_CL_UNKNOWN;   /* cooked PS1 CHD: no BIN for the emulator */
    }
    const int was_chd = s.chd != NULL;
    iso_close(&s);
    if (o->platform == PP_CL_PS1 && !was_chd) {   /* the .cue next to the .bin */
        snprintf(o->cue, sizeof o->cue, "%s", path);
        char *dot = strrchr(o->cue, '.');
        if (dot) { strcpy(dot, ".cue"); if (stat(o->cue, &st)) { strcpy(dot, ".CUE"); if (stat(o->cue, &st)) o->cue[0] = 0; } }
        else o->cue[0] = 0;
    }
    return o->platform == PP_CL_UNKNOWN ? -1 : 0;
}

/* any file of a disc image ("PSP_GAME/PIC1.PNG"...) copied out; 0 ok */
int pp_classic_extract_file(const char *image, const char *inner, const char *out_path, unsigned max_size)
{
    struct iso s;
    if (iso_open(&s, image)) return -1;
    uint32_t n = 0;
    char *b = iso_slurp(&s, inner, max_size, &n);
    iso_close(&s);
    if (!b) return -1;
    FILE *f = fopen(out_path, "wb");
    const int ok = f && fwrite(b, 1, n, f) == n;
    if (f) fclose(f);
    free(b);
    return ok ? 0 : -1;
}
/* ---------------------------------------------------------------- build */
struct job { int (*progress)(void *, u64, u64); void *pctx; u64 done, total; int cancelled; };
static int copy_file(const char *src, const char *dst, struct job *j)
{
    int in = open(src, O_RDONLY); if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (out < 0) { close(in); return -1; }
    const u64 ch = 1u << 20; char *b = malloc(ch); int rc = b ? 0 : -1;
    for (ssize_t r; rc == 0 && (r = read(in, b, ch)) > 0;) {
        for (ssize_t w = 0; w < r;) { ssize_t k = write(out, b + w, (size_t)(r - w)); if (k <= 0) { rc = -1; break; } w += k; }
        j->done += (u64)r;
        if (j->progress && j->progress(j->pctx, j->done, j->total)) { j->cancelled = 1; rc = 1; }
    }
    free(b); close(in); if (close(out) != 0 && rc == 0) rc = -1;
    return rc;
}
struct chdp { struct job *j; u64 base; };
static int chd_prog(void *ctx, unsigned long long done, unsigned long long total)
{
    struct chdp *p = ctx; (void)total;
    p->j->done = p->base + done;
    if (p->j->progress && p->j->progress(p->j->pctx, p->j->done, p->j->total)) { p->j->cancelled = 1; return 1; }
    return 0;
}
static u64 disc_bytes(const struct pp_classic_opts *o)
{
    if (!pp_chd_is_chd_path(o->disc)) { struct stat st; return stat(o->disc, &st) ? 0 : (u64)st.st_size; }
    char e[160]; pp_chd *c = pp_chd_open(o->disc, e, sizeof e);
    const u64 n = c ? pp_chd_size(c, o->platform != PP_CL_PS1) : 0;
    pp_chd_close(c);
    return n;
}
static int copy_disc(const struct pp_classic_opts *o, const char *dst, struct job *j)
{   /* v1.005: a CHD is exported (PS1 raw BIN of the data track, PS2 / PSP ISO); anything else is copied */
    if (!pp_chd_is_chd_path(o->disc)) return copy_file(o->disc, dst, j);
    char e[160]; pp_chd *c = pp_chd_open(o->disc, e, sizeof e);
    if (!c) return -1;
    struct chdp cp = {j, j->done};
    const int rc = pp_chd_export(c, o->platform != PP_CL_PS1, dst, chd_prog, &cp, e, sizeof e);
    pp_chd_close(c);
    return rc;
}
static u64 tree_size(const char *dir)
{
    u64 t = 0; DIR *d = opendir(dir); if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st; if (stat(p, &st)) continue;
        t += S_ISDIR(st.st_mode) ? tree_size(p) : (u64)st.st_size;
    }
    closedir(d); return t;
}
static int copy_tree(const char *src, const char *dst, struct job *j)
{
    if (mkdir(dst, 0777) && access(dst, F_OK)) return -1;
    DIR *d = opendir(src); if (!d) return -1;
    int rc = 0;
    for (struct dirent *e; rc == 0 && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char s[2048], t[2048]; snprintf(s, sizeof s, "%s/%s", src, e->d_name); snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        struct stat st; if (stat(s, &st)) continue;
        rc = S_ISDIR(st.st_mode) ? copy_tree(s, t, j) : copy_file(s, t, j);
    }
    closedir(d); return rc;
}
static int write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    const int ok = fwrite(text, 1, strlen(text), f) == strlen(text);
    return fclose(f) == 0 && ok ? 0 : -1;
}
static void rm_tree(const char *p)
{
    struct stat st; if (lstat(p, &st)) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(p);
        if (d) { for (struct dirent *e; (e = readdir(d));) { if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue; char c[2048]; snprintf(c, sizeof c, "%s/%s", p, e->d_name); rm_tree(c); } closedir(d); }
        rmdir(p);
    } else unlink(p);
}
const char *pp_classic_disc_target(int platform)
{
    return platform == PP_CL_PS2 ? "image/disc01.iso" : platform == PP_CL_PSP ? "data/USER_L0.IMG" : "data/disc1.bin";
}
void pp_classic_content_id(int platform, const char *title_id, const char *game_id, char *out, int cap)
{   /* UP9000-<TITLE_ID>_00-<16 chars>: PS1/PSP <ID>PS1FPKG / <ID>PSPFPKG, PS2 the disc ID without separators + 0000001 */
    char tail[17];
    if (platform == PP_CL_PS2) {
        int k = 0;
        for (const char *p = game_id && *game_id ? game_id : title_id; *p && k < 9; ++p) if (isalnum((unsigned char)*p)) tail[k++] = (char)toupper((unsigned char)*p);
        while (k < 9) tail[k++] = '0';
        memcpy(tail + 9, "0000001", 8);   /* PS-Classics-fPKG-Builder: <SLUS21589> + "0000001" */
    } else snprintf(tail, sizeof tail, "%.9s%s", title_id, platform == PP_CL_PSP ? "PSPFPKG" : "PS1FPKG");
    snprintf(out, (size_t)cap, "UP9000-%.9s_00-%.16s", title_id, tail);
}
int pp_classic_build(const struct pp_classic_opts *o, int (*progress)(void *, u64, u64), void *pctx, char *err, int errcap)
{
    struct stat st;
    if (stat(o->out_dir, &st) == 0) { snprintf(err, (size_t)errcap, "%s already exists", o->out_dir); return -1; }
    char eb[2048]; snprintf(eb, sizeof eb, "%s/eboot.bin", o->template_dir);
    if (stat(eb, &st)) { snprintf(err, (size_t)errcap, "emulator template without eboot.bin: %s", o->template_dir); return -1; }
    if (stat(o->disc, &st)) { snprintf(err, (size_t)errcap, "disc image not found"); return -1; }
    struct job j = {progress, pctx, 0, tree_size(o->template_dir) + (o->skip_disc ? 0 : disc_bytes(o)), 0};
    char p[2048], q[2048];
    int rc = copy_tree(o->template_dir, o->out_dir, &j);
    if (rc) { snprintf(err, (size_t)errcap, rc == 1 ? "cancelled" : "copying the emulator template failed"); goto fail; }
    snprintf(p, sizeof p, "%s/sce_sys", o->out_dir); mkdir(p, 0777);
    char cid[64]; pp_classic_content_id(o->platform, o->title_id, o->game_id, cid, sizeof cid);
    snprintf(p, sizeof p, "%s/sce_sys/param.sfo", o->out_dir);
    if (pp_sfo_write(p, o->title, o->title_id, cid)) { snprintf(err, (size_t)errcap, "cannot write param.sfo"); rc = -1; goto fail; }
    if (o->icon && *o->icon) { snprintf(p, sizeof p, "%s/sce_sys/icon0.png", o->out_dir); struct job k = {0}; copy_file(o->icon, p, &k); }
    if (o->pic && *o->pic) { snprintf(p, sizeof p, "%s/sce_sys/pic0.png", o->out_dir); struct job k = {0}; copy_file(o->pic, p, &k); }
    if (o->platform == PP_CL_PS1) {
        snprintf(p, sizeof p, "%s/data", o->out_dir); mkdir(p, 0777);
        snprintf(p, sizeof p, "%s/data/disc1.bin", o->out_dir);
        if (!o->skip_disc && (rc = copy_disc(o, p, &j))) { snprintf(err, (size_t)errcap, rc == 1 ? "cancelled" : "copying the disc failed"); goto fail; }
        snprintf(p, sizeof p, "%s/data/disc1.cue", o->out_dir);
        if (o->cue && *o->cue) { struct job k = {0}; copy_file(o->cue, p, &k); }
        else write_text(p, "FILE \"disc1.bin\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n");
        snprintf(q, sizeof q, "--ps4-trophies=0\r\n--ps5-uds=0\r\n--trophies=0\r\n--image=\"data/disc1.bin\"\r\n--ps1-title-id=%s\r\n", o->title_id);
        snprintf(p, sizeof p, "%s/config-title.txt", o->out_dir);
        if (write_text(p, q)) { snprintf(err, (size_t)errcap, "cannot write config-title.txt"); rc = -1; goto fail; }
    } else if (o->platform == PP_CL_PS2) {
        snprintf(p, sizeof p, "%s/image", o->out_dir); mkdir(p, 0777);
        snprintf(p, sizeof p, "%s/image/disc01.iso", o->out_dir);
        if (!o->skip_disc && (rc = copy_disc(o, p, &j))) { snprintf(err, (size_t)errcap, rc == 1 ? "cancelled" : "copying the disc failed"); goto fail; }
        char gid[32]; int k = 0;   /* SLUS_215.89 -> SLUS-21589 */
        for (const char *c = o->game_id; *c && k < 30; ++c) { if (*c == '.') continue; gid[k++] = *c == '_' ? '-' : *c; }
        gid[k] = 0;
        snprintf(q, sizeof q, "--path-vmc=\"/tmp/vmc\"\r\n--config-local-lua=\"\"\r\n--ps2-title-id=%s\r\n--max-disc-num=1\r\n--gs-uprender=2x2\r\n"
                 "--gs-upscale=none\r\n--host-audio=1\r\n--rom=\"PS20220WD20050620.crack\"\r\n--verbose-cdvd-reads=0\r\n--host-display-mode=normal", gid);
        snprintf(p, sizeof p, "%s/config-emu-ps4.txt", o->out_dir);
        if (write_text(p, q)) { snprintf(err, (size_t)errcap, "cannot write config-emu-ps4.txt"); rc = -1; goto fail; }
    } else {
        snprintf(p, sizeof p, "%s/data", o->out_dir); mkdir(p, 0777);
        snprintf(p, sizeof p, "%s/data/USER_L0.IMG", o->out_dir);
        if (!o->skip_disc && (rc = copy_disc(o, p, &j))) { snprintf(err, (size_t)errcap, rc == 1 ? "cancelled" : "copying the disc failed"); goto fail; }
    }
    return 0;
fail:
    rm_tree(o->out_dir);
    return rc == 1 ? 1 : -1;
}
