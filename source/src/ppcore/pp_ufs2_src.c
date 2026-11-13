/*
 * pp_ufs2_src.c — PS Play v1.005: the SOURCES of an image conversion, opened in layers.
 *   folder | exFAT image | UFS2 image (.ffpkg) | PFS image (.ffpfs/.ffpfsc, unsigned, not encrypted)
 *   and a PFS that wraps ONE exFAT or UFS2 image (MkPFS' default .ffpfsc): the inner image is read through the
 *   PFS file, decompressing only the PFSC blocks it touches.
 * Every reader works on a struct pp_bsrc, so any layer can sit on a file or inside another layer.
 * Outputs: a UFS2 .ffpkg (pp_ufs2_layout.c) or a plain folder. Optionally rewrites the title ID in param.json.
 * PFS layout (from MkPFS, GPL-3.0): header at 0 (version 1/2, magic 20130315, mode, block size, inode counts);
 * 0xA8-byte inodes from block 1; the "superroot" directory right after the inode blocks names "uroot", the
 * files' root; unsigned images store every payload contiguously from db[0]; compressed payloads are a PFSC
 * container (64 KiB logical blocks, u64 offset table; a block stored at full size is raw, else zlib).
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include "pp_ufs2.h"
#include "pp_x86flow.h"   /* v1.005: backport rules (capstone) */

/* v1.005: the PS5 libc has no memmem - a small local one (static: no clash with libtransmission's) */
static void *pp_memmem(const void *hay, size_t hl, const void *needle, size_t nl)
{
    if (nl == 0) return (void *)hay;
    if (hl < nl) return NULL;
    const unsigned char *h = (const unsigned char *)hay, *n = (const unsigned char *)needle;
    for (size_t i = 0; i + nl <= hl; ++i)
        if (h[i] == n[0] && memcmp(h + i, n, nl) == 0) return (void *)(h + i);
    return NULL;
}

typedef unsigned long long u64;

/* ------------------------------------------------------------------ tree */
struct tree {
    struct pp_u2node *n; int count, cap;
    char **path;          /* folder source: host path */
    u64 *xfirst, *xvdl;   /* exFAT: first cluster + valid data length; UFS2 / PFS: inode number in xfirst */
    unsigned char *xnofat;
};
static int tree_add(struct tree *t, const char *name, int parent, int is_dir, u64 size)
{
    if (t->count == t->cap) {
        int nc = t->cap ? t->cap * 2 : 256;
        void *a = realloc(t->n, sizeof *t->n * nc), *b = realloc(t->path, sizeof *t->path * nc),
             *c = realloc(t->xfirst, sizeof(u64) * nc), *d = realloc(t->xvdl, sizeof(u64) * nc), *e = realloc(t->xnofat, (size_t)nc);
        if (a) t->n = a;
        if (b) t->path = b;
        if (c) t->xfirst = c;
        if (d) t->xvdl = d;
        if (e) t->xnofat = e;
        if (!a || !b || !c || !d || !e) return -1;
        t->cap = nc;
    }
    int k = t->count++;
    memset(&t->n[k], 0, sizeof t->n[k]);
    t->n[k].name = strdup(name); t->n[k].parent = parent; t->n[k].is_dir = is_dir; t->n[k].size = size;
    t->path[k] = NULL; t->xfirst[k] = 0; t->xvdl[k] = 0; t->xnofat[k] = 0;
    return k;
}
static void tree_free(struct tree *t)
{
    for (int i = 0; i < t->count; ++i) { free((void *)t->n[i].name); free(t->path[i]); }
    free(t->n); free(t->path); free(t->xfirst); free(t->xvdl); free(t->xnofat);
    memset(t, 0, sizeof *t);
}
static int cmpstr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* folder: per directory, sorted; all children of a directory are added before descending (parents first) */
static int walk_dir(struct tree *t, const char *dir, int idx, int depth)
{
    if (depth > 64) return -1;
    DIR *d = opendir(dir); if (!d) return -1;
    char **names = NULL; int nn = 0, cap = 0; struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (nn == cap) { cap = cap ? cap * 2 : 32; char **nv = realloc(names, sizeof *names * cap); if (!nv) break; names = nv; }
        names[nn++] = strdup(e->d_name);
    }
    closedir(d);
    if (nn) qsort(names, (size_t)nn, sizeof *names, cmpstr);
    int *kids = malloc(sizeof(int) * (size_t)(nn + 1)), nk = 0, rc = 0;
    for (int i = 0; i < nn; ++i) {
        char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        struct stat st;
        if (stat(p, &st) == 0) {
            int k = -1;
            if (S_ISDIR(st.st_mode)) { k = tree_add(t, names[i], idx, 1, 0); if (k >= 0) kids[nk++] = k; }
            else if (S_ISREG(st.st_mode)) k = tree_add(t, names[i], idx, 0, (u64)st.st_size);
            if (k >= 0) t->path[k] = strdup(p); else if (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode)) rc = -1;
        }
        free(names[i]);
    }
    free(names);
    for (int i = 0; i < nk && rc == 0; ++i) rc = walk_dir(t, t->path[kids[i]], kids[i], depth + 1);
    free(kids);
    return rc;
}

/* ------------------------------------------------------------------ exFAT */
struct xfat {
    struct pp_bsrc src; int ok; u64 bps, spc, csize, fat_off, heap_off, nclusters, root;
};
static long long xf_pread(struct xfat *x, void *buf, u64 len, u64 off) { return x->src.read_at(x->src.ctx, off, buf, len); }
static int xf_open(struct xfat *x, const struct pp_bsrc *src)
{
    unsigned char bs[512];
    memset(x, 0, sizeof *x);
    x->src = *src;
    if (xf_pread(x, bs, 512, 0) != 512 || memcmp(bs + 3, "EXFAT   ", 8) != 0) return -1;
    x->bps = 1ull << bs[108]; x->spc = 1ull << bs[109]; x->csize = x->bps * x->spc;
    uint32_t v; memcpy(&v, bs + 80, 4); x->fat_off = v * x->bps;
    memcpy(&v, bs + 88, 4); x->heap_off = v * x->bps;
    memcpy(&v, bs + 92, 4); x->nclusters = v;
    memcpy(&v, bs + 96, 4); x->root = v;
    if (x->csize < 512 || x->csize > (32u << 20) || x->root < 2) return -1;
    x->ok = 1;
    return 0;
}
static u64 xf_next(struct xfat *x, u64 c)
{
    uint32_t v = 0xFFFFFFFF;
    if (xf_pread(x, &v, 4, x->fat_off + c * 4) != 4) return 0;
    return v;
}
static u64 xf_coff(struct xfat *x, u64 c) { return x->heap_off + (c - 2) * x->csize; }
/* reads a whole chain (directories), up to len bytes (0 = follow the FAT to its end) */
static unsigned char *xf_read_chain(struct xfat *x, u64 first, u64 len, int nofat, u64 *out_len)
{
    u64 cap = len ? len : x->csize, got = 0, c = first;
    unsigned char *b = malloc(cap ? cap : 1);
    if (!b) return NULL;
    for (u64 guard = 0; c >= 2 && c < x->nclusters + 2 && guard < (1ull << 26); ++guard) {
        if (!len && got + x->csize > cap) { cap *= 2; unsigned char *nb = realloc(b, cap); if (!nb) { free(b); return NULL; } b = nb; }
        u64 take = x->csize; if (len && got + take > len) take = len - got;
        if (xf_pread(x, b + got, take, xf_coff(x, c)) != (long long)take) { free(b); return NULL; }
        got += take;
        if (len && got >= len) break;
        c = nofat ? c + 1 : xf_next(x, c);
        if (!nofat && c >= 0xFFFFFFF7ull) break;
    }
    *out_len = got;
    return b;
}
static void utf16_to_utf8(const uint16_t *s, int n, char *out, int cap)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 4; ++i) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00); ++i; }
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else { out[o++] = (char)(0xF0 | (c >> 18)); out[o++] = (char)(0x80 | ((c >> 12) & 0x3F)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    out[o] = 0;
}
struct xent { char name[1024]; int dir; u64 first, size, vdl; int nofat; };
static int xent_cmp(const void *a, const void *b) { return strcmp(((const struct xent *)a)->name, ((const struct xent *)b)->name); }
static int walk_exfat(struct tree *t, struct xfat *x, u64 first, u64 len, int nofat, int idx, int depth)
{
    if (depth > 64) return -1;
    u64 dl = 0;
    unsigned char *d = xf_read_chain(x, first, len, nofat, &dl);
    if (!d) return -1;
    struct xent *ents = NULL; int ne = 0, cap = 0, rc = 0;
    for (u64 p = 0; p + 32 <= dl; p += 32) {
        const unsigned char type = d[p];
        if (type == 0x00) break;
        if (type != 0x85) continue;                      /* File entry; others are secondary or metadata */
        const int sec = d[p + 1]; uint16_t attr; memcpy(&attr, d + p + 4, 2);
        if (sec < 2 || p + 32ull * (sec + 1) > dl || d[p + 32] != 0xC0) continue;
        const unsigned char *st = d + p + 32;
        struct xent e; memset(&e, 0, sizeof e);
        e.dir = (attr & 0x10) != 0; e.nofat = (st[1] & 2) != 0;
        const int nlen = st[3];
        memcpy(&e.vdl, st + 8, 8); uint32_t fc; memcpy(&fc, st + 20, 4); e.first = fc; memcpy(&e.size, st + 24, 8);
        uint16_t nm[255]; int got = 0;
        for (int s = 2; s <= sec && got < nlen; ++s) {
            const unsigned char *fe = d + p + 32ull * s;
            if (fe[0] != 0xC1) break;
            for (int k = 0; k < 15 && got < nlen; ++k) memcpy(&nm[got++], fe + 2 + 2 * k, 2);
        }
        utf16_to_utf8(nm, got, e.name, sizeof e.name);
        if (!e.name[0] || strchr(e.name, '/')) continue;
        if (ne == cap) { cap = cap ? cap * 2 : 32; struct xent *nv = realloc(ents, sizeof *ents * cap); if (!nv) { rc = -1; break; } ents = nv; }
        ents[ne++] = e;
        p += 32ull * sec;
    }
    free(d);
    if (ne) qsort(ents, (size_t)ne, sizeof *ents, xent_cmp);
    int *kids = malloc(sizeof(int) * (size_t)(ne + 1)); int nk = 0;
    for (int i = 0; i < ne && rc == 0; ++i) {
        int k = tree_add(t, ents[i].name, idx, ents[i].dir, ents[i].dir ? 0 : ents[i].size);
        if (k < 0) { rc = -1; break; }
        t->xfirst[k] = ents[i].first; t->xvdl[k] = ents[i].dir ? ents[i].size : ents[i].vdl; t->xnofat[k] = (unsigned char)ents[i].nofat;
        if (ents[i].dir) kids[nk++] = k;
    }
    for (int i = 0; i < nk && rc == 0; ++i) {
        const int k = kids[i];
        rc = walk_exfat(t, x, t->xfirst[k], t->xvdl[k], t->xnofat[k], k, depth + 1);
    }
    free(kids); free(ents);
    return rc;
}

/* ------------------------------------------------------------------ byte sources */
struct fsrc { int fd; };
static long long fsrc_read(void *ctx, u64 off, void *buf, u64 len)
{
    struct fsrc *f = ctx; u64 got = 0;
    while (got < len) { ssize_t r = pread(f->fd, (char *)buf + got, len - got, (off_t)(off + got)); if (r <= 0) break; got += (u64)r; }
    return (long long)got;
}

/* ------------------------------------------------------------------ PFS (unsigned, not encrypted) */
#define PFS_MAGIC 20130315ull
#define PFS_ISZ 0xA8u
struct pfs {
    struct pp_bsrc src; u64 bs, ninodes, uroot; unsigned mode;
    unsigned char *itab;
    /* PFSC state of the inode being read */
    u64 c_ino, c_count, c_base, c_lbs, c_logical; u64 *c_off; long long c_idx; unsigned char *c_blk, *c_tmp;
};
static uint16_t rd16(const unsigned char *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t rd32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int64_t rd64(const unsigned char *p) { int64_t v; memcpy(&v, p, 8); return v; }
static const unsigned char *pfs_ino(struct pfs *p, u64 ino) { return ino < p->ninodes ? p->itab + ino * PFS_ISZ : NULL; }
static int pfs_is_dir(const unsigned char *in) { return (rd16(in) & 0x4000) != 0; }
static int pfs_is_comp(const unsigned char *in) { return (rd32(in + 4) & 1) != 0; }
static u64 pfs_lsize(const unsigned char *in) { return (u64)(pfs_is_comp(in) ? rd64(in + 0x10) : rd64(in + 8)); }
static u64 pfs_ssize(const unsigned char *in) { return (u64)(pfs_is_comp(in) ? rd64(in + 8) : rd64(in + 0x10)); }
static void pfs_close(struct pfs *p) { free(p->itab); free(p->c_off); free(p->c_blk); free(p->c_tmp); memset(p, 0, sizeof *p); }
static long long pfs_read(struct pfs *p, u64 ino, u64 off, void *buf, u64 len);

/* dirents: u32 inode, i32 type (2 file, 3 dir, 4 ".", 5 ".."), i32 name length, i32 record size; name at +16 */
typedef int (*pfs_dirent_cb)(void *ctx, const char *name, u64 ino, int type);
static int pfs_parse_dirents(const unsigned char *d, u64 len, pfs_dirent_cb cb, void *ctx)
{
    for (u64 o = 0; o + 16 <= len;) {
        const uint32_t ino = rd32(d + o); const int32_t type = (int32_t)rd32(d + o + 4), nl = (int32_t)rd32(d + o + 8), es = (int32_t)rd32(d + o + 12);
        if (!ino && !type && !nl && !es) break;
        if (es < 17 || es % 8 || nl < 0 || nl > es - 16 || o + (u64)es > len) return -1;
        char name[512]; const int n = nl < 511 ? nl : 511;
        memcpy(name, d + o + 16, (size_t)n); name[n] = 0;
        if (cb(ctx, name, ino, type)) return 1;
        o += (u64)es;
    }
    return 0;
}
static int find_uroot(void *ctx, const char *name, u64 ino, int type) { (void)type; if (!strcmp(name, "uroot")) { *(u64 *)ctx = ino; return 1; } return 0; }
static int pfs_open(struct pfs *p, const struct pp_bsrc *src, char *err, int errcap)
{
    memset(p, 0, sizeof *p); p->src = *src; p->c_ino = (u64)-1; p->c_idx = -1;
    unsigned char h[0x400];
    if (src->read_at(src->ctx, 0, h, sizeof h) != (long long)sizeof h) { snprintf(err, (size_t)errcap, "PFS: header unreadable"); return -1; }
    const int64_t ver = rd64(h), magic = rd64(h + 8);
    if ((ver != 1 && ver != 2) || (u64)magic != PFS_MAGIC) { snprintf(err, (size_t)errcap, "not a PFS image"); return -1; }
    p->mode = rd16(h + 0x1C); p->bs = rd32(h + 0x20);
    const u64 ninodes = (u64)rd64(h + 0x30), nib = (u64)rd64(h + 0x40);
    if (p->mode & 0x1) { snprintf(err, (size_t)errcap, "signed PFS images are not supported"); return -1; }
    if (p->mode & 0x4) { snprintf(err, (size_t)errcap, "encrypted PFS images are not supported"); return -1; }
    if (p->bs < 4096 || p->bs > (1u << 20) || ninodes == 0 || ninodes > 50000000ull || nib == 0) { snprintf(err, (size_t)errcap, "PFS: bad header"); return -1; }
    const u64 ipb = p->bs / PFS_ISZ;
    if (nib * ipb < ninodes) { snprintf(err, (size_t)errcap, "PFS: inode table too small"); return -1; }
    p->ninodes = ninodes;
    p->itab = malloc(ninodes * PFS_ISZ);
    unsigned char *blk = malloc(p->bs);
    if (!p->itab || !blk) { free(blk); snprintf(err, (size_t)errcap, "out of memory"); return -1; }
    u64 got = 0;
    for (u64 b = 0; b < nib && got < ninodes; ++b) {
        if (src->read_at(src->ctx, (1 + b) * p->bs, blk, p->bs) != (long long)p->bs) { free(blk); snprintf(err, (size_t)errcap, "PFS: inode table unreadable"); return -1; }
        for (u64 i = 0; i < ipb && got < ninodes; ++i, ++got) memcpy(p->itab + got * PFS_ISZ, blk + i * PFS_ISZ, PFS_ISZ);
    }
    /* superroot: the directory right after the inode blocks */
    if (src->read_at(src->ctx, (1 + nib) * p->bs, blk, p->bs) != (long long)p->bs) { free(blk); snprintf(err, (size_t)errcap, "PFS: superroot unreadable"); return -1; }
    p->uroot = (u64)-1;
    pfs_parse_dirents(blk, p->bs, find_uroot, &p->uroot);
    free(blk);
    if (p->uroot >= ninodes || !pfs_is_dir(pfs_ino(p, p->uroot))) { snprintf(err, (size_t)errcap, "PFS: no uroot directory"); return -1; }
    return 0;
}
/* the PFSC container of a compressed inode: header + u64 offset table */
static int pfsc_load(struct pfs *p, u64 ino)
{
    const unsigned char *in = pfs_ino(p, ino);
    free(p->c_off); p->c_off = NULL; p->c_ino = (u64)-1; p->c_idx = -1;
    unsigned char h[0x30];
    const u64 base = (u64)(uint32_t)rd32(in + 0x64) * p->bs;
    if (p->src.read_at(p->src.ctx, base, h, sizeof h) != (long long)sizeof h) return -1;
    const uint32_t magic = rd32(h), lbs = rd32(h + 12);
    const u64 offs_off = (u64)rd64(h + 0x18), logical = (u64)rd64(h + 0x28);
    if (magic != 0x43534650u || lbs < 4096 || lbs > (1u << 20) || logical % lbs) return -1;
    const u64 count = logical / lbs;
    p->c_off = malloc((count + 1) * 8);
    if (!p->c_off) return -1;
    if (p->src.read_at(p->src.ctx, base + offs_off, p->c_off, (count + 1) * 8) != (long long)((count + 1) * 8)) return -1;
    for (u64 i = 0; i < count; ++i) if (p->c_off[i + 1] < p->c_off[i] || p->c_off[i + 1] - p->c_off[i] > lbs) return -1;
    if (p->c_off[count] > pfs_ssize(in)) return -1;
    if (p->c_lbs != lbs) { free(p->c_blk); free(p->c_tmp); p->c_blk = malloc(lbs); p->c_tmp = malloc(lbs); p->c_lbs = lbs; }
    if (!p->c_blk || !p->c_tmp) return -1;
    p->c_ino = ino; p->c_count = count; p->c_base = base; p->c_logical = logical;
    return 0;
}
static int pfsc_block(struct pfs *p, u64 idx)
{
    if ((long long)idx == p->c_idx) return 0;
    if (idx >= p->c_count) return -1;
    const u64 st = p->c_off[idx + 1] - p->c_off[idx];
    if (p->src.read_at(p->src.ctx, p->c_base + p->c_off[idx], st == p->c_lbs ? p->c_blk : p->c_tmp, st) != (long long)st) return -1;
    if (st < p->c_lbs) {
        uLongf out = (uLongf)p->c_lbs;
        if (uncompress(p->c_blk, &out, p->c_tmp, (uLong)st) != Z_OK || out != p->c_lbs) return -1;
    }
    p->c_idx = (long long)idx;
    return 0;
}
static long long pfs_read(struct pfs *p, u64 ino, u64 off, void *buf, u64 len)
{
    const unsigned char *in = pfs_ino(p, ino);
    if (!in) return -1;
    const u64 size = pfs_lsize(in);
    if (off >= size) return 0;
    if (off + len > size) len = size - off;
    if (!pfs_is_comp(in))
        return p->src.read_at(p->src.ctx, (u64)(uint32_t)rd32(in + 0x64) * p->bs + off, buf, len);
    if (p->c_ino != ino && pfsc_load(p, ino)) return -1;
    u64 done = 0;
    while (done < len) {
        const u64 o = off + done, bi = o / p->c_lbs, bo = o % p->c_lbs;
        u64 take = p->c_lbs - bo; if (take > len - done) take = len - done;
        if (pfsc_block(p, bi)) return -1;
        memcpy((char *)buf + done, p->c_blk + bo, take);
        done += take;
    }
    return (long long)len;
}
/* a file inside the PFS as a byte source (the wrapped exFAT / UFS2 image) */
struct pfsfile { struct pfs *p; u64 ino; };
static long long pfsfile_read(void *ctx, u64 off, void *buf, u64 len) { struct pfsfile *f = ctx; return pfs_read(f->p, f->ino, off, buf, len); }

struct pent { char name[512]; u64 ino, size; int dir; };
struct pents { struct pent *v; int n, cap; };
static int pents_add(struct pents *e, const char *name, u64 ino, int dir, u64 size)
{
    if (e->n == e->cap) { int nc = e->cap ? e->cap * 2 : 32; struct pent *nv = realloc(e->v, sizeof *nv * (size_t)nc); if (!nv) return -1; e->v = nv; e->cap = nc; }
    snprintf(e->v[e->n].name, sizeof e->v[e->n].name, "%s", name); e->v[e->n].ino = ino; e->v[e->n].dir = dir; e->v[e->n].size = size; e->n++;
    return 0;
}
static int pent_cmp(const void *a, const void *b) { return strcmp(((const struct pent *)a)->name, ((const struct pent *)b)->name); }
static int pfs_collect(void *ctx, const char *name, u64 ino, int type)
{
    if (type != 2 && type != 3) return 0;
    return pents_add(ctx, name, ino, type == 3, 0) ? 1 : 0;
}
static int pfs_list(struct pfs *p, u64 dir, struct pents *out)
{
    const unsigned char *in = pfs_ino(p, dir);
    if (!in || !pfs_is_dir(in)) return -1;
    const u64 n = pfs_lsize(in);
    if (n > (64ull << 20)) return -1;
    unsigned char *d = malloc(n ? n : 1);
    if (!d) return -1;
    int rc = pfs_read(p, dir, 0, d, n) == (long long)n ? pfs_parse_dirents(d, n, pfs_collect, out) : -1;
    free(d);
    return rc < 0 ? -1 : 0;
}
static int walk_pfs(struct tree *t, struct pfs *p, u64 dir, int idx, int depth)
{
    if (depth > 64) return -1;
    struct pents e = {0};
    if (pfs_list(p, dir, &e)) { free(e.v); return -1; }
    if (e.n) qsort(e.v, (size_t)e.n, sizeof *e.v, pent_cmp);
    int rc = 0, *kids = malloc(sizeof(int) * (size_t)(e.n + 1)), nk = 0;
    for (int i = 0; i < e.n && rc == 0; ++i) {
        const unsigned char *in = pfs_ino(p, e.v[i].ino);
        if (!in) { rc = -1; break; }
        int k = tree_add(t, e.v[i].name, idx, e.v[i].dir, e.v[i].dir ? 0 : pfs_lsize(in));
        if (k < 0) { rc = -1; break; }
        t->xfirst[k] = e.v[i].ino;
        if (e.v[i].dir) kids[nk++] = k;
    }
    for (int i = 0; i < nk && rc == 0; ++i) rc = walk_pfs(t, p, t->xfirst[kids[i]], kids[i], depth + 1);
    free(kids); free(e.v);
    return rc;
}

/* ------------------------------------------------------------------ UFS2 tree */
static int ufs_collect(void *ctx, const char *name, unsigned ino, int is_dir, unsigned long long size)
{ return pents_add(ctx, name, ino, is_dir, size) ? 1 : 0; }
static int walk_ufs(struct tree *t, struct pp_ufs2_rd *r, unsigned dir, int idx, int depth)
{
    if (depth > 64) return -1;
    struct pents e = {0};
    if (pp_ufs2_list(r, dir, ufs_collect, &e)) { free(e.v); return -1; }
    if (e.n) qsort(e.v, (size_t)e.n, sizeof *e.v, pent_cmp);
    int rc = 0, *kids = malloc(sizeof(int) * (size_t)(e.n + 1)), nk = 0;
    for (int i = 0; i < e.n && rc == 0; ++i) {
        int k = tree_add(t, e.v[i].name, idx, e.v[i].dir, e.v[i].dir ? 0 : e.v[i].size);
        if (k < 0) { rc = -1; break; }
        t->xfirst[k] = e.v[i].ino;
        if (e.v[i].dir) kids[nk++] = k;
    }
    for (int i = 0; i < nk && rc == 0; ++i) rc = walk_ufs(t, r, (unsigned)t->xfirst[kids[i]], kids[i], depth + 1);
    free(kids); free(e.v);
    return rc;
}

/* ------------------------------------------------------------------ layered source */
struct bctx {
    struct tree t; int kind;                  /* PP_IMG_* */
    struct fsrc file; struct pp_bsrc fsrcb;  /* the file on disk */
    struct pfs pfs; struct pfsfile inner; struct pp_bsrc innerb;
    struct xfat x; struct pp_ufs2_rd *ufs;
    int out;
    int cur_node, cur_fd;                     /* folder: the open source file */
    u64 *chain; u64 chain_len; int chain_node; /* exFAT: clusters of the current file */
    int ovr_node; char *ovr; u64 ovr_len;     /* param.json replacement */
    struct bp_patch *bp; int bp_n;            /* v1.005 backport: patches (up to 16 bytes) applied as the data is read */
    int *bp_first, *bp_cnt, bp_nodes;         /* per node: first patch and count (bp sorted by node); nodes at plan time */
    int inj_first;                            /* v1.005: nodes >= this are host files added to the tree (fakelibs); 0 none */
    char (*chosen)[128]; int nchosen;         /* v1.005: fakelib/ files the user's backport put there (lowered like the game) */
    int wwise;                                /* v1.005: the game has an ak*.prx module (wwise-71 applies) */
    int (*progress)(void *, u64, u64); void *pctx;
    /* v1.005 b39 (pp_ffpkg_create only; NULL elsewhere = unchanged): the builder works in 64 KB blocks, read + write +
     * progress each - a PS2 game was built at ~3.6 MB/s and the UI lagged. A write-behind buffer joins CONTIGUOUS writes
     * (any other write flushes it first, so the bytes land in the same order), a read-ahead buffer serves the source file
     * in 8 MB reads, and the progress callback runs at most every 4 MB. */
    unsigned char *wb; u64 wb_off, wb_len, wb_cap;
    unsigned char *rb; int rb_node; u64 rb_off, rb_len, rb_cap;
    u64 prog_last;
};
static int raw_write(int fd, u64 off, const unsigned char *p, u64 len)
{
    while (len) { ssize_t w = pwrite(fd, p, len, (off_t)off); if (w <= 0) return -1; p += w; off += (u64)w; len -= (u64)w; }
    return 0;
}
static int wb_flush(struct bctx *b)
{
    if (!b->wb || !b->wb_len) return 0;
    const int rc = raw_write(b->out, b->wb_off, b->wb, b->wb_len);
    b->wb_len = 0;
    return rc;
}
static int cb_write(void *ctx, u64 off, const void *buf, u64 len)
{
    struct bctx *b = ctx;
    const unsigned char *p = buf;
    if (b->wb)
    {
        if (b->wb_len && off == b->wb_off + b->wb_len && b->wb_len + len <= b->wb_cap) { memcpy(b->wb + b->wb_len, p, len); b->wb_len += len; return 0; }
        if (wb_flush(b)) return -1;   /* not contiguous (or full): what is pending goes first, the order never changes */
        if (len <= b->wb_cap) { b->wb_off = off; memcpy(b->wb, p, len); b->wb_len = len; return 0; }
    }
    return raw_write(b->out, off, p, len);
}
static long long read_exfat_file(struct bctx *b, int node, u64 off, void *buf, u64 len)
{
    struct xfat *x = &b->x;
    const u64 vdl = b->t.xvdl[node];
    if (b->chain_node != node) {   /* cluster list of this file, built once */
        free(b->chain); b->chain = NULL; b->chain_len = 0; b->chain_node = node;
        const u64 n = (b->t.n[node].size + x->csize - 1) / x->csize;
        if (n) {
            b->chain = malloc(sizeof(u64) * n); if (!b->chain) return -1;
            u64 c = b->t.xfirst[node];
            for (u64 i = 0; i < n; ++i) {
                if (c < 2 || c >= x->nclusters + 2) return -1;
                b->chain[i] = c;
                c = b->t.xnofat[node] ? c + 1 : xf_next(x, c);
            }
            b->chain_len = n;
        }
    }
    u64 done = 0;
    while (done < len) {
        const u64 o = off + done, ci = o / x->csize, co = o % x->csize;
        u64 take = x->csize - co; if (take > len - done) take = len - done;
        if (o >= vdl) memset((char *)buf + done, 0, take);                 /* past the valid data length: zeros */
        else {
            if (o + take > vdl) take = vdl - o;
            if (ci >= b->chain_len || xf_pread(x, (char *)buf + done, take, xf_coff(x, b->chain[ci]) + co) != (long long)take) return -1;
        }
        done += take;
    }
    return (long long)len;
}
struct bp_patch { int node; u64 off; unsigned char v[16]; int n; };
static long long cb_read_raw(void *ctx, int node, u64 off, void *buf, u64 len);
/* v1.005: the backport patches of this node that fall inside [off, off+len) are applied to what was just read */
static long long cb_read(void *ctx, int node, u64 off, void *buf, u64 len)
{
    struct bctx *b = ctx;
    const long long r = cb_read_raw(ctx, node, off, buf, len);
    if (r <= 0 || !b->bp_n || node < 0 || node >= b->bp_nodes || !b->bp_cnt || !b->bp_cnt[node]) return r;
    for (int i = b->bp_first[node], e = i + b->bp_cnt[node]; i < e; ++i)
        for (int k = 0; k < b->bp[i].n; ++k) {
            const u64 at = b->bp[i].off + (u64)k;
            if (at >= off && at < off + (u64)r) ((unsigned char *)buf)[at - off] = b->bp[i].v[k];
        }
    return r;
}
static long long cb_read_raw(void *ctx, int node, u64 off, void *buf, u64 len)
{
    struct bctx *b = ctx;
    if (node == b->ovr_node) { if (off + len > b->ovr_len) return -1; memcpy(buf, b->ovr + off, len); return (long long)len; }
    if (!(b->inj_first > 0 && node >= b->inj_first)) switch (b->kind) {   /* added host files read like a folder's */
    case PP_IMG_EXFAT: case PP_IMG_PFS_EXFAT: return read_exfat_file(b, node, off, buf, len);
    case PP_IMG_UFS2: case PP_IMG_PFS_UFS2: return pp_ufs2_read(b->ufs, (unsigned)b->t.xfirst[node], off, buf, len);
    case PP_IMG_PFS: return pfs_read(&b->pfs, b->t.xfirst[node], off, buf, len);
    default: break;
    }
    if (b->cur_node != node) {
        if (b->cur_fd >= 0) close(b->cur_fd);
        b->cur_fd = open(b->t.path[node], O_RDONLY); b->cur_node = node;
        if (b->cur_fd < 0) return -1;
    }
    if (b->rb && len <= b->rb_cap)   /* v1.005 b39: serve the 64 KB block from an 8 MB read */
    {
        if (!(b->rb_node == node && off >= b->rb_off && off + len <= b->rb_off + b->rb_len))
        {
            u64 g = 0;
            while (g < b->rb_cap) { ssize_t r = pread(b->cur_fd, b->rb + g, b->rb_cap - g, (off_t)(off + g)); if (r <= 0) break; g += (u64)r; }
            b->rb_node = node; b->rb_off = off; b->rb_len = g;
            if (g < len) { memcpy(buf, b->rb, g); return (long long)g; }
        }
        memcpy(buf, b->rb + (off - b->rb_off), len);
        return (long long)len;
    }
    u64 got = 0;
    while (got < len) { ssize_t r = pread(b->cur_fd, (char *)buf + got, len - got, (off_t)(off + got)); if (r <= 0) break; got += (u64)r; }
    return (long long)got;
}
static int cb_progress(void *ctx, u64 done, u64 total)
{
    struct bctx *b = ctx;
    if (!b->progress) return 0;
    if (b->wb && done < total && done - b->prog_last < (4ull << 20)) return 0;   /* v1.005 b39: every 4 MB, not every block */
    b->prog_last = done;
    return b->progress(b->pctx, done, total);
}

/* what a byte source holds: exFAT, UFS2 or PFS (by content, never by name) */
static int detect(const struct pp_bsrc *s)
{
    unsigned char h[16] = {0}; int32_t magic = 0;
    if (s->read_at(s->ctx, 0, h, 16) == 16) {
        if (!memcmp(h + 3, "EXFAT   ", 8)) return PP_IMG_EXFAT;
        int64_t v0, v1; memcpy(&v0, h, 8); memcpy(&v1, h + 8, 8);
        if ((v0 == 1 || v0 == 2) && (u64)v1 == PFS_MAGIC) return PP_IMG_PFS;
    }
    if (s->read_at(s->ctx, 65536 + 1372, &magic, 4) == 4 && magic == 0x19540119) return PP_IMG_UFS2;
    return PP_IMG_UNKNOWN;
}
/* opens src in layers and loads its tree */
static int load(struct bctx *b, const char *src, char *err, int errcap)
{
    memset(b, 0, sizeof *b);
    b->out = -1; b->cur_fd = -1; b->cur_node = -1; b->chain_node = -1; b->ovr_node = -1; b->file.fd = -1;
    if (tree_add(&b->t, "", -1, 1, 0) != 0) { snprintf(err, (size_t)errcap, "out of memory"); return -1; }
    struct stat st;
    if (stat(src, &st)) { snprintf(err, (size_t)errcap, "cannot open the source"); return -1; }
    if (S_ISDIR(st.st_mode)) {
        b->kind = PP_IMG_FOLDER; b->t.path[0] = strdup(src);
        if (walk_dir(&b->t, src, 0, 0)) { snprintf(err, (size_t)errcap, "cannot read the folder"); return -1; }
        return 0;
    }
    b->file.fd = open(src, O_RDONLY);
    if (b->file.fd < 0) { snprintf(err, (size_t)errcap, "cannot open the source"); return -1; }
    b->fsrcb.read_at = fsrc_read; b->fsrcb.ctx = &b->file; b->fsrcb.size = (u64)st.st_size;
    const struct pp_bsrc *layer = &b->fsrcb;
    int kind = detect(layer);
    if (kind == PP_IMG_PFS) {
        if (pfs_open(&b->pfs, layer, err, errcap)) return -1;
        struct pents e = {0};
        if (pfs_list(&b->pfs, b->pfs.uroot, &e)) { free(e.v); snprintf(err, (size_t)errcap, "PFS: root unreadable"); return -1; }
        if (e.n == 1 && !e.v[0].dir) {   /* one file: MkPFS' wrapped exFAT / UFS2 image? */
            b->inner.p = &b->pfs; b->inner.ino = e.v[0].ino;
            b->innerb.read_at = pfsfile_read; b->innerb.ctx = &b->inner; b->innerb.size = pfs_lsize(pfs_ino(&b->pfs, e.v[0].ino));
            const int ik = detect(&b->innerb);
            if (ik == PP_IMG_EXFAT || ik == PP_IMG_UFS2) { layer = &b->innerb; kind = ik == PP_IMG_EXFAT ? PP_IMG_PFS_EXFAT : PP_IMG_PFS_UFS2; }
        }
        free(e.v);
        if (kind == PP_IMG_PFS) {
            b->kind = PP_IMG_PFS;
            if (walk_pfs(&b->t, &b->pfs, b->pfs.uroot, 0, 0)) { snprintf(err, (size_t)errcap, "PFS: directory tree unreadable"); return -1; }
            return 0;
        }
    }
    b->kind = kind;
    if (kind == PP_IMG_EXFAT || kind == PP_IMG_PFS_EXFAT) {
        if (xf_open(&b->x, layer)) { snprintf(err, (size_t)errcap, "exFAT: bad boot sector"); return -1; }
        if (walk_exfat(&b->t, &b->x, b->x.root, 0, 0, 0, 0)) { snprintf(err, (size_t)errcap, "exFAT: directory tree unreadable"); return -1; }
        return 0;
    }
    if (kind == PP_IMG_UFS2 || kind == PP_IMG_PFS_UFS2) {
        b->ufs = pp_ufs2_open(layer, err, errcap);
        if (!b->ufs) return -1;
        if (walk_ufs(&b->t, b->ufs, pp_ufs2_root(), 0, 0)) { snprintf(err, (size_t)errcap, "UFS2: directory tree unreadable"); return -1; }
        return 0;
    }
    snprintf(err, (size_t)errcap, "unknown image format (not exFAT, UFS2 or PFS)");
    return -1;
}
static void unload(struct bctx *b)
{
    free(b->bp); free(b->bp_first); free(b->bp_cnt); b->bp = NULL; b->bp_first = b->bp_cnt = NULL; b->bp_n = 0;
    if (b->cur_fd >= 0) close(b->cur_fd);
    if (b->file.fd >= 0) close(b->file.fd);
    if (b->ufs) pp_ufs2_close(b->ufs);
    pfs_close(&b->pfs);
    free(b->chain); free(b->ovr); tree_free(&b->t);
}
static int find_child(struct tree *t, int parent, const char *name)
{
    for (int i = 1; i < t->count; ++i) if (t->n[i].parent == parent && !strcmp(t->n[i].name, name)) return i;
    return -1;
}
/* reads sce_sys/param.json - or, for PS4 apps (Classics...), sce_sys/param.sfo - into a buffer (NULL if absent) */
static char *read_param(struct bctx *b, int *node, u64 *len)
{
    const int ss = find_child(&b->t, 0, "sce_sys");
    *node = ss < 0 ? -1 : find_child(&b->t, ss, "param.json");
    if (*node < 0 && ss >= 0) *node = find_child(&b->t, ss, "param.sfo");
    if (*node < 0 || b->t.n[*node].is_dir || b->t.n[*node].size > (1u << 20)) return NULL;
    *len = b->t.n[*node].size;
    char *p = malloc(*len + 1); if (!p) return NULL;
    const int saved = b->ovr_node; b->ovr_node = -1;
    if (cb_read(b, *node, 0, p, *len) != (long long)*len) { free(p); b->ovr_node = saved; return NULL; }
    b->ovr_node = saved;
    p[*len] = 0;
    return p;
}
static int is_sfo(const char *b) { return b[0] == 0 && b[1] == 'P' && b[2] == 'S' && b[3] == 'F'; }
/* a UTF-8 value of a param.sfo (PS4) */
static void sfo_str(const unsigned char *b, u64 n, const char *key, char *out, int cap)
{
    out[0] = 0;
    if (n < 20) return;
    uint32_t kt, dt, cnt; memcpy(&kt, b + 8, 4); memcpy(&dt, b + 12, 4); memcpy(&cnt, b + 16, 4);
    for (uint32_t i = 0; i < cnt && 20 + 16ull * i + 16 <= n; ++i) {
        const unsigned char *e = b + 20 + 16 * i;
        const uint32_t ko = (uint32_t)(e[0] | e[1] << 8), fmt = (uint32_t)(e[2] | e[3] << 8);
        uint32_t len, dof; memcpy(&len, e + 4, 4); memcpy(&dof, e + 12, 4);
        if (kt + ko >= n || strcmp((const char *)b + kt + ko, key) || fmt != 0x0204 || dt + dof + len > n) continue;
        int k = 0; for (; k < (int)len && k < cap - 1 && b[dt + dof + k]; ++k) out[k] = (char)b[dt + dof + k];
        out[k] = 0; return;
    }
}
static void json_str(const char *j, const char *key, char *out, int cap)
{
    out[0] = 0;
    char k[64]; snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(j, k); if (!p) return;
    p = strchr(p + strlen(k), ':'); if (!p) return;
    p = strchr(p, '"'); if (!p) return;
    ++p; int o = 0;
    while (*p && *p != '"' && o < cap - 1) out[o++] = *p++;
    out[o] = 0;
}
/* new_title_id -> b->ovr (param.json with the old ID replaced everywhere) */
static int apply_title_id(struct bctx *b, const char *new_title_id, char *err, int errcap)
{
    if (!new_title_id || !*new_title_id) return 0;
    int pn; u64 pl = 0; char *pj = read_param(b, &pn, &pl);
    char old[32]; old[0] = 0;
    if (pj) { if (is_sfo(pj)) sfo_str((unsigned char *)pj, pl, "TITLE_ID", old, sizeof old); else json_str(pj, "titleId", old, sizeof old); }
    if (!pj || !old[0]) { free(pj); snprintf(err, (size_t)errcap, "sce_sys/param.json / param.sfo has no title ID"); return -1; }
    if (strlen(old) != strlen(new_title_id)) { free(pj); snprintf(err, (size_t)errcap, "new title ID must have the old one's length"); return -1; }
    if (strcmp(old, new_title_id) != 0)   /* binary-safe: param.sfo starts with a zero byte (TITLE_ID and CONTENT_ID) */
        for (char *p = pp_memmem(pj, pl, old, strlen(old)); p; p = pp_memmem(p + strlen(old), pl - (u64)(p + strlen(old) - pj), old, strlen(old)))
            memcpy(p, new_title_id, strlen(old));
    b->ovr = pj; b->ovr_len = pl; b->ovr_node = pn;
    return 0;
}

/* ------------------------------------------------------------------ public */
int pp_image_kind(const char *path)
{
    struct stat st;
    if (stat(path, &st)) return PP_IMG_UNKNOWN;
    if (S_ISDIR(st.st_mode)) return PP_IMG_FOLDER;
    struct fsrc f; f.fd = open(path, O_RDONLY);
    if (f.fd < 0) return PP_IMG_UNKNOWN;
    struct pp_bsrc s = { fsrc_read, &f, (u64)st.st_size };
    const int k = detect(&s);
    close(f.fd);
    return k;
}
int pp_ffpkg_probe(const char *src, char *title_id, int tid_cap, char *title, int title_cap,
                   unsigned long long *bytes, int *files, int *kind, const char *icon_out, char **param_out)
{
    if (param_out) *param_out = NULL;
    struct bctx b; char err[128];
    if (title_id && tid_cap) title_id[0] = 0;
    if (title && title_cap) title[0] = 0;
    if (load(&b, src, err, sizeof err)) { unload(&b); return -1; }
    u64 total = 0; int nf = 0;
    for (int i = 0; i < b.t.count; ++i) if (!b.t.n[i].is_dir) { total += b.t.n[i].size; nf++; }
    if (bytes) *bytes = total;
    if (files) *files = nf;
    if (kind) *kind = b.kind;
    int pn; u64 pl = 0; char *pj = read_param(&b, &pn, &pl);
    if (pj && is_sfo(pj)) {   /* PS4 app: param.sfo (handed out as is: binary) */
        if (title_id) sfo_str((unsigned char *)pj, pl, "TITLE_ID", title_id, tid_cap);
        if (title) sfo_str((unsigned char *)pj, pl, "TITLE", title, title_cap);
        if (param_out) *param_out = pj; else free(pj);
        pj = NULL;
    }
    if (pj) {
        if (title_id) json_str(pj, "titleId", title_id, tid_cap);
        if (title) json_str(pj, "titleName", title, title_cap);
        if (param_out) *param_out = pj; else free(pj);
    }
    if (icon_out && *icon_out) {   /* preview: sce_sys/icon0.png copied out (tmp + rename) */
        const int ss = find_child(&b.t, 0, "sce_sys"), ic = ss < 0 ? -1 : find_child(&b.t, ss, "icon0.png");
        if (ic >= 0 && !b.t.n[ic].is_dir && b.t.n[ic].size > 0 && b.t.n[ic].size <= (8u << 20)) {
            const u64 n = b.t.n[ic].size;
            unsigned char *buf = malloc(n);
            if (buf && cb_read(&b, ic, 0, buf, n) == (long long)n) {
                char tmp[2048]; snprintf(tmp, sizeof tmp, "%s.tmp", icon_out);
                FILE *f = fopen(tmp, "wb");
                if (f) { const int ok = fwrite(buf, 1, n, f) == n; fclose(f); if (ok) rename(tmp, icon_out); else unlink(tmp); }
            }
            free(buf);
        }
    }
    unload(&b);
    return 0;
}
int pp_ffpkg_create(const char *src, const char *out, const char *new_title_id, const char *volname,
                    int (*progress)(void *, unsigned long long, unsigned long long), void *pctx,
                    unsigned long long fpg_override, char *err, int errcap)
{
    struct bctx b;
    if (load(&b, src, err, errcap)) { unload(&b); return -1; }
    if (find_child(&b.t, 0, "eboot.bin") < 0) { snprintf(err, (size_t)errcap, "no eboot.bin at the top of the source"); unload(&b); return -1; }
    if (apply_title_id(&b, new_title_id, err, errcap)) { unload(&b); return -1; }
    char tmp[2048]; snprintf(tmp, sizeof tmp, "%s.part", out);
    b.out = open(tmp, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (b.out < 0) { snprintf(err, (size_t)errcap, "cannot create %s", tmp); unload(&b); return -1; }
    b.progress = progress; b.pctx = pctx;
    b.wb_cap = b.rb_cap = 8u << 20; b.wb_off = b.wb_len = b.rb_off = b.rb_len = b.prog_last = 0; b.rb_node = -1;   /* v1.005 b39 */
    b.wb = (unsigned char *)malloc(b.wb_cap); b.rb = (unsigned char *)malloc(b.rb_cap);
    if (!b.wb || !b.rb) { free(b.wb); free(b.rb); b.wb = b.rb = NULL; }   /* no memory: the old 64 KB path, just slower */
    struct pp_u2io io = { cb_write, cb_read, cb_progress, &b, (u64)time(NULL), (u64)time(NULL) ^ 0x5DEECE66Dull, fpg_override };
    u64 size = 0;
    int rc = pp_ufs2_build(b.t.n, b.t.count, volname, &io, &size, err, errcap);
    if (rc == 0 && wb_flush(&b) != 0) { snprintf(err, (size_t)errcap, "write error (disk full?)"); rc = -1; }
    free(b.wb); free(b.rb); b.wb = b.rb = NULL;
    if (rc == 0 && ftruncate(b.out, (off_t)size) != 0) { snprintf(err, (size_t)errcap, "cannot set the image size"); rc = -1; }
    if (rc == 0 && fsync(b.out) != 0) { snprintf(err, (size_t)errcap, "flush failed (disk full?)"); rc = -1; }
    close(b.out); b.out = -1;
    if (rc == 0 && rename(tmp, out) != 0) { snprintf(err, (size_t)errcap, "cannot rename to %s", out); rc = -1; }
    if (rc != 0) unlink(tmp);
    unload(&b);
    return rc;
}
static void node_path(struct tree *t, int i, const char *root, char *out, size_t cap)
{
    int chain[128], n = 0;
    for (int k = i; k > 0 && n < 128; k = t->n[k].parent) chain[n++] = k;
    size_t o = (size_t)snprintf(out, cap, "%s", root);
    for (int j = n - 1; j >= 0 && o < cap; --j) o += (size_t)snprintf(out + o, cap - o, "/%s", t->n[chain[j]].name);
}
int pp_tree_extract(const char *src, const char *out_dir, const char *new_title_id,
                    int (*progress)(void *, unsigned long long, unsigned long long), void *pctx,
                    char *err, int errcap)
{
    struct bctx b;
    if (load(&b, src, err, errcap)) { unload(&b); return -1; }
    if (apply_title_id(&b, new_title_id, err, errcap)) { unload(&b); return -1; }
    struct stat st;
    if (stat(out_dir, &st) == 0) { snprintf(err, (size_t)errcap, "%s already exists", out_dir); unload(&b); return -1; }
    u64 total = 0, done = 0;
    for (int i = 0; i < b.t.count; ++i) if (!b.t.n[i].is_dir) total += b.t.n[i].size;
    const u64 chunk = 1u << 20;
    unsigned char *buf = malloc(chunk);
    int rc = buf ? 0 : -1, made = 0;
    if (!buf) snprintf(err, (size_t)errcap, "out of memory");
    for (int i = 0; i < b.t.count && rc == 0; ++i) {
        char p[4096]; node_path(&b.t, i, out_dir, p, sizeof p);
        if (b.t.n[i].is_dir) { if (mkdir(p, 0777) != 0) { snprintf(err, (size_t)errcap, "cannot create %s", p); rc = -1; } else made = i + 1; continue; }
        const int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0) { snprintf(err, (size_t)errcap, "cannot create %s", p); rc = -1; break; }
        made = i + 1;
        for (u64 o = 0; o < b.t.n[i].size && rc == 0;) {
            const u64 want = b.t.n[i].size - o < chunk ? b.t.n[i].size - o : chunk;
            if (cb_read(&b, i, o, buf, want) != (long long)want) { snprintf(err, (size_t)errcap, "read error (%s)", b.t.n[i].name); rc = -1; break; }
            for (u64 w = 0; w < want;) { ssize_t r = write(fd, buf + w, want - w); if (r <= 0) { snprintf(err, (size_t)errcap, "write error (disk full?)"); rc = -1; break; } w += (u64)r; }
            o += want; done += want;
            if (rc == 0 && progress && progress(pctx, done, total)) { snprintf(err, (size_t)errcap, "cancelled"); rc = 1; }
        }
        close(fd);
    }
    free(buf);
    if (rc != 0)   /* remove what was created, deepest first */
        for (int i = made - 1; i >= 0; --i) { char p[4096]; node_path(&b.t, i, out_dir, p, sizeof p); if (b.t.n[i].is_dir) rmdir(p); else unlink(p); }
    unload(&b);
    return rc;
}

/* ============================================================================================================
 * v1.005: PS5 BACKPORT - a game made for a newer firmware made to start on an older one.
 * Every executable (eboot.bin, *.sprx/.prx/.elf/.self) declares the SDK it was built with in PT_SCE_PROCPARAM /
 * PT_SCE_MODULE_PARAM (struct size @0, magic @8, PS4 SDK @0x10, PS5 SDK @0x14 - idlesauce's ps5_elf_sdk_downgrade);
 * the console refuses one newer than itself. Both values are lowered to the target's pair, in plain ELFs and in
 * fake SELFs (PS4 4F153D1D / PS5 5414F5EE: same container - 32-byte header, num_entries @0x18, 32-byte entries
 * from 0x20 with ENCR 0x2 / COMPRESSED 0x8 / BLOCKED 0x800 and the program header index in bits 20+, then the
 * ELF header). SELFs are patched IN PLACE, never re-signed: their EX_INFO digest goes stale, which the loader does
 * not check (cherryduck's ps5-backport-toolkit, console-tested). sce_sys/param.json sdkVersion and
 * requiredSystemSoftwareVersion are lowered too, every other byte kept.
 * Not here: fakelibs (supplied by the user's kits, folder mode), per-game fix rules, encrypted/compressed SELFs.
 * ============================================================================================================ */
static const unsigned kBpPairs[14][2] = { {0, 0},   /* idlesauce's PS5 SDK / PS4 version pairs, firmware 1-10 */
    {0x01000050, 0x07590001}, {0x02000009, 0x08050001}, {0x03000027, 0x08540001}, {0x04000031, 0x09040001},
    {0x05000033, 0x09590001}, {0x06000038, 0x10090001}, {0x07000038, 0x10590001}, {0x08000041, 0x11090001},
    {0x09000040, 0x11590001}, {0x10000040, 0x12090001},
    /* 11-13: ps5bp's table (sdk.py) marks the PS5 side as a lead NOT confirmed on real binaries - pp_bp_verified() */
    {0x11000040, 0x12590001}, {0x12000038, 0x13090001}, {0x13000035, 0x13590001} };
static unsigned g_bp_cap;   /* v1.005: the console's own PS5 SDK (auto target): never write a higher one */
void pp_bp_set_cap(unsigned console_ps5) { g_bp_cap = console_ps5; }
int pp_bp_verified(int major) { return major >= 1 && major <= 10; }
static unsigned bcd2(int v) { return (unsigned)(((v / 10) % 10) << 4 | (v % 10)); }
int pp_bp_target(int major, int minor, unsigned *ps5, unsigned *ps4)
{
    if (major < 1 || major > 13 || minor < 0 || minor > 99) return -1;
    /* the minor goes in the second byte, as the toolkits do (4.03 -> 0x04030031) */
    *ps5 = (kBpPairs[major][0] & 0xFF00FFFFu) | (bcd2(minor) << 16);
    *ps4 = kBpPairs[major][1];
    if (g_bp_cap && *ps5 > g_bp_cap) *ps5 = g_bp_cap;   /* the console's own value is accepted by definition */
    return 0;
}
static int bp_is_exec(const char *name)
{
    const char *d = strrchr(name, '.');
    if (!d) return 0;
    return !strcasecmp(d, ".bin") || !strcasecmp(d, ".elf") || !strcasecmp(d, ".self") || !strcasecmp(d, ".prx") || !strcasecmp(d, ".sprx");
}
enum { BP_NOT_EXEC = 0, BP_OK = 1, BP_NO_PARAM = 2, BP_ENCRYPTED = 3, BP_BAD = 4 };
/* where an executable keeps its SDK pair: file offset of the param struct; *ps5 / *ps4 = the current values.
 * As ps5bp (cherryduck, MIT; binary.py / sdk.py): the FIRST param program header, its VIRTUAL address mapped through
 * the PT_LOAD segments (ELF: their file bytes; SELF: their blocked entries) - an ELF falls back to the header's own
 * p_offset (the SDK's eboot.x links PROCPARAM with p_offset 0); a SELF with ANY encrypted/compressed segment is
 * refused as a whole. Our extra fallback for a SELF: the segment holding the param's p_offset. Magic always checked. */
static uint32_t bp_u32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static u64 bp_u64(const unsigned char *p) { u64 v; memcpy(&v, p, 8); return v; }
static int bp_locate(struct bctx *b, int node, u64 *param_off, unsigned *ps5, unsigned *ps4, int *is_self)
{
    unsigned char h[64];
    *is_self = 0;
    if (b->t.n[node].size < 64 || cb_read_raw(b, node, 0, h, 64) != 64) return BP_NOT_EXEC;
    u64 elf = 0; uint16_t ne = 0;
    static unsigned char ent[512 * 32];
    if (!memcmp(h, "\x7F" "ELF", 4)) elf = 0;
    else if (!memcmp(h, "\x4F\x15\x3D\x1D", 4) || !memcmp(h, "\x54\x14\xF5\xEE", 4)) {
        memcpy(&ne, h + 0x18, 2);
        if (ne == 0 || ne > 512) return BP_BAD;
        if (cb_read_raw(b, node, 0x20, ent, 32ull * ne) != (long long)(32ull * ne)) return BP_BAD;
        elf = 0x20 + 32ull * ne; *is_self = 1;
        if (cb_read_raw(b, node, elf, h, 64) != 64 || memcmp(h, "\x7F" "ELF", 4)) return BP_BAD;
        for (int k = 0; k < ne; ++k) { u64 pr; memcpy(&pr, ent + 32 * k, 8); if ((pr & 0x800) && (pr & 0xA)) return BP_ENCRYPTED; }
    } else return BP_NOT_EXEC;
    u64 phoff; uint16_t phnum, phent;
    memcpy(&phoff, h + 0x20, 8); memcpy(&phent, h + 0x36, 2); memcpy(&phnum, h + 0x38, 2);
    if (phent != 0x38 || phnum == 0 || phnum > 128) return BP_BAD;
    static unsigned char ph[128 * 0x38];
    if (cb_read_raw(b, node, elf + phoff, ph, (u64)phnum * 0x38) != (long long)((u64)phnum * 0x38)) return BP_BAD;
#define PH_T(i) bp_u32(ph + 0x38 * (i))
#define PH_U64(i, o) bp_u64(ph + 0x38 * (i) + (o))
    int pi = -1;
    for (int i = 0; i < phnum; ++i) if (PH_T(i) == 0x61000001 || PH_T(i) == 0x61000002) { pi = i; break; }
    if (pi < 0) return BP_NO_PARAM;
    const uint32_t ptype = PH_T(pi);
    const u64 po = PH_U64(pi, 8), pv = PH_U64(pi, 0x10);
    u64 at = 0; int found = 0;
    for (int j = 0; j < phnum && !found; ++j) {   /* the param's vaddr inside a PT_LOAD */
        if (PH_T(j) != 1) continue;
        const u64 v = PH_U64(j, 0x10), fs = PH_U64(j, 0x20);
        if (pv < v || pv >= v + fs) continue;
        if (!*is_self) { at = PH_U64(j, 8) + (pv - v); found = 1; break; }
        for (int k = 0; k < ne; ++k) {
            u64 pr, eo, efs; memcpy(&pr, ent + 32 * k, 8); memcpy(&eo, ent + 32 * k + 8, 8); memcpy(&efs, ent + 32 * k + 16, 8);
            if (!(pr & 0x800) || (int)((pr >> 20) & 0xFFF) != j) continue;
            if (pv - v < (efs < fs ? efs : fs)) { at = eo + (pv - v); found = 1; }
            break;
        }
    }
    if (!found && !*is_self) { at = po; found = 1; }   /* ELF: the header's own offset */
    if (!found) {   /* SELF: the blocked entry whose segment holds the param's file offset */
        for (int k = 0; k < ne && !found; ++k) {
            u64 pr, eo; memcpy(&pr, ent + 32 * k, 8); memcpy(&eo, ent + 32 * k + 8, 8);
            if (!(pr & 0x800)) continue;
            const int si = (int)((pr >> 20) & 0xFFF);
            if (si >= phnum) continue;
            const u64 so = PH_U64(si, 8), sz = PH_U64(si, 0x20);
            if (po >= so && po + 0x18 <= so + sz) { at = eo + (po - so); found = 1; }
        }
        if (!found) return BP_BAD;
    }
#undef PH_T
#undef PH_U64
    unsigned char prm[0x18];
    if (cb_read_raw(b, node, at, prm, 0x18) != 0x18) return BP_BAD;
    uint32_t psz, magic; memcpy(&psz, prm, 4); memcpy(&magic, prm + 8, 4);
    if (psz == 0 && ptype == 0x61000002) return BP_NO_PARAM;   /* a module without a param */
    if (magic != (ptype == 0x61000001 ? 0x4942524Fu : 0x3C13F4BFu) || psz < 0x18) return BP_BAD;
    memcpy(ps4, prm + 0x10, 4); memcpy(ps5, prm + 0x14, 4);
    *param_off = at;
    return BP_OK;
}
/* ---- v1.005: a binary's view (ps5bp binary.py / dynamic.py / asm.py, MIT): virtual addresses through PT_LOAD, the
 * dynamic section, symbols NID#lib#module, PLT stubs. Used for the import retarget and the tls-atexit rule. ---- */
struct bview { int node, self; u64 elf; int phnum, ne; unsigned char ph[128 * 0x38]; unsigned char ent[512 * 32]; };
static int bv_open(struct bctx *b, int node, struct bview *v)
{
    unsigned char h[64];
    memset(v, 0, sizeof *v); v->node = node;
    if (b->t.n[node].size < 64 || cb_read_raw(b, node, 0, h, 64) != 64) return -1;
    if (!memcmp(h, "\x4F\x15\x3D\x1D", 4) || !memcmp(h, "\x54\x14\xF5\xEE", 4)) {
        uint16_t ne; memcpy(&ne, h + 0x18, 2);
        if (!ne || ne > 512 || cb_read_raw(b, node, 0x20, v->ent, 32ull * ne) != (long long)(32ull * ne)) return -1;
        v->ne = ne; v->self = 1; v->elf = 0x20 + 32ull * ne;
        if (cb_read_raw(b, node, v->elf, h, 64) != 64) return -1;
        for (int k = 0; k < ne; ++k) { u64 pr = bp_u64(v->ent + 32 * k); if ((pr & 0x800) && (pr & 0xA)) return -1; }
    }
    if (memcmp(h, "\x7F" "ELF", 4)) return -1;
    const u64 phoff = bp_u64(h + 0x20); uint16_t phnum; memcpy(&phnum, h + 0x38, 2);
    if (!phnum || phnum > 128 || cb_read_raw(b, node, v->elf + phoff, v->ph, (u64)phnum * 0x38) != (long long)((u64)phnum * 0x38)) return -1;
    v->phnum = phnum;
    return 0;
}
/* binary.py _seg: phdr index -> (file offset, size) */
static int bv_seg(const struct bview *v, int j, u64 *off, u64 *size)
{
    const unsigned char *p = v->ph + 0x38 * j;
    const u64 fs = bp_u64(p + 0x20);
    if (!v->self) { if (!fs) return 0; *off = bp_u64(p + 8); *size = fs; return 1; }
    for (int k = 0; k < v->ne; ++k) {
        const u64 pr = bp_u64(v->ent + 32 * k);
        if (!(pr & 0x800) || (int)((pr >> 20) & 0xFFF) != j) continue;
        const u64 efs = bp_u64(v->ent + 32 * k + 16);
        *off = bp_u64(v->ent + 32 * k + 8); *size = efs < fs ? efs : fs; return 1;
    }
    return 0;
}
static int bv_foff(const struct bview *v, u64 rva, u64 *off)   /* binary.py foff */
{
    for (int j = 0; j < v->phnum; ++j) {
        const unsigned char *p = v->ph + 0x38 * j;
        if (bp_u32(p) != 1) continue;
        const u64 va = bp_u64(p + 0x10), fs = bp_u64(p + 0x20);
        u64 so, sz;
        if (rva >= va && rva < va + fs && bv_seg(v, j, &so, &sz) && rva - va < sz) { *off = so + (rva - va); return 1; }
    }
    return 0;
}
static void bv_read(struct bctx *b, const struct bview *v, u64 rva, unsigned char *buf, u64 n)   /* zeros if not file-backed */
{
    u64 o; memset(buf, 0, n);
    if (bv_foff(v, rva, &o)) { const long long r = cb_read_raw(b, v->node, o, buf, n); if (r < 0) memset(buf, 0, n); }
}
static int b64num(const char *s, size_t n, unsigned long long *out)
{
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";
    unsigned long long v = 0;
    if (!n) return 0;
    for (size_t i = 0; i < n; ++i) { const char *q = strchr(B64, s[i]); if (!q || !s[i]) return 0; v = v * 64 + (unsigned long long)(q - B64); }
    *out = v; return 1;
}
/* nid.py split: "NID#L#M" -> nid length, lib id, module id; 0 for a plain name */
static int nid_split(const char *name, size_t *nidlen, unsigned long long *lib, unsigned long long *mod)
{
    const char *a = strchr(name, '#'); if (!a) return 0;
    const char *c = strchr(a + 1, '#'); if (!c || strchr(c + 1, '#')) return 0;
    if (!b64num(a + 1, (size_t)(c - a - 1), lib) || !b64num(c + 1, strlen(c + 1), mod)) return 0;
    *nidlen = (size_t)(a - name);
    return 1;
}
struct bdyn { u64 strva, strsz, symva, hashva, jmprel, pltrelsz; int has_str, has_strsz, has_sym, has_hash, has_jmp, has_pltsz;
              unsigned long long exlib[64]; int nex; unsigned char *strtab; u64 nsym; unsigned char *syms; };
static void bdyn_free(struct bdyn *d) { free(d->strtab); free(d->syms); memset(d, 0, sizeof *d); }
static int bdyn_parse(struct bctx *b, const struct bview *v, struct bdyn *d)   /* dynamic.py parse */
{
    memset(d, 0, sizeof *d);
    int dj = -1;
    for (int j = 0; j < v->phnum; ++j) if (bp_u32(v->ph + 0x38 * j) == 2) { dj = j; break; }
    if (dj < 0) return 0;
    const u64 dva = bp_u64(v->ph + 0x38 * dj + 0x10), dof = bp_u64(v->ph + 0x38 * dj + 8), dfs = bp_u64(v->ph + 0x38 * dj + 0x20);
    if (!dfs || dfs > (4u << 20)) return 0;
    unsigned char *raw = malloc(dfs);
    if (!raw) return 0;
    bv_read(b, v, dva, raw, dfs);
    int any = 0; for (u64 i = 0; i < dfs; ++i) if (raw[i]) { any = 1; break; }
    if (!any && !v->self && cb_read_raw(b, v->node, dof, raw, dfs) != (long long)dfs) memset(raw, 0, dfs);
    for (u64 i = 0; i + 16 <= dfs; i += 16) {
        const u64 tg = bp_u64(raw + i), val = bp_u64(raw + i + 8);
        if (tg == 0) break;
        if (tg == 5 && !d->has_str) { d->strva = val; d->has_str = 1; }
        if (tg == 0xA && !d->has_strsz) { d->strsz = val; d->has_strsz = 1; }
        if (tg == 6 && !d->has_sym) { d->symva = val; d->has_sym = 1; }
        if (tg == 4 && !d->has_hash) { d->hashva = val; d->has_hash = 1; }
        if (tg == 0x17 && !d->has_jmp) { d->jmprel = val; d->has_jmp = 1; }
        if (tg == 2 && !d->has_pltsz) { d->pltrelsz = val; d->has_pltsz = 1; }
        if (tg == 0x61000047 && d->nex < 64) d->exlib[d->nex++] = val >> 48;
    }
    free(raw);
    if (!d->has_str) return 1;
    if (d->strsz > (32u << 20)) return 0;
    d->strtab = calloc(1, d->strsz + 1);
    if (!d->strtab) return 0;
    bv_read(b, v, d->strva, d->strtab, d->strsz);
    if (!d->has_sym) return 1;
    if (d->has_hash) { unsigned char nc[4]; bv_read(b, v, d->hashva + 4, nc, 4); d->nsym = bp_u32(nc); }
    else d->nsym = d->strva > d->symva ? (d->strva - d->symva) / 24 : 0;
    if (d->nsym > (1u << 20)) return 0;
    d->syms = calloc(1, d->nsym * 24 + 1);
    if (!d->syms) return 0;
    bv_read(b, v, d->symva, d->syms, d->nsym * 24);
    return 1;
}
static const char *bdyn_name(const struct bdyn *d, u64 k)
{
    const uint32_t o = bp_u32(d->syms + 24 * k);
    return o < d->strsz ? (const char *)d->strtab + o : "";
}
static int bdyn_imports(const struct bdyn *d, u64 k)   /* undefined, NID#lib#module */
{
    size_t nl; unsigned long long l, m; uint16_t shndx; memcpy(&shndx, d->syms + 24 * k + 6, 2);
    return shndx == 0 && nid_split(bdyn_name(d, k), &nl, &l, &m);
}
static int nid_is(const char *name, const char *nid) { size_t nl; unsigned long long l, m; return nid_split(name, &nl, &l, &m) && nl == strlen(nid) && !strncmp(name, nid, nl); }
static int bdyn_export(const struct bdyn *d, const char *nid, u64 *value)   /* dynamic.py exports(): the LAST one wins */
{
    int found = 0;
    for (u64 k = 0; k < d->nsym; ++k) {
        const char *n = bdyn_name(d, k); size_t nl; unsigned long long l, m; uint16_t shndx;
        memcpy(&shndx, d->syms + 24 * k + 6, 2);
        if (!shndx || !nid_split(n, &nl, &l, &m) || m != 0) continue;
        const int bind = d->syms[24 * k + 4] >> 4;
        if (bind != 1 && bind != 2) continue;
        int ex = 0; for (int i = 0; i < d->nex; ++i) if (d->exlib[i] == l) ex = 1;
        if (!ex || nl != strlen(nid) || strncmp(n, nid, nl)) continue;
        *value = bp_u64(d->syms + 24 * k + 8); found = 1;
    }
    return found;
}
/* asm.py plt_stubs + stub_for: the first `ff 25 disp32` in an executable PT_LOAD whose GOT slot is the JUMP_SLOT of
 * an import with this NID. 1 + *va */
static int bdyn_stub(struct bctx *b, const struct bview *v, const struct bdyn *d, const char *nid, u64 *va)
{
    if (!d->has_jmp || !d->has_pltsz || d->pltrelsz > (8u << 20)) return 0;
    unsigned char *rel = malloc(d->pltrelsz + 1);
    if (!rel) return 0;
    bv_read(b, v, d->jmprel, rel, d->pltrelsz);
    int found = 0;
    for (int j = 0; j < v->phnum && !found; ++j) {
        const unsigned char *p = v->ph + 0x38 * j;
        if (bp_u32(p) != 1 || !(bp_u32(p + 4) & 1)) continue;
        u64 so, sz; if (!bv_seg(v, j, &so, &sz) || sz > (256u << 20)) continue;
        unsigned char *seg = malloc(sz ? sz : 1);
        if (!seg || cb_read_raw(b, v->node, so, seg, sz) != (long long)sz) { free(seg); continue; }
        const u64 pva = bp_u64(p + 0x10);
        for (u64 i = 0; i + 6 <= sz && !found; ++i) {
            if (seg[i] != 0xFF || seg[i + 1] != 0x25) continue;
            int32_t disp; memcpy(&disp, seg + i + 2, 4);
            const u64 got = pva + i + 6 + (u64)(long long)disp;
            for (u64 r = 0; r + 24 <= d->pltrelsz; r += 24) {
                const u64 roff = bp_u64(rel + r), info = bp_u64(rel + r + 8);
                if (roff != got || (info & 0xFFFFFFFFu) != 7) continue;
                const u64 si = info >> 32;
                if (si < d->nsym && nid_is(bdyn_name(d, si), nid)) { *va = pva + i; found = 1; }
                break;   /* the slot's name, matched or not (dict lookup) */
            }
        }
        free(seg);
    }
    free(rel);
    return found;
}
static void bp_node_path(struct tree *t, int i, char *out, size_t cap) { node_path(t, i, "", out, cap); }
/* param.json, as ps5bp's patch_param_json (pipeline.py) - the rule that reproduces community backports byte for byte:
 * sdkVersion and requiredSystemSoftwareVersion ("0x" + hex) whose TOP byte (BCD firmware major) is above the target's
 * both become 0x<MM><mm>000000000000 (16 lowercase digits: 4 -> 0x0400000000000000, 4.03 -> 0x0403000000000000);
 * every occurrence, the rest of the text untouched. Returns the number of values changed; *len may change. */
static int bp_param_json(char **jp, u64 *len, int major, int minor, char *old_sdk, char *old_req)
{
    static const char *const keys[2] = {"sdkVersion", "requiredSystemSoftwareVersion"};
    const unsigned long long want = (unsigned long long)bcd2(major) << 56 | (unsigned long long)bcd2(minor) << 48;
    char nv[24]; snprintf(nv, sizeof nv, "0x%016llx", want);
    int changes = 0;
    old_sdk[0] = old_req[0] = 0;
    for (int k = 0; k < 2; ++k) {
        char pat[48]; snprintf(pat, sizeof pat, "\"%s\"", keys[k]);
        for (char *p = strstr(*jp, pat); p; p = strstr(p + 1, pat)) {
            char *q = p + strlen(pat);
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
            if (*q != ':') continue;
            ++q;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
            if (q[0] != '"' || q[1] != '0' || q[2] != 'x') continue;
            char *v = q + 1, *e = v + 2;
            while (isxdigit((unsigned char)*e)) ++e;
            if (*e != '"' || e == v + 2) continue;
            char old[40]; const size_t ol = (size_t)(e - v) < sizeof old - 1 ? (size_t)(e - v) : sizeof old - 1;
            memcpy(old, v, ol); old[ol] = 0;
            char *dst = k ? old_req : old_sdk;
            if (!dst[0]) snprintf(dst, 24, "%.23s", old);   /* both fields are char[24] */
            if ((strtoull(old, NULL, 16) >> 56) <= (want >> 56)) continue;   /* same or lower major: left alone */
            const size_t nl = strlen(nv), vl = (size_t)(e - v);
            const size_t off = (size_t)(v - *jp);
            char *nj = malloc(*len - vl + nl + 1);
            if (!nj) return changes;
            memcpy(nj, *jp, off); memcpy(nj + off, nv, nl); memcpy(nj + off + nl, *jp + off + vl, *len - off - vl + 1);
            *len = *len - vl + nl; free(*jp); *jp = nj; p = nj + off;
            changes++;
        }
    }
    return changes;
}
static int bp_cmp(const void *a, const void *c) { const struct bp_patch *x = a, *y = c; return x->node != y->node ? x->node - y->node : (x->off < y->off ? -1 : x->off > y->off); }
/* walks the tree: fills the report, and (plan) the patch table + the param.json override */
static int bp_add(struct bp_patch **v, int *n, int *cap, int node, u64 off, const void *bytes, int len)
{
    if (*n + 1 > *cap) { int nc = *cap * 2; struct bp_patch *nv = realloc(*v, sizeof **v * (size_t)nc); if (!nv) return -1; *v = nv; *cap = nc; }
    struct bp_patch *p = &(*v)[(*n)++]; p->node = node; p->off = off; memcpy(p->v, bytes, (size_t)len); p->n = len;
    return 0;
}
/* ---- v1.005: ps5bp's memsite.Scanner (first executable PT_LOAD, every E8 rel32 call), plt_stubs map, calls_to_import,
 * and the 4.xx rules gamepresets-28 / savedata-prepare (rules/gamepresets.py, rules/savedata_prepare.py), on pp_x86flow (x86flow + regflow over capstone) ---- */
struct bscan { const struct bview *v; u64 base, cva, clen; unsigned char *code; u64 *pva; char (*pname)[96]; int np; };
static void bscan_free(struct bscan *s) { free(s->code); free(s->pva); free(s->pname); memset(s, 0, sizeof *s); }
static void bscan_read(void *ctx, uint64_t va, uint8_t *buf, uint64_t n)   /* Scanner.read: the code segment only */
{
    const struct bscan *s = ctx; memset(buf, 0, n);
    const u64 lo = s->cva, hi = s->cva + s->clen;
    const u64 a = va > lo ? va : lo, z = va + n < hi ? va + n : hi;
    if (a < z) memcpy(buf + (a - va), s->code + (a - lo), z - a);
}
/* asm.py plt_stubs: name -> VA (first ff25 per name, every executable PT_LOAD) */
static int bscan_plt(struct bctx *b, struct bscan *s, const struct bdyn *d)
{
    if (!d->has_jmp || !d->has_pltsz || d->pltrelsz > (8u << 20)) return 0;
    unsigned char *rel = malloc(d->pltrelsz + 1); if (!rel) return -1;
    bv_read(b, s->v, d->jmprel, rel, d->pltrelsz);
    int cap = 64; s->pva = malloc(sizeof *s->pva * (size_t)cap); s->pname = malloc(sizeof *s->pname * (size_t)cap);
    for (int j = 0; j < s->v->phnum && s->pva && s->pname; ++j) {
        const unsigned char *p = s->v->ph + 0x38 * j;
        if (bp_u32(p) != 1 || !(bp_u32(p + 4) & 1)) continue;
        u64 so, sz; if (!bv_seg(s->v, j, &so, &sz) || sz > (512u << 20)) continue;
        unsigned char *seg = malloc(sz ? sz : 1);
        if (!seg || cb_read_raw(b, s->v->node, so, seg, sz) != (long long)sz) { free(seg); continue; }
        const u64 pva = bp_u64(p + 0x10);
        for (u64 i = 0; i + 6 <= sz; ++i) {
            if (seg[i] != 0xFF || seg[i + 1] != 0x25) continue;
            int32_t disp; memcpy(&disp, seg + i + 2, 4);
            const u64 got = pva + i + 6 + (u64)(long long)disp;
            for (u64 r = 0; r + 24 <= d->pltrelsz; r += 24) {
                if (bp_u64(rel + r) != got || (bp_u64(rel + r + 8) & 0xFFFFFFFFu) != 7) continue;
                const u64 si = bp_u64(rel + r + 8) >> 32;
                if (si < d->nsym) {
                    const char *nm = bdyn_name(d, si); int dup = 0;
                    for (int q = 0; q < s->np; ++q) if (!strcmp(s->pname[q], nm)) { dup = 1; break; }
                    if (!dup && strlen(nm) < 96) {
                        if (s->np == cap) { cap *= 2; void *a = realloc(s->pva, sizeof *s->pva * (size_t)cap), *c = realloc(s->pname, sizeof *s->pname * (size_t)cap); if (a) s->pva = a; if (c) s->pname = c; if (!a || !c) break; }
                        s->pva[s->np] = s->base + pva + i; snprintf(s->pname[s->np], 96, "%s", nm); s->np++;
                    }
                }
                break;
            }
        }
        free(seg);
    }
    free(rel);
    return 0;
}
static int bscan_open(struct bctx *b, const struct bview *v, const struct bdyn *d, u64 base, struct bscan *s)
{
    memset(s, 0, sizeof *s); s->v = v; s->base = base;
    int ex = -1;
    for (int j = 0; j < v->phnum; ++j) { const unsigned char *p = v->ph + 0x38 * j; if (bp_u32(p) == 1 && (bp_u32(p + 4) & 1)) { ex = j; break; } }
    if (ex < 0) return -1;   /* IndexError: no executable segment */
    u64 so, sz;
    if (bv_seg(v, ex, &so, &sz) && sz <= (512u << 20)) {
        s->code = malloc(sz ? sz : 1);
        if (!s->code || cb_read_raw(b, v->node, so, s->code, sz) != (long long)sz) { free(s->code); s->code = NULL; return -1; }
        s->clen = sz;
    }
    s->cva = base + bp_u64(v->ph + 0x38 * ex + 0x10);
    if (bscan_plt(b, s, d)) return -1;
    return 0;
}
static int bscan_is_stub(const struct bscan *s, u64 va) { for (int q = 0; q < s->np; ++q) if (s->pva[q] == va) return 1; return 0; }
/* Scanner.calls_to: every E8 rel32 (any byte position) whose target is tgt, ascending */
static int bscan_calls_to(const struct bscan *s, u64 tgt, u64 *out, int cap)
{
    int n = 0;
    for (u64 i = 0; i + 5 <= s->clen; ++i) {
        if (s->code[i] != 0xE8) continue;
        int32_t d; memcpy(&d, s->code + i + 1, 4);
        if (s->cva + i + 5 + (u64)(long long)d == tgt) { if (n < cap) out[n] = s->cva + i; n++; }
    }
    return n;
}
static int u64cmp(const void *a, const void *b) { const u64 x = *(const u64 *)a, y = *(const u64 *)b; return x < y ? -1 : x > y; }
/* rules/common.py calls_to_import: calls of the import's PLT stub, plus calls of `jmp stub` thunks; sorted */
static int bscan_import_calls(const struct bscan *s, const char *nid, u64 *out, int cap)
{
    u64 stub = 0; int have = 0;
    for (int q = 0; q < s->np && !have; ++q) if (nid_is(s->pname[q], nid)) { stub = s->pva[q]; have = 1; }
    if (!have) return 0;
    int n = bscan_calls_to(s, stub, out, cap); if (n > cap) n = cap;
    /* every distinct call target t that is a `jmp stub` thunk (np.unique), then its callers */
    u64 thunks[64]; int nt = 0;
    for (u64 i = 0; i + 5 <= s->clen; ++i) {
        if (s->code[i] != 0xE8) continue;
        int32_t d; memcpy(&d, s->code + i + 1, 4);
        const u64 t = s->cva + i + 5 + (u64)(long long)d;
        if (t == stub || t < s->cva || t >= s->cva + s->clen - 5 || s->code[t - s->cva] != 0xE9) continue;
        int32_t d2; memcpy(&d2, s->code + (t - s->cva) + 1, 4);
        if (t + 5 + (u64)(long long)d2 != stub) continue;
        int seen = 0; for (int q = 0; q < nt; ++q) if (thunks[q] == t) seen = 1;
        if (!seen && nt < 64) thunks[nt++] = t;
    }
    for (int q = 0; q < nt && n < cap; ++q) { const int m = bscan_calls_to(s, thunks[q], out + n, cap - n); n += m < cap - n ? m : cap - n; }
    qsort(out, (size_t)n, sizeof *out, u64cmp);
    return n;
}
enum { RS_PATCH = 1, RS_DONE = 2, RS_UNKNOWN = 3 };
struct rrow { u64 call, va; int status, len; long long imm; };
static int ends_rbp_slot(const char *op, char *slot, size_t cap)
{   /* re.search(r"\[rbp - 0x[0-9a-f]+\]$") */
    const size_t l = strlen(op);
    if (l < 12 || op[l - 1] != ']') return 0;
    const char *st = strrchr(op, '[');
    if (!st || strncmp(st, "[rbp - 0x", 9)) return 0;
    const char *h = st + 9; if (h >= op + l - 1) return 0;
    for (const char *q = h; q < op + l - 1; ++q) if (!((*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'f'))) return 0;
    snprintf(slot, cap, "%.*s", (int)(op + l - st), st);
    return 1;
}
static int helper_store(const char *op)
{   /* r"qword ptr \[(rax|rdi)\], 0x(30|28)$" (search: anywhere, anchored at the end) */
    const char *const pats[] = {"qword ptr [rax], 0x30", "qword ptr [rax], 0x28", "qword ptr [rdi], 0x30", "qword ptr [rdi], 0x28", 0};
    const size_t l = strlen(op);
    for (int i = 0; pats[i]; ++i) { const size_t pl = strlen(pats[i]); if (l >= pl && !strcmp(op + l - pl, pats[i])) return 1; }
    return 0;
}
/* gamepresets.py _helper_sites: the init-helper form; 1 + out fields, or 0 */
static int gp_helper(const struct bscan *s, const px_func *fn, int k, const u64 *gp_calls, int ngp, u64 *va, int *len, long long *imm, unsigned char *enc)
{
    int hj = -1;
    for (int j = k - 1; j >= 0; --j) if (!strcmp(fn->insns[j].mnemonic, "call")) { hj = j; break; }
    if (hj < 0) return 0;
    const px_insn *h = &fn->insns[hj];
    if (!h->has_target || bscan_is_stub(s, h->target)) return 0;
    char slots[2][64];
    const char *regs[2] = {"rdi", "rsi"};
    const int hi = px_index(fn, h->address);
    for (int q = 0; q < 2; ++q) {
        const int j = px_last_write(fn, regs[q], k, -1);
        if (j < 0 || j <= hi) return 0;
        const px_insn *in = &fn->insns[j];
        if ((strcmp(in->mnemonic, "mov") && strcmp(in->mnemonic, "lea")) || !ends_rbp_slot(in->op_str, slots[q], sizeof slots[q])) return 0;
    }
    for (int j = hi + 1; j < k; ++j) if (fn->insns[j].mem_store && (strstr(fn->insns[j].op_str, slots[0]) || strstr(fn->insns[j].op_str, slots[1]))) return 0;
    uint8_t buf[0x400]; bscan_read((void *)s, h->target, buf, sizeof buf);
    px_insn *hf = NULL; const int nh = px_decode(buf, sizeof buf, h->target, &hf);
    int body = -1;
    for (int q = 0; q < nh; ++q) if (!strcmp(hf[q].mnemonic, "ret") || !strcmp(hf[q].mnemonic, "ud2")) { body = q + 1; break; }
    if (body < 0) { free(hf); return 0; }
    int n_len = 0, n_st = 0, st = -1;
    for (int q = 0; q < body; ++q) {
        if (!strcmp(hf[q].mnemonic, "mov") && !strcmp(hf[q].op_str, "edx, 0x30")) n_len++;
        if (!strcmp(hf[q].mnemonic, "mov") && helper_store(hf[q].op_str)) { n_st++; st = q; }
    }
    if (n_len != 1 || n_st != 1) { free(hf); return 0; }
    u64 callers[256]; const int nc = bscan_calls_to(s, h->target, callers, 256);
    if (!nc || nc > 256) { free(hf); return 0; }
    for (int c = 0; c < nc; ++c) {
        px_func cf; if (px_function_at(bscan_read, (void *)s, callers[c], 0x6000, &cf)) { free(hf); return 0; }
        const int ci = px_index(&cf, callers[c]);
        if (ci < 0) { px_func_free(&cf); free(hf); return 0; }
        int ok = 0;
        for (int q = ci + 1; q < cf.n && q < ci + 24; ++q) {
            int isgp = 0; for (int g = 0; g < ngp; ++g) if (gp_calls[g] == cf.insns[q].address) isgp = 1;
            if (isgp) { ok = 1; break; }
            if (!strcmp(cf.insns[q].mnemonic, "ret") || !strcmp(cf.insns[q].mnemonic, "ud2")) break;
        }
        px_func_free(&cf);
        if (!ok) { free(hf); return 0; }
    }
    *va = hf[st].address; *len = hf[st].size; *imm = hf[st].x86.operands[1].imm; memcpy(enc, hf[st].bytes, 16);
    free(hf);
    return 1;
}
static int rule_gamepresets(const struct bscan *s, struct rrow *rows, int cap)
{
    u64 calls[256]; int nc = bscan_import_calls(s, "-sD02mFDBh4", calls, 256); if (nc > 256) nc = 256;
    int n = 0;
    for (int c = 0; c < nc && n < cap; ++c) {
        struct rrow *r = &rows[n++]; memset(r, 0, sizeof *r); r->call = calls[c];
        px_func fn; px_function_at(bscan_read, (void *)s, calls[c], 0x6000, &fn);
        const int k = px_index(&fn, calls[c]);
        if (k < 0) { r->status = RS_UNKNOWN; px_func_free(&fn); continue; }
        px_flow fl; px_flow_scan(&fn, k, &fl);
        const px_loc req = px_flow_resolve(&fl, "rsi");
        int n30 = 0, n28 = 0, i30 = -1, i28 = -1, nst = 0;
        for (int q = 0; q < fl.nstores; ++q) {
            const px_store *st = &fl.stores[q];
            if (!px_tok_eq(st->base, req.base) || st->off != req.off || st->size != 8 || !st->has_imm || (st->imm != 0x30 && st->imm != 0x28)) continue;
            nst++;
            if (st->imm == 0x30) { n30++; i30 = q; } else { n28++; i28 = q; }
        }
        if (n30 == 1 && !n28) {
            const px_insn *in = fl.stores[i30].insn;
            if (in->size >= 4 && !memcmp(in->bytes + in->size - 4, "\x30\x00\x00\x00", 4)) { r->status = RS_PATCH; r->va = in->address; r->len = in->size; }
            else r->status = RS_UNKNOWN;
        } else if (n28 == 1 && !n30) { r->status = RS_DONE; r->va = fl.stores[i28].insn->address; r->len = fl.stores[i28].insn->size; }
        else if (!nst) {
            u64 va; int len; long long imm; unsigned char enc[16];
            const int got = gp_helper(s, &fn, k, calls, nc, &va, &len, &imm, enc);
            if (got && imm == 0x30 && len >= 4 && !memcmp(enc + len - 4, "\x30\x00\x00\x00", 4)) { r->status = RS_PATCH; r->va = va; r->len = len; }
            else if (got && imm == 0x28) { r->status = RS_DONE; r->va = va; r->len = len; }
            else r->status = RS_UNKNOWN;
        } else r->status = RS_UNKNOWN;
        px_flow_free(&fl); px_func_free(&fn);
    }
    return n;
}
static int rule_savedata_prepare(const struct bscan *s, struct rrow *rows, int cap)
{
    u64 calls[256]; int nc = bscan_import_calls(s, "sDCBrmc61XU", calls, 256); if (nc > 256) nc = 256;
    int n = 0;
    for (int c = 0; c < nc && n < cap; ++c) {
        struct rrow r; memset(&r, 0, sizeof r); r.call = calls[c];
        px_func fn; px_function_at(bscan_read, (void *)s, calls[c], 0x6000, &fn);
        const int k = px_index(&fn, calls[c]);
        if (k < 0) { r.status = RS_UNKNOWN; rows[n++] = r; px_func_free(&fn); continue; }
        px_flow fl; px_flow_scan(&fn, k, &fl);
        const px_loc req = px_flow_resolve(&fl, "rsi");
        const int64_t lo = req.off + 4, hi = req.off + 8;
        int ncand = 0, cand = -1, nnz = 0, nother = 0, other = -1, nzero = 0, zero0 = -1;
        for (int q = 0; q < fl.nstores; ++q) {
            const px_store *st = &fl.stores[q];
            if (!px_tok_eq(st->base, req.base) || !(st->off < hi && st->off + st->size > lo)) continue;   /* ov */
            if (!st->zero) nnz++;
            if (st->size == 4 && st->off == lo && st->has_imm) {   /* exact */
                if (st->imm == 2 || st->imm == 3 || st->imm == 6) { ncand++; if (cand < 0) cand = q; }
                else if (st->imm != 0) { nother++; if (other < 0) other = q; }
                else { nzero++; if (zero0 < 0) zero0 = q; }
            }
        }
        int emit = 1;
        if (ncand > 1) r.status = RS_UNKNOWN;
        else if (ncand == 1) {
            const px_store *st = &fl.stores[cand]; const px_insn *in = st->insn;
            unsigned char le[4] = {(unsigned char)st->imm, 0, 0, 0};
            int vz = 0;
            if (st->imm == 3) for (int q = 0; q < fl.nstores; ++q) {
                const px_store *z = &fl.stores[q];
                if (px_tok_eq(z->base, req.base) && z->off < hi && z->off + z->size > lo && z->zero && z->size >= 16 && z->idx < st->idx && z->off <= lo && z->off + z->size >= hi) vz = 1;
            }
            if (nnz != 1) r.status = RS_UNKNOWN;
            else if (in->size < 4 || memcmp(in->bytes + in->size - 4, le, 4)) r.status = RS_UNKNOWN;
            else if (st->imm == 3 && !vz) r.status = RS_UNKNOWN;
            else { r.status = RS_PATCH; r.va = in->address; r.len = in->size; r.imm = st->imm; }
        }
        else if (nother) r.status = RS_UNKNOWN;
        else if (nzero && nnz == 0) { r.status = RS_DONE; r.va = fl.stores[zero0].insn->address; r.len = fl.stores[zero0].insn->size; }
        else emit = 0;   /* no row */
        if (emit) rows[n++] = r;
        px_flow_free(&fl); px_func_free(&fn);
    }
    return n;
}
/* mapflex_flags.py sites(): `mov ecx, 0x8000` (b9 00 80 00 00) as the last write of rcx within the 12 instructions
 * before a call of the flexible-memory import (either NID), function_at max 0x2000; sorted VAs */
static int rule_mapflex(const struct bscan *s, u64 *out, int cap)
{
    static const char *const NIDS[2] = {"IWIBBdTHit4", "4h6F1LLbTiw"};
    u64 tg[2]; int nt = 0;
    for (int q = 0; q < 2; ++q)
        for (int z = 0; z < s->np; ++z) if (nid_is(s->pname[z], NIDS[q])) { int dup = 0; for (int w = 0; w < nt; ++w) if (tg[w] == s->pva[z]) dup = 1; if (!dup) tg[nt++] = s->pva[z]; break; }
    int n = 0;
    for (int q = 0; q < nt; ++q) {
        u64 calls[512]; int nc = bscan_calls_to(s, tg[q], calls, 512); if (nc > 512) nc = 512;
        for (int c = 0; c < nc; ++c) {
            px_func fn; if (px_function_at(bscan_read, (void *)s, calls[c], 0x2000, &fn)) continue;
            const int k = px_index(&fn, calls[c]);
            if (k >= 0) {
                const int j = px_last_write(&fn, "rcx", k, k - 12 > -1 ? k - 12 : -1);
                if (j >= 0 && fn.insns[j].size == 5 && !memcmp(fn.insns[j].bytes, "\xb9\x00\x80\x00\x00", 5) && n < cap) out[n++] = fn.insns[j].address;
            }
            px_func_free(&fn);
        }
    }
    qsort(out, (size_t)n, sizeof *out, u64cmp);
    return n;
}
/* wwise71.py: AkChannelConfig 7.1.4 (0x2d63f10c) as the immediate of mov r32/m32 or movabs (two packed) -> 7.1 */
struct wrow { u64 ins, imm; int n; };
static int ww_table_arm(struct bctx *b, const struct bview *v, u64 base, u64 va)
{
    unsigned char data[24]; bv_read(b, v, va - base - 8, data, 24);
    px_insn *ins = NULL; const int ni = px_decode(data + 8, 16, va, &ins);
    const int jmp2 = ni >= 2 && !strcmp(ins[1].mnemonic, "jmp");
    free(ins);
    if (!jmp2) return 0;
    for (int bi = 0; bi < 2; ++bi) {
        const int back = bi ? 5 : 2;
        px_insn *pv = NULL; const int np = px_decode(data + 8 - back, (size_t)back, va - (u64)back, &pv);
        const int hit = np > 0 && !strcmp(pv[0].mnemonic, "jmp") && pv[0].size == back;
        free(pv);
        if (hit) return 1;
    }
    return 0;
}
static int rule_wwise(struct bctx *b, const struct bview *v, u64 base, struct wrow *out, int cap)
{
    static const unsigned char N4[4] = {0x0c, 0xf1, 0x63, 0x2d};
    int n = 0;
    for (int j = 0; j < v->phnum; ++j) {
        const unsigned char *p = v->ph + 0x38 * j;
        if (bp_u32(p) != 1 || !(bp_u32(p + 4) & 1)) continue;
        u64 so, sz; if (!bv_seg(v, j, &so, &sz) || sz > (512u << 20)) continue;
        unsigned char *seg = malloc(sz ? sz : 1);
        if (!seg || cb_read_raw(b, v->node, so, seg, sz) != (long long)sz) { free(seg); continue; }
        const u64 sva = base + bp_u64(p + 0x10);
        u64 seen[64]; int nseen = 0;
        for (u64 i = 0; i + 4 <= sz && n < cap; ++i) {
            if (memcmp(seg + i, N4, 4)) continue;
            int skip = 0; for (int q = 0; q < nseen; ++q) if (seen[q] == i) skip = 1;
            if (skip) continue;
            for (int back = 1; back < 12; ++back) {
                if ((long long)i - back < 0) break;
                const u64 st = i - (u64)back;
                const size_t len = sz - st < 16 ? (size_t)(sz - st) : 16;
                px_insn *ins = NULL; const int ni = px_decode(seg + st, len, sva + st, &ins);
                if (ni <= 0) { free(ins); continue; }
                const px_insn x = ins[0]; free(ins);
                const int movabs = !strcmp(x.mnemonic, "movabs");
                if ((strcmp(x.mnemonic, "mov") && !movabs) || x.size < back + 4) continue;
                const u64 io = st + x.size - (movabs ? 8 : 4);
                if (movabs && io + 8 <= sz && !memcmp(seg + io, N4, 4) && !memcmp(seg + io + 4, N4, 4)) {
                    out[n].ins = x.address; out[n].imm = x.address + x.size - 8; out[n].n = 2; n++;
                    if (nseen < 63) { seen[nseen++] = i; seen[nseen++] = i + 4; }
                    break;
                }
                if (!movabs && io + 4 <= sz && !memcmp(seg + io, N4, 4) && st + x.size == i + 4) {
                    out[n].ins = x.address; out[n].imm = x.address + x.size - 4; out[n].n = 1; n++;
                    if (nseen < 64) seen[nseen++] = i;
                    break;
                }
            }
        }
        free(seg);
    }
    /* drop single configs inside a packed pair, then lookup-table arms */
    int m = 0;
    for (int q = 0; q < n; ++q) {
        int inbig = 0;
        if (out[q].n != 2) for (int z = 0; z < n; ++z) if (out[z].n == 2 && out[z].imm <= out[q].imm && out[q].imm < out[z].imm + 8) inbig = 1;
        if (inbig) continue;
        out[m++] = out[q];
    }
    int k = 0;
    for (int q = 0; q < m; ++q) if (!ww_table_arm(b, v, base, out[q].ins)) out[k++] = out[q];
    return k;
}
/* is_wwise_game: any binary whose path matches (^|/)ak\w+\.prx$ (case as ps5bp: lowercase "ak") */
static int ww_name(const char *nm)
{
    const size_t l = strlen(nm);
    if (l < 7 || strncmp(nm, "ak", 2) || strcmp(nm + l - 4, ".prx")) return 0;
    for (size_t q = 2; q < l - 4; ++q) { const char c = nm[q]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return 0; }
    return 1;
}
/* ---- savedata_mount.py (sceSaveDataMount3 "ZP4e7rlzOUk"): param +0x18 = -1 -> 0. Direct detector (lea rdi / one
 * register copy; read-only mounts left alone), flow detector for the calls it cannot settle (regflow + callers, two
 * levels), Unity SaveData.prx vector copy -> 8-byte copy. detect() order and dedup kept. ---- */
enum { SD_UNKNOWN = 0, SD_UNFIXED, SD_ZERO, SD_OTHER };
enum { RS_NONE = 4 };
struct sdrow { u64 call, store; int len, state, has_mode; long long mode; };
struct sfrow { u64 call, va; int status, len; };
/* re.search(r"\[(\w+)(?: ([+-]) (0x[0-9a-f]+|\d+))?\]", op_str) -> (reg, signed offset) */
static int sd_slot(const char *op, char *reg, long long *off)
{
    for (const char *p = strchr(op, '['); p; p = strchr(p + 1, '[')) {
        const char *q = p + 1, *r0 = q;
        while ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_') ++q;
        if (q == r0 || q - r0 > 15) continue;
        long long o = 0; const char *e = q;
        if ((q[0] == ' ' && (q[1] == '+' || q[1] == '-') && q[2] == ' ')) {
            const char *n = q + 3, *n0;
            if (n[0] == '0' && n[1] == 'x') { n0 = n + 2; n = n0; while ((*n >= '0' && *n <= '9') || (*n >= 'a' && *n <= 'f')) ++n; if (n == n0 || *n != ']') goto plain; o = (long long)strtoull(n0, NULL, 16); }
            else { n0 = n; while (*n >= '0' && *n <= '9') ++n; if (n == n0 || *n != ']') goto plain; o = (long long)strtoull(n0, NULL, 10); }
            if (q[1] == '-') o = -o;
            e = n;
        } else {
        plain:
            if (*q != ']') continue;
            o = 0; e = q;
        }
        if (*e != ']') continue;
        snprintf(reg, 16, "%.*s", (int)(q - r0), r0); *off = o;
        return 1;
    }
    return 0;
}
static int sd_direct(const struct bscan *s, struct sdrow *rows, int cap)
{
    u64 calls[256]; int nc = bscan_import_calls(s, "ZP4e7rlzOUk", calls, 256); if (nc > 256) nc = 256;
    int n = 0;
    for (int c = 0; c < nc && n < cap; ++c) {
        px_func fn; if (px_function_at(bscan_read, (void *)s, calls[c], 0x6000, &fn)) continue;
        const int k = px_index(&fn, calls[c]);
        if (k < 0) { px_func_free(&fn); continue; }
        struct sdrow *rw = &rows[n++]; memset(rw, 0, sizeof *rw); rw->call = calls[c];
        char ar[3][16]; long long ao[3]; int na = 0;
        snprintf(ar[na], 16, "rdi"); ao[na++] = 0;
        int j = px_last_write(&fn, "rdi", k, -1);
        const px_insn *src = j >= 0 ? &fn.insns[j] : NULL;
        if (src && !strcmp(src->mnemonic, "mov") && src->reads.n == 1) {
            snprintf(ar[na], 16, "%s", src->reads.r[0]); ao[na++] = 0;
            const int j2 = px_last_write(&fn, src->reads.r[0], j, -1);
            src = j2 >= 0 ? &fn.insns[j2] : NULL;
        }
        if (!src || strcmp(src->mnemonic, "lea")) { rw->state = SD_UNKNOWN; px_func_free(&fn); continue; }
        char sr[16]; long long so;
        if (sd_slot(src->op_str, sr, &so)) { snprintf(ar[na], 16, "%s", sr); ao[na++] = so; }
        const px_insn *hit = NULL;
        for (int q = 0; q < k; ++q) {
            const px_insn *in = &fn.insns[q];
            if (!in->mem_store || strcmp(in->mnemonic, "mov")) continue;
            char r2[16]; long long o2;
            if (!sd_slot(in->op_str, r2, &o2)) continue;
            for (int a = 0; a < na; ++a) {
                if (!strcmp(r2, ar[a]) && o2 == ao[a] + 0x18) hit = in;
                if (!strcmp(r2, ar[a]) && o2 == ao[a] + 0x20) {
                    rw->has_mode = in->x86.op_count == 2 && in->x86.operands[1].type == X86_OP_IMM;
                    rw->mode = rw->has_mode ? in->x86.operands[1].imm : 0;
                }
            }
        }
        if (!hit) { rw->state = SD_UNKNOWN; px_func_free(&fn); continue; }
        const int isimm = hit->x86.op_count == 2 && hit->x86.operands[1].type == X86_OP_IMM;
        const long long imm = isimm ? hit->x86.operands[1].imm : 0;
        rw->store = hit->address; rw->len = hit->size;
        rw->state = (isimm && imm == -1 && hit->size >= 4 && !memcmp(hit->bytes + hit->size - 4, "\xff\xff\xff\xff", 4)) ? SD_UNFIXED : (isimm && imm == 0) ? SD_ZERO : SD_OTHER;
        px_func_free(&fn);
    }
    return n;
}
static int sd_state_here(const px_flow *fl, px_tok tok, int64_t roff, u64 *va, int *len)
{
    const int64_t lo = roff + 0x18, hi = roff + 0x20;
    int nex = 0, ex = -1, m1 = 0, z0 = 0, blk = 0;
    for (int q = 0; q < fl->nstores; ++q) {
        const px_store *st = &fl->stores[q];
        if (!px_tok_eq(st->base, tok)) continue;
        if (!st->zero && st->off <= roff + 0x10 && st->off + st->size >= roff + 0x18) blk = 1;
        if (!(st->off < hi && st->off + st->size > lo)) continue;
        if (st->size == 8 && st->off == lo) { nex++; ex = q; if (st->has_imm && st->imm == -1) m1++; if (st->has_imm && st->imm == 0) z0++; }
    }
    if (!m1 && !z0) return RS_NONE;
    if (m1 + z0 != 1 || nex != 1) return RS_UNKNOWN;
    for (int q = 0; q < fl->nstores; ++q) {
        const px_store *st = &fl->stores[q];
        if (q == ex || !px_tok_eq(st->base, tok) || !(st->off < hi && st->off + st->size > lo)) continue;
        if (!(st->zero && st->idx < fl->stores[ex].idx)) return RS_UNKNOWN;
    }
    if (!blk) return RS_UNKNOWN;
    const px_insn *in = fl->stores[ex].insn;
    if (m1) {
        if (in->size < 4 || memcmp(in->bytes + in->size - 4, "\xff\xff\xff\xff", 4)) return RS_UNKNOWN;
        *va = in->address; *len = in->size; return RS_PATCH;
    }
    *va = in->address; *len = in->size; return RS_DONE;
}
static int sd_request_states(const struct bscan *s, const px_func *fn, int k, const char *reg, int64_t delta, int depth,
                             const u64 *seen, int nseen, u64 call, struct sfrow *out, int n, int cap)
{
    if (n >= cap) return n;
    px_flow fl; px_flow_scan(fn, k, &fl);
    const px_loc l = px_flow_resolve(&fl, reg);
    const int64_t roff = l.off + delta;
    u64 va = 0; int len = 0;
    const int st = sd_state_here(&fl, l.base, roff, &va, &len);
    px_flow_free(&fl);
    struct sfrow r; memset(&r, 0, sizeof r); r.call = call; r.status = st; r.va = va; r.len = len;
    if (st != RS_NONE) { out[n++] = r; return n; }
    static const char *const ARGS[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9", 0};
    int isarg = 0; for (int q = 0; ARGS[q]; ++q) if (!strcmp(l.base.reg, ARGS[q])) isarg = 1;
    if (l.base.ver != 0 || !isarg) { out[n++] = r; return n; }
    int inseen = 0; for (int q = 0; q < nseen; ++q) if (seen[q] == fn->start) inseen = 1;
    if (depth >= 2 || inseen) { r.status = RS_UNKNOWN; out[n++] = r; return n; }
    u64 callers[256]; int ncl = bscan_calls_to(s, fn->start, callers, 256); if (ncl > 256) ncl = 256;
    if (!ncl) { r.status = RS_UNKNOWN; out[n++] = r; return n; }
    u64 seen2[8]; int ns2 = 0; for (int q = 0; q < nseen && q < 7; ++q) seen2[ns2++] = seen[q]; seen2[ns2++] = fn->start;
    for (int c = 0; c < ncl && n < cap; ++c) {
        px_func cf; if (px_function_at(bscan_read, (void *)s, callers[c], 0x6000, &cf)) continue;
        const int ci = px_index(&cf, callers[c]);
        if (ci < 0) { struct sfrow u; memset(&u, 0, sizeof u); u.call = call; u.status = RS_UNKNOWN; out[n++] = u; px_func_free(&cf); continue; }
        n = sd_request_states(s, &cf, ci, l.base.reg, roff, depth + 1, seen2, ns2, call, out, n, cap);
        px_func_free(&cf);
    }
    return n;
}
static int sd_flow(const struct bscan *s, const u64 *only, int nonly, struct sfrow *out, int cap)
{
    u64 calls[256]; int nc = bscan_import_calls(s, "ZP4e7rlzOUk", calls, 256); if (nc > 256) nc = 256;
    int n = 0;
    for (int c = 0; c < nc && n < cap; ++c) {
        if (only) { int in = 0; for (int q = 0; q < nonly; ++q) if (only[q] == calls[c]) in = 1; if (!in) continue; }
        px_func fn; if (px_function_at(bscan_read, (void *)s, calls[c], 0x6000, &fn)) continue;
        const int k = px_index(&fn, calls[c]);
        if (k < 0) { struct sfrow u; memset(&u, 0, sizeof u); u.call = calls[c]; u.status = RS_UNKNOWN; out[n++] = u; px_func_free(&fn); continue; }
        n = sd_request_states(s, &fn, k, "rdi", 0, 0, NULL, 0, calls[c], out, n, cap);
        px_func_free(&fn);
    }
    return n;
}
/* Unity SaveData.prx: the 16-byte blocks+systemBlocks vector copy (three register forms) */
struct sdu { int status; u64 va; unsigned char old[16], nw[16]; int len; };
static int sd_unity_proof(const struct bscan *s, u64 va, int store_off)
{   /* 0 = proved */
    px_func fn; if (px_function_at(bscan_read, (void *)s, va, 0x6000, &fn)) return 1;
    const int k = px_index(&fn, va);
    int bad = k < 0 || k + 1 >= fn.n;
    const px_insn *st = bad ? NULL : &fn.insns[k + 1];
    if (!bad && st->address != va + (u64)store_off) bad = 1;
    if (!bad) for (int q = 0; q < fn.n; ++q) if (fn.insns[q].has_target && va < fn.insns[q].target && fn.insns[q].target < st->address + st->size) { bad = 1; break; }
    px_flow fl; memset(&fl, 0, sizeof fl); px_loc loc; memset(&loc, 0, sizeof loc);
    if (!bad) {
        px_flow_scan(&fn, k + 1, &fl);
        const cs_x86_op *o = &st->x86.operands[0];
        if (st->x86.op_count < 1 || o->type != X86_OP_MEM || o->mem.base == X86_REG_INVALID || o->mem.index != X86_REG_INVALID || o->mem.base == X86_REG_RIP) bad = 1;
        else { char bn[8]; px_canon(cs_reg_name(px_handle(), o->mem.base), bn); loc = px_flow_resolve(&fl, bn); loc.off += o->mem.disp; }
    }
    if (!bad) {
        u64 calls[256]; int nc = bscan_import_calls(s, "ZP4e7rlzOUk", calls, 256); if (nc > 256) nc = 256;
        const u64 fend = fn.n ? fn.insns[fn.n - 1].address + fn.insns[fn.n - 1].size : fn.start;
        u64 call = 0; int have = 0;
        for (int c = 0; c < nc; ++c) if (fn.start <= calls[c] && calls[c] < fend && calls[c] > va && (!have || calls[c] < call)) { call = calls[c]; have = 1; }
        const int ci = have ? px_index(&fn, call) : -1;
        if (ci < 0) bad = 1;
        else {
            px_flow cfl; px_flow_scan(&fn, ci, &cfl);
            const px_loc rl = px_flow_resolve(&cfl, "rdi");
            if (!px_tok_eq(rl.base, loc.base) || rl.off != loc.off - 0x10) bad = 1;
            px_flow_free(&cfl);
        }
    }
    if (!bad) {
        const int64_t lo = loc.off + 8, hi = loc.off + 16;
        int nov = 0, allz = 1, lastz = 0;
        for (int q = 0; q < fl.nstores; ++q) {
            const px_store *x = &fl.stores[q];
            if (!px_tok_eq(x->base, loc.base) || !(x->off < hi && x->off + x->size > lo)) continue;
            nov++; if (!x->zero) allz = 0; lastz = x->zero;
        }
        if (!nov || !lastz || !allz) bad = 1;
    }
    px_flow_free(&fl); px_func_free(&fn);
    return bad;
}
static int sd_unity(const struct bscan *s, struct sdu *out)
{   /* 0 = no row, 1 = one row in *out */
    static const struct { const char *form; unsigned char pre[10]; int pl; unsigned char rep[8]; int rl; int nops; } P[3] = {
        {"rbx", {0xc5, 0xf8, 0x10, 0x43, 0x30, 0xc5, 0xf8, 0x11, 0x84, 0x24}, 10, {0x48, 0x8b, 0x43, 0x30, 0x48, 0x89, 0x84, 0x24}, 8, 2},
        {"r14", {0xc4, 0xc1, 0x78, 0x10, 0x46, 0x30, 0xc5, 0xf8, 0x11, 0x85}, 10, {0x49, 0x8b, 0x46, 0x30, 0x48, 0x89, 0x85}, 7, 3},
        {"r15", {0xc4, 0xc1, 0x78, 0x10, 0x47, 0x30, 0xc5, 0xf8, 0x11, 0x85}, 10, {0x49, 0x8b, 0x47, 0x30, 0x48, 0x89, 0x85}, 7, 3}};
    int hits = 0; struct sdu h; memset(&h, 0, sizeof h); int form = -1;
    for (int f = 0; f < 3; ++f)   /* PATCH forms (finditer: non-overlapping) */
        for (u64 i = 0; i + (u64)P[f].pl + 4 <= s->clen; ) {
            if (memcmp(s->code + i, P[f].pre, (size_t)P[f].pl)) { ++i; continue; }
            if (!hits) { h.status = RS_PATCH; h.va = s->cva + i; h.len = P[f].pl + 4; memcpy(h.old, s->code + i, (size_t)h.len);
                         memcpy(h.nw, P[f].rep, (size_t)P[f].rl); memcpy(h.nw + P[f].rl, s->code + i + P[f].pl, 4); memset(h.nw + P[f].rl + 4, 0x90, (size_t)P[f].nops); form = f; }
            hits++; i += (u64)P[f].pl + 4;
        }
    for (int f = 0; f < 3; ++f)   /* DONE forms: replacement prefix, 4 bytes, the nops */
        for (u64 i = 0; i + (u64)P[f].rl + 4 + (u64)P[f].nops <= s->clen; ) {
            int m = !memcmp(s->code + i, P[f].rep, (size_t)P[f].rl);
            for (int z = 0; m && z < P[f].nops; ++z) if (s->code[i + (u64)P[f].rl + 4 + (u64)z] != 0x90) m = 0;
            if (!m) { ++i; continue; }
            if (!hits) { h.status = RS_DONE; h.va = s->cva + i; form = f; }
            hits++; i += (u64)P[f].rl + 4 + (u64)P[f].nops;
        }
    if (!hits) return 0;
    if (hits > 1) { memset(out, 0, sizeof *out); out->status = RS_UNKNOWN; return 1; }
    if (h.status == RS_PATCH && sd_unity_proof(s, h.va, form == 0 ? 5 : 6)) { const u64 va = h.va; memset(out, 0, sizeof *out); out->status = RS_UNKNOWN; out->va = va; return 1; }
    *out = h;
    return 1;
}
/* detect(): the findings of one binary in ps5bp's order. kinds: 'R' read-only, 'P' patch (-1 store), 'D' done,
 * 'U' unknown, 'O' built outside, 'Q' Unity patch, 'E' Unity done, 'V' Unity unknown, 'N' Unity not recognised */
struct sdf { char kind; u64 va; int len; struct sdu u; };
static int sd_detect(const struct bscan *s, int unity_path, struct sdf *out, int cap)
{
    static struct sdrow direct[256]; const int nd = sd_direct(s, direct, 256);
    u64 have[512]; int nh = 0, n = 0;
    for (int q = 0; q < nd && n < cap; ++q) {
        const struct sdrow *d = &direct[q];
        if (d->state != SD_UNFIXED) continue;
        if (nh < 512) have[nh++] = d->store;
        out[n].kind = (d->has_mode && d->mode == 1) ? 'R' : 'P'; out[n].va = d->store; out[n].len = d->len; n++;
    }
    u64 pend[256]; int np = 0;
    for (int q = 0; q < nd; ++q) if (direct[q].state == SD_UNKNOWN && np < 256) pend[np++] = direct[q].call;
    static struct sfrow fr[1024]; const int nf = np ? sd_flow(s, pend, np, fr, 1024) : 0;
    for (int q = 0; q < np && n < cap; ++q) {
        int nrows = 0, shown = 0;
        for (int z = 0; z < nf && n < cap; ++z) {
            if (fr[z].call != pend[q] || fr[z].status == RS_NONE) continue;
            nrows++;
            int inh = 0; for (int w = 0; w < nh; ++w) if (have[w] == fr[z].va) inh = 1;
            if (fr[z].status == RS_PATCH && !inh) { if (nh < 512) have[nh++] = fr[z].va; out[n].kind = 'P'; out[n].va = fr[z].va; out[n].len = fr[z].len; n++; shown = 1; }
            else if (fr[z].status == RS_DONE && !inh) { if (nh < 512) have[nh++] = fr[z].va; out[n].kind = 'D'; out[n].va = fr[z].va; out[n].len = fr[z].len; n++; shown = 1; }
            else if (fr[z].status == RS_UNKNOWN) { out[n].kind = 'U'; out[n].va = 0; out[n].len = 0; n++; shown = 1; }
        }
        if (!shown && !nrows && n < cap) { out[n].kind = 'O'; out[n].va = pend[q]; out[n].len = 0; n++; }
    }
    if (unity_path && n < cap) {
        const int before = n;
        struct sdu u;
        if (sd_unity(s, &u)) {
            out[n].kind = u.status == RS_PATCH ? 'Q' : u.status == RS_DONE ? 'E' : 'V'; out[n].va = u.va; out[n].u = u; n++;
        } else if (before == 0) { out[n].kind = 'N'; out[n].va = 0; n++; }
    }
    return n;
}
static int sd_unity_name(const char *nm)
{   /* path.lower().endswith("savedata.prx") */
    const size_t l = strlen(nm); if (l < 12) return 0;
    char t[13]; for (int q = 0; q < 12; ++q) { char c = nm[l - 12 + (size_t)q]; t[q] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; } t[12] = 0;
    return !strcmp(t, "savedata.prx");
}
/* ---- frostbite_8ch.py: EA / Frostbite AudioOut2 12 -> 8 channels. Anchors (`mov dword [rbp-d], 0xc00` + `mov r9d,
 * 0x30c`, or an already-8ch `mov r9d, 0x208`) must match exactly one of three console-proved layouts (guards, branch
 * targets, every edit's pre-image); one unmatched anchor refuses the whole binary. ---- */
struct fbe { int rel; const char *old, *nw; };
struct fbv { const char *name; struct { int rel; const char *hx; } g[6]; int ng; struct { int rel, tgt; } br[2]; int nb; struct fbe e[4]; int ne; };
#define FB_EC_OLD "c78514ffffff000c0000"
#define FB_EC_NEW "c78514ffffff00080000"
#define FB_F0_OLD "c78510ffffff000c0000"
#define FB_F0_NEW "c78510ffffff00080000"
#define FB_A12 "41b90c030000"
#define FB_A8  "41b908020000"
#define FB_C12 "4181f90c030000"
#define FB_C8  "4181f908020000"
static const struct fbv FBV[3] = {
    {"EA_FORMAT_SLOT_RBP_M0xEC", {{-227, FB_EC_NEW}, {-203, FB_A8}, {-23, FB_C12}, {1883, FB_C8}, {1896, FB_C12}, {2049, "bb08000000"}}, 6,
     {{1890, 2049}, {1903, 2059}}, 2, {{-10, FB_EC_OLD, FB_EC_NEW}, {0, FB_A12, FB_A8}, {2059, FB_EC_OLD, FB_EC_NEW}, {2069, "bb0c000000", "bb08000000"}}, 4},
    {"EA_FORMAT_SLOT_RBP_M0xF0", {{-194, FB_A8}, {-188, FB_F0_NEW}, {-34, FB_C12}, {2231, FB_C8}, {2249, FB_C12}}, 5,
     {{2256, -10}}, 1, {{-10, FB_F0_OLD, FB_F0_NEW}, {0, FB_A12, FB_A8}, {2244, "b80c000000", "b808000000"}}, 3},
    {"EA_FORMAT_SLOT_RBP_M0xF0_STACKCHECK", {{-218, FB_A8}, {-212, FB_F0_NEW}, {-34, FB_C12}, {2227, FB_C8}, {2245, FB_C12}}, 5,
     {{2252, -10}}, 1, {{-10, FB_F0_OLD, FB_F0_NEW}, {0, FB_A12, FB_A8}, {2240, "b80c000000", "b808000000"}}, 3}};
static int fb_hex(const char *hx, unsigned char *out)
{
    int n = 0;
    for (; hx[0] && hx[1]; hx += 2) { unsigned v; sscanf(hx, "%2x", &v); out[n++] = (unsigned char)v; }
    return n;
}
static int fb_at(const unsigned char *seg, u64 len, long long i, const char *hx)
{
    unsigned char w[16]; const int n = fb_hex(hx, w);
    return i >= 0 && (u64)i + (u64)n <= len && !memcmp(seg + i, w, (size_t)n);
}
static int fb_match(const unsigned char *seg, u64 len, u64 va0, long long i, const struct fbv *v, int post)
{
    for (int q = 0; q < v->ng; ++q) if (!fb_at(seg, len, i + v->g[q].rel, v->g[q].hx)) return 0;
    for (int q = 0; q < v->ne; ++q) if (!fb_at(seg, len, i + v->e[q].rel, post ? v->e[q].nw : v->e[q].old)) return 0;
    for (int q = 0; q < v->nb; ++q) {
        const long long at = i + v->br[q].rel;
        if (at < 0 || (u64)at + 6 > len) return 0;
        px_insn *ins = NULL; const int ni = px_decode(seg + at, 6, va0 + (u64)at, &ins);
        const int ok = ni > 0 && ins[0].mnemonic[0] == 'j' && ins[0].has_target && ins[0].target == va0 + (u64)(i + v->br[q].tgt);
        free(ins);
        if (!ok) return 0;
    }
    return 1;
}
struct fbsite { u64 va; int variant, status; };
/* scan(): sites (PATCH / DONE) and unknown anchors, every executable PT_LOAD */
static int fb_scan(struct bctx *b, const struct bview *v, u64 base, struct fbsite *sites, int *nsites, u64 *unk, int *nunk, int cap)
{
    *nsites = 0; *nunk = 0;
    for (int j = 0; j < v->phnum; ++j) {
        const unsigned char *p = v->ph + 0x38 * j;
        if (bp_u32(p) != 1 || !(bp_u32(p + 4) & 1)) continue;
        u64 so, sz; if (!bv_seg(v, j, &so, &sz) || sz > (512u << 20)) continue;
        unsigned char *seg = malloc(sz ? sz : 1);
        if (!seg || cb_read_raw(b, v->node, so, seg, sz) != (long long)sz) { free(seg); continue; }
        const u64 va0 = base + bp_u64(p + 0x10);
        long long anc[512]; int post[512], na = 0;
        static const unsigned char LIKE_A[2] = {0xc7, 0x85}, LIKE_B[13] = {0xff, 0xff, 0xff, 0x00, 0x0c, 0x00, 0x00, 0x41, 0xb9, 0x0c, 0x03, 0x00, 0x00};
        for (u64 q = 0; q + 16 <= sz && na < 512; ) {   /* _LIKE.finditer: non-overlapping */
            if (!memcmp(seg + q, LIKE_A, 2) && !memcmp(seg + q + 3, LIKE_B, 13)) { anc[na] = (long long)q + 10; post[na++] = 0; q += 16; } else ++q;
        }
        for (u64 q = 0; q + 6 <= sz && na < 512; ++q) if (!memcmp(seg + q, "\x41\xb9\x08\x02\x00\x00", 6)) { anc[na] = (long long)q; post[na++] = 1; }
        for (int a = 0; a < na; ++a) {
            int hits = 0, hv = -1;
            for (int z = 0; z < 3; ++z) if (fb_match(seg, sz, va0, anc[a], &FBV[z], post[a])) { hits++; hv = z; }
            if (post[a] && !hits) continue;
            const u64 va = va0 + (u64)anc[a];
            if (hits != 1) { if (*nunk < cap) unk[(*nunk)++] = va; continue; }
            if (*nsites < cap) { sites[*nsites].va = va; sites[*nsites].variant = hv; sites[*nsites].status = post[a] ? RS_DONE : RS_PATCH; (*nsites)++; }
        }
        free(seg);
    }
    return 0;
}
/* the rows of one binary (CLI / tests) and the edits of the PATCH rows */
int pp_bp_rule_rows(const char *path, int which, u64 base, char *out, int cap)
{
    /* a single file: load the folder holding it, then pick the file by name */
    char dir[2048]; snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/'); const char *base_name = sl ? path + (sl - dir) + 1 : path;
    if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
    struct bctx b; char err[200];
    if (load(&b, dir, err, sizeof err)) { unload(&b); return -1; }
    int node = -1; for (int i = 1; i < b.t.count; ++i) if (!b.t.n[i].is_dir && b.t.n[i].parent == 0 && !strcmp(b.t.n[i].name, base_name)) { node = i; break; }
    int written = 0; out[0] = 0;
    struct bview v; struct bdyn d; struct bscan s;
    if (which == 5 && node > 0 && !bv_open(&b, node, &v)) {   /* frostbite-8ch: sites then unknown anchors */
        static struct fbsite fs[512]; static u64 fu[512]; int nsi, nun;
        fb_scan(&b, &v, base, fs, &nsi, fu, &nun, 512);
        for (int q = 0; q < nsi; ++q) written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%s %llx %s\n", fs[q].status == RS_PATCH ? "PATCH" : "DONE", fs[q].va, FBV[fs[q].variant].name);
        for (int q = 0; q < nun; ++q) written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "UNKNOWN %llx\n", fu[q]);
        unload(&b); return written;
    }
    if (which == 4 && node > 0 && !bv_open(&b, node, &v) && bdyn_parse(&b, &v, &d)) {   /* savedata-mount findings */
        int imp = 0;   /* detect(): only binaries importing sceSaveDataMount3 */
        for (u64 k = 0; d.syms && k < d.nsym && !imp; ++k) if (bdyn_imports(&d, k) && nid_is(bdyn_name(&d, k), "ZP4e7rlzOUk")) imp = 1;
        if (imp && d.has_str && d.syms && !bscan_open(&b, &v, &d, base, &s)) {
            static struct sdf f[512]; const int n = sd_detect(&s, sd_unity_name(base_name), f, 512);
            for (int q = 0; q < n; ++q) {
                const int nova = f[q].kind == 'U' || f[q].kind == 'V' || f[q].kind == 'N';   /* ps5bp reports no VA there */
                written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%c %llx", f[q].kind, nova ? 0ull : f[q].va);
                if (f[q].kind == 'Q') for (int z = 0; z < f[q].u.len; ++z) written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%s%02x", z ? "" : " ", f[q].u.nw[z]);
                written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "\n");
            }
            bscan_free(&s);
        }
        bdyn_free(&d); unload(&b); return written;
    }
    if (which == 3 && node > 0 && !bv_open(&b, node, &v)) {   /* wwise-71: "ins imm n" per line */
        static struct wrow w[1024]; const int n = rule_wwise(&b, &v, base, w, 1024);
        for (int q = 0; q < n; ++q) written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%llx %llx %d\n", w[q].ins, w[q].imm, w[q].n);
        unload(&b); return written;
    }
    if (node > 0 && !bv_open(&b, node, &v) && bdyn_parse(&b, &v, &d)) {
        if (d.has_str && d.syms && !bscan_open(&b, &v, &d, base, &s)) {
            if (which == 2) {   /* mapflex-flags: one VA per line */
                u64 va[512]; const int n = rule_mapflex(&s, va, 512);
                for (int q = 0; q < n; ++q) written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%llx\n", va[q]);
                bscan_free(&s); bdyn_free(&d); unload(&b); return written;
            }
            struct rrow rows[256]; const int n = which == 0 ? rule_gamepresets(&s, rows, 256) : rule_savedata_prepare(&s, rows, 256);
            for (int q = 0; q < n; ++q)
                written += snprintf(out + written, written < cap ? (size_t)(cap - written) : 0, "%s %llx %llx %d %lld\n",
                                    rows[q].status == RS_PATCH ? "PATCH" : rows[q].status == RS_DONE ? "DONE" : "UNKNOWN",
                                    rows[q].call, rows[q].va, rows[q].len, rows[q].imm);
            bscan_free(&s);
        }
        bdyn_free(&d);
    }
    unload(&b);
    return written;
}
/* ps5bp's extra edits of one binary: nid_retarget.txt (4h6F1LLbTiw -> IWIBBdTHit4 up to fw 7, in every binary that
 * imports it) and the tls-atexit rule (target below 11). Patches go to v only when plan. */
static int bp_binary_rules(struct bctx *b, int node, int major, int tls_ok, struct pp_bp_report *r, int plan,
                           struct bp_patch **v, int *n, int *cap)
{
    struct bview bv; struct bdyn d;
    if (bv_open(b, node, &bv) || !bdyn_parse(b, &bv, &d)) return 0;
    if (!d.has_str || !d.syms) { bdyn_free(&d); return 0; }
    if (major <= 7) {   /* retarget_imports: every imported full name of the old NID, every "\0name\0" in the string table */
        static const char OLD[] = "4h6F1LLbTiw", NEW[] = "IWIBBdTHit4";
        char done[16][160]; int nd = 0;
        for (u64 k = 0; k < d.nsym; ++k) {
            if (!bdyn_imports(&d, k)) continue;
            const char *full = bdyn_name(&d, k);
            if (!nid_is(full, OLD) || strlen(full) >= 158) continue;
            int seen = 0; for (int q = 0; q < nd; ++q) if (!strcmp(done[q], full)) seen = 1;
            if (seen || nd >= 16) continue;
            snprintf(done[nd++], sizeof done[0], "%s", full);
            const size_t fl = strlen(full);
            for (u64 i = 0; i + fl + 2 <= d.strsz; ++i) {
                if (d.strtab[i] != 0 || memcmp(d.strtab + i + 1, full, fl) || d.strtab[i + 1 + fl] != 0) continue;
                u64 fo;
                if (!bv_foff(&bv, d.strva + i + 1, &fo)) continue;
                r->retargets++;
                if (plan && bp_add(v, n, cap, node, fo, NEW, 11)) { bdyn_free(&d); return -1; }
            }
        }
    }
    if (tls_ok && major <= 4) {   /* gamepresets-28 + savedata-prepare: recommended up to 4.xx (ps5bp MAX_DECLARED / NEEDED_MAX) */
        const u64 base = (b->t.n[node].parent == 0 && !strcmp(b->t.n[node].name, "eboot.bin")) ? 0x400000ull : 0;   /* base_for */
        struct bscan sc;
        if (!bscan_open(b, &bv, &d, base, &sc)) {
            struct rrow rows[256];
            for (int rule = 0; rule < 2; ++rule) {
                const int n2 = rule == 0 ? rule_gamepresets(&sc, rows, 256) : rule_savedata_prepare(&sc, rows, 256);
                u64 seen[256]; int ns = 0;
                for (int q = 0; q < n2; ++q) {
                    const struct rrow *rw = &rows[q];
                    if (rw->status != RS_UNKNOWN) { int dup = 0; for (int z = 0; z < ns; ++z) if (seen[z] == rw->va) dup = 1; if (dup) continue; if (ns < 256) seen[ns++] = rw->va; }
                    if (rw->status == RS_DONE) { if (rule == 0) r->gp_done++; else r->sdp_done++; continue; }
                    if (rw->status == RS_UNKNOWN) { if (rule == 0) r->gp_unknown++; else r->sdp_unknown++; continue; }
                    /* PATCH: the last 4 bytes of the store's immediate, checked before writing (as b.patch does) */
                    const u64 at = rw->va + (u64)rw->len - 4 - base;
                    unsigned char old[4], want_old[4] = {0}, nw[4] = {0};
                    if (rule == 0) { want_old[0] = 0x30; nw[0] = 0x28; } else want_old[0] = (unsigned char)rw->imm;
                    u64 fo;
                    if (!bv_foff(&bv, at, &fo) || cb_read_raw(b, node, fo, old, 4) != 4 || memcmp(old, want_old, 4)) { if (rule == 0) r->gp_unknown++; else r->sdp_unknown++; continue; }
                    if (rule == 0) r->gp_fixed++; else r->sdp_fixed++;
                    if (plan && bp_add(v, n, cap, node, fo, nw, 4)) { bscan_free(&sc); bdyn_free(&d); return -1; }
                }
            }
            bscan_free(&sc);
        }
    }
    const u64 rbase = (b->t.n[node].parent == 0 && !strcmp(b->t.n[node].name, "eboot.bin")) ? 0x400000ull : 0;
    if (tls_ok && major <= 7) {   /* mapflex-flags: with the import retarget (<= 7), where the binary imports either NID */
        int imp = 0;
        for (u64 k = 0; k < d.nsym && !imp; ++k) if (bdyn_imports(&d, k) && (nid_is(bdyn_name(&d, k), "4h6F1LLbTiw") || nid_is(bdyn_name(&d, k), "IWIBBdTHit4"))) imp = 1;
        struct bscan sc;
        if (imp && !bscan_open(b, &bv, &d, rbase, &sc)) {
            u64 va[512]; const int nm = rule_mapflex(&sc, va, 512);
            for (int q = 0; q < nm; ++q) {
                u64 fo; unsigned char old[5];
                if (!bv_foff(&bv, va[q] - rbase, &fo) || cb_read_raw(b, node, fo, old, 5) != 5 || memcmp(old, "\xb9\x00\x80\x00\x00", 5)) continue;
                r->mf_fixed++;
                if (plan && bp_add(v, n, cap, node, fo, "\xb9\x00\x00\x00\x00", 5)) { bscan_free(&sc); bdyn_free(&d); return -1; }
            }
            bscan_free(&sc);
        }
    }
    if (tls_ok && major <= 4) {   /* savedata-mount: Mount3 param +0x18 -1 -> 0, Unity vector copy (console-tested need on 4.xx) */
        int imp = 0;
        for (u64 k = 0; k < d.nsym && !imp; ++k) if (bdyn_imports(&d, k) && nid_is(bdyn_name(&d, k), "ZP4e7rlzOUk")) imp = 1;
        struct bscan sc;
        if (imp && !bscan_open(b, &bv, &d, rbase, &sc)) {
            static struct sdf f[512]; const int nf = sd_detect(&sc, sd_unity_name(b->t.n[node].name), f, 512);
            for (int q = 0; q < nf; ++q) {
                const struct sdf *x = &f[q];
                if (x->kind == 'D' || x->kind == 'E') { r->sdm_done++; continue; }
                if (x->kind == 'R') { r->sdm_readonly++; continue; }
                if (x->kind != 'P' && x->kind != 'Q') { r->sdm_unknown++; continue; }
                const int ln = x->kind == 'P' ? 4 : x->u.len;
                const u64 at = (x->kind == 'P' ? x->va + (u64)x->len - 4 : x->va) - rbase;
                const unsigned char *want = x->kind == 'P' ? (const unsigned char *)"\xff\xff\xff\xff" : x->u.old;
                const unsigned char *nw = x->kind == 'P' ? (const unsigned char *)"\x00\x00\x00\x00" : x->u.nw;
                unsigned char old[16]; u64 fo;
                if (ln < 1 || ln > 16 || !bv_foff(&bv, at, &fo) || cb_read_raw(b, node, fo, old, (u64)ln) != ln || memcmp(old, want, (size_t)ln)) { r->sdm_unknown++; continue; }
                r->sdm_fixed++;
                if (plan && bp_add(v, n, cap, node, fo, nw, ln)) { bscan_free(&sc); bdyn_free(&d); return -1; }
            }
            bscan_free(&sc);
        }
    }
    if (tls_ok && major <= 4) {   /* frostbite-8ch: 12 -> 8 channels; one unproved anchor refuses the binary */
        static struct fbsite fs[512]; static u64 fu[512]; int nsi = 0, nun = 0;
        fb_scan(b, &bv, rbase, fs, &nsi, fu, &nun, 512);
        if (nun) r->fb_unknown += nun;
        else for (int q = 0; q < nsi; ++q) {
            if (fs[q].status == RS_DONE) { r->fb_done++; continue; }
            const struct fbv *fv = &FBV[fs[q].variant];
            int ok = 1;   /* every pre-image first, then every edit */
            for (int e = 0; e < fv->ne && ok; ++e) {
                unsigned char want[16], got[16]; const int ln = fb_hex(fv->e[e].old, want); u64 fo;
                if (!bv_foff(&bv, fs[q].va + (u64)(long long)fv->e[e].rel - rbase, &fo) || cb_read_raw(b, node, fo, got, (u64)ln) != ln || memcmp(got, want, (size_t)ln)) ok = 0;
            }
            if (!ok) { r->fb_unknown++; continue; }
            r->fb_fixed++;
            for (int e = 0; e < fv->ne && plan; ++e) {
                unsigned char nw[16]; const int ln = fb_hex(fv->e[e].nw, nw); u64 fo;
                bv_foff(&bv, fs[q].va + (u64)(long long)fv->e[e].rel - rbase, &fo);
                if (bp_add(v, n, cap, node, fo, nw, ln)) { bdyn_free(&d); return -1; }
            }
        }
    }
    if (tls_ok && major <= 4 && b->wwise) {   /* wwise-71: 7.1.4 -> 7.1 (console-tested need on 4.xx) */
        static struct wrow w[1024];
        const int nw = rule_wwise(b, &bv, rbase, w, 1024);
        for (int q = 0; q < nw; ++q) {
            u64 fo; unsigned char old[8];
            static const unsigned char N8[8] = {0x0c, 0xf1, 0x63, 0x2d, 0x0c, 0xf1, 0x63, 0x2d}, NEW8[8] = {0x08, 0xf1, 0x63, 0x00, 0x08, 0xf1, 0x63, 0x00};
            const int len = 4 * w[q].n;
            if (!bv_foff(&bv, w[q].imm - rbase, &fo) || cb_read_raw(b, node, fo, old, (u64)len) != len || memcmp(old, N8, (size_t)len)) continue;
            r->ww_fixed += w[q].n;
            if (plan && bp_add(v, n, cap, node, fo, NEW8, len)) { bdyn_free(&d); return -1; }
        }
    }
    if (tls_ok) {   /* tls-atexit: __cxa_thread_atexit = push rbp; mov rbp,rsp; call PLT(qBS714-Jr3g); pop rbp; ret */
        int imp = 0;
        for (u64 k = 0; k < d.nsym && !imp; ++k) if (bdyn_imports(&d, k) && nid_is(bdyn_name(&d, k), "qBS714-Jr3g")) imp = 1;
        u64 w, local, stub;
        if (imp && bdyn_export(&d, "BKSCW2bCACA", &w) && bdyn_export(&d, "tsvEmnenz48", &local)) {
            unsigned char body[11]; bv_read(b, &bv, w, body, 11);
            if (!memcmp(body, "\x55\x48\x89\xe5\xe8", 5) && body[9] == 0x5d && body[10] == 0xc3) {
                int32_t rel; memcpy(&rel, body + 5, 4);
                const u64 tgt = w + 9 + (u64)(long long)rel;
                if (tgt == local) r->tls_done++;
                else if (bdyn_stub(b, &bv, &d, "qBS714-Jr3g", &stub) && tgt == stub) {
                    const int32_t nr = (int32_t)(local - (w + 9));
                    u64 fo;
                    if (bv_foff(&bv, w + 5, &fo)) { r->tls_fixed++; if (plan && bp_add(v, n, cap, node, fo, &nr, 4)) { bdyn_free(&d); return -1; } }
                } else r->tls_unknown++;
            } else r->tls_unknown++;
        } else if (imp) r->tls_unknown++;
    }
    bdyn_free(&d);
    return 0;
}
static int bp_plan(struct bctx *b, int major, int minor, struct pp_bp_report *r, int plan)
{
    b->wwise = 0;   /* is_wwise_game: any binary named ak<word>.prx (any folder) */
    for (int i = 1; i < b->t.count && !b->wwise; ++i) {
        unsigned char m[4];
        if (b->t.n[i].is_dir || !ww_name(b->t.n[i].name) || b->t.n[i].size < 4 || cb_read_raw(b, i, 0, m, 4) != 4) continue;
        if (!memcmp(m, "\x7F" "ELF", 4) || !memcmp(m, "\x4F\x15\x3D\x1D", 4) || !memcmp(m, "\x54\x14\xF5\xEE", 4)) b->wwise = 1;
    }
    unsigned ps5t, ps4t;
    if (pp_bp_target(major, minor, &ps5t, &ps4t)) return -1;   /* (capped to the console in auto mode) */
    memset(r, 0, sizeof *r);
    r->target_ps5 = ps5t;
    int cap = 64; struct bp_patch *v = plan ? malloc(sizeof *v * (size_t)cap) : NULL;
    const int fl_dir = find_child(&b->t, 0, "fakelib");
    for (int i = 1; i < b->t.count; ++i) {
        if (b->t.n[i].is_dir || !bp_is_exec(b->t.n[i].name)) continue;
        int chosen = 0;
        {   /* the dump's own fakelib/ (Ampr / PlayGo layers): never lowered, never a blocker (as ps5bp); the fakelibs
             * the user's backport adds are lowered like the game */
            int top = i; while (top > 0 && b->t.n[top].parent != 0) top = b->t.n[top].parent;
            if (fl_dir >= 0 && top == fl_dir) {
                if (b->inj_first > 0 && i >= b->inj_first) chosen = 1;
                for (int q = 0; q < b->nchosen && !chosen; ++q) if (b->t.n[i].parent == fl_dir && !strcmp(b->chosen[q], b->t.n[i].name)) chosen = 1;
                if (!chosen) continue;
            }
        }
        u64 at; unsigned c5 = 0, c4 = 0; int self;
        const int st = bp_locate(b, i, &at, &c5, &c4, &self);
        if (st == BP_NOT_EXEC) continue;
        r->execs++;
        const int is_eboot = b->t.n[i].parent == 0 && !strcmp(b->t.n[i].name, "eboot.bin");
        if (st == BP_OK) {
            if (c5 > r->max_sdk) r->max_sdk = c5;
            if (is_eboot) r->eboot_sdk = c5;
            if (c5 > ps5t) {
                r->need++;
                if (chosen) r->fakelib_lowered++;
                if (plan && (bp_add(&v, &b->bp_n, &cap, i, at + 0x14, &ps5t, 4) || bp_add(&v, &b->bp_n, &cap, i, at + 0x10, &ps4t, 4))) { free(v); return -1; }
            } else r->ok_already++;
            if (bp_binary_rules(b, i, major, !chosen && major < 11, r, plan, &v, &b->bp_n, &cap)) { free(v); return -1; }
        } else if (st == BP_NO_PARAM) r->no_param++;
        else {
            if (st == BP_ENCRYPTED) r->encrypted++; else r->unreadable++;
            if (!r->problem[0]) { char pth[512]; bp_node_path(&b->t, i, pth, sizeof pth);
                snprintf(r->problem, sizeof r->problem, "%.200s: %s", pth + 1, st == BP_ENCRYPTED ? "encrypted (not a dump)" : "unreadable layout"); }
        }
    }
    {   /* fakelib/ and the Ampr index: reported, never touched */
        const int fl = find_child(&b->t, 0, "fakelib");
        if (fl >= 0) for (int i = 1; i < b->t.count; ++i) if (b->t.n[i].parent == fl) r->fakelibs++;
        r->ampr_index = find_child(&b->t, 0, "ampr_emu.index") >= 0;
    }
    int pn; u64 pl = 0; char *pj = read_param(b, &pn, &pl);
    if (pj && !is_sfo(pj)) {
        r->param_changes = bp_param_json(&pj, &pl, major, minor, r->old_sdk, r->old_req);
        if (plan && r->param_changes) {
            free(b->ovr); b->ovr = pj; b->ovr_len = pl; b->ovr_node = pn; pj = NULL;
            b->t.n[pn].size = pl;   /* the image is laid out with the new length */
        }
    }
    free(pj);
    if (plan && b->bp_n) {
        qsort(v, (size_t)b->bp_n, sizeof *v, bp_cmp);
        b->bp_nodes = b->t.count;
        b->bp = v; v = NULL;
        b->bp_first = calloc((size_t)b->t.count, sizeof(int)); b->bp_cnt = calloc((size_t)b->t.count, sizeof(int));
        if (!b->bp_first || !b->bp_cnt) return -1;
        for (int k = b->bp_n - 1; k >= 0; --k) { b->bp_first[b->bp[k].node] = k; b->bp_cnt[b->bp[k].node]++; }
    }
    free(v);
    return 0;
}
/* the prepared fakelibs (*.sprx / *.prx in fl_dir), sorted */
static int bp_list_fakelibs(const char *fl_dir, char names[][128], int cap)
{
    int n = 0; DIR *d = fl_dir && *fl_dir ? opendir(fl_dir) : NULL;
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < cap) {
        const char *x = strrchr(e->d_name, '.');
        if (x && (!strcasecmp(x, ".sprx") || !strcasecmp(x, ".prx")) && strlen(e->d_name) < 128) snprintf(names[n++], 128, "%s", e->d_name);
    }
    closedir(d);
    for (int i = 1; i < n; ++i) for (int j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; --j) { char t[128]; memcpy(t, names[j], 128); memcpy(names[j], names[j - 1], 128); memcpy(names[j - 1], t, 128); }
    return n;
}
/* image: the fakelibs become <root>/fakelib/<name> nodes read from the console's files (a name the image already
 * has - a dump's own Ampr / PlayGo layer - is kept and the added one skipped) */
static int bp_inject_fakelibs(struct bctx *b, const char *fl_dir, struct pp_bp_report *r)
{
    char names[64][128]; const int n = bp_list_fakelibs(fl_dir, names, 64);
    if (!n) return 0;
    b->inj_first = b->t.count;
    int fl = find_child(&b->t, 0, "fakelib");
    if (fl < 0 && (fl = tree_add(&b->t, "fakelib", 0, 1, 0)) < 0) return -1;
    for (int i = 0; i < n; ++i) {
        if (find_child(&b->t, fl, names[i]) >= 0) { r->fakelib_skipped++; continue; }
        char hp[2048]; snprintf(hp, sizeof hp, "%.1800s/%.127s", fl_dir, names[i]);
        struct stat st; if (stat(hp, &st) != 0) continue;
        const int k = tree_add(&b->t, names[i], fl, 0, (u64)st.st_size);
        if (k < 0) return -1;
        b->t.path[k] = strdup(hp);
        r->fakelib_added++;
    }
    return 0;
}
int pp_backport_analyze(const char *src, int major, int minor, struct pp_bp_report *r, char *err, int errcap)
{
    memset(r, 0, sizeof *r);   /* a clean report even when the source cannot be opened */
    struct bctx b;
    if (load(&b, src, err, errcap)) { unload(&b); return -1; }
    const int rc = bp_plan(&b, major, minor, r, 0);
    if (rc) snprintf(err, (size_t)errcap, "target firmware must be 1-10");
    unload(&b);
    return rc;
}
/* any readable source (folder, exFAT, UFS2, PFS, .ffpfsc...) -> a NEW .ffpkg with the patches applied on the fly:
 * the space of one copy, the source untouched */
int pp_backport_image(const char *src, const char *out, int major, int minor, const char *volname,
                      const char *fakelib_dir, int (*progress)(void *, unsigned long long, unsigned long long), void *pctx,
                      struct pp_bp_report *r, char *err, int errcap)
{
    memset(r, 0, sizeof *r);   /* a clean report even when the source cannot be opened */
    struct bctx b;
    if (load(&b, src, err, errcap)) { unload(&b); return -1; }
    if (find_child(&b.t, 0, "eboot.bin") < 0) { snprintf(err, (size_t)errcap, "no eboot.bin at the top of the source"); unload(&b); return -1; }
    char flnames[64][128];
    const int nfl = bp_list_fakelibs(fakelib_dir, flnames, 64);
    int added = 0, skipped = 0;
    if (nfl) {   /* the fakelibs join the tree first: the plan lowers them like the game */
        struct pp_bp_report tr; memset(&tr, 0, sizeof tr);
        if (bp_inject_fakelibs(&b, fakelib_dir, &tr)) { snprintf(err, (size_t)errcap, "cannot add the fakelibs"); unload(&b); return -1; }
        added = tr.fakelib_added; skipped = tr.fakelib_skipped;
    }
    if (bp_plan(&b, major, minor, r, 1)) { snprintf(err, (size_t)errcap, "backport plan failed"); unload(&b); return -1; }
    r->fakelib_added = added; r->fakelib_skipped = skipped;
    if (r->encrypted || r->unreadable) { snprintf(err, (size_t)errcap, "%s", r->problem); unload(&b); return -1; }
    if (!r->need && !r->param_changes && !added && !r->retargets && !r->tls_fixed && !r->gp_fixed && !r->sdp_fixed && !r->ww_fixed && !r->mf_fixed && !r->sdm_fixed && !r->fb_fixed) { snprintf(err, (size_t)errcap, "nothing to lower: the game already declares this firmware or an older one"); unload(&b); return -1; }
    char tmp[2048]; snprintf(tmp, sizeof tmp, "%s.part", out);
    b.out = open(tmp, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (b.out < 0) { snprintf(err, (size_t)errcap, "cannot create %s", tmp); unload(&b); return -1; }
    b.progress = progress; b.pctx = pctx;
    struct pp_u2io io = { cb_write, cb_read, cb_progress, &b, (u64)time(NULL), (u64)time(NULL) ^ 0x5DEECE66Dull, 0 };
    u64 size = 0;
    int rc = pp_ufs2_build(b.t.n, b.t.count, volname, &io, &size, err, errcap);
    if (rc == 0 && ftruncate(b.out, (off_t)size) != 0) { snprintf(err, (size_t)errcap, "cannot set the image size"); rc = -1; }
    if (rc == 0 && fsync(b.out) != 0) { snprintf(err, (size_t)errcap, "flush failed (disk full?)"); rc = -1; }
    close(b.out); b.out = -1;
    if (rc == 0 && rename(tmp, out) != 0) { snprintf(err, (size_t)errcap, "cannot rename to %s", out); rc = -1; }
    if (rc != 0) unlink(tmp);
    unload(&b);
    return rc;
}
static int bp_copy(const char *from, const char *to)
{
    int in = open(from, O_RDONLY); if (in < 0) return -1;
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (out < 0) { close(in); return -1; }
    char buf[1 << 16]; ssize_t n; int rc = 0;
    while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, (size_t)n) != n) { rc = -1; break; }
    if (n < 0) rc = -1;
    close(in); if (close(out) != 0) rc = -1;
    return rc;
}
static void bp_mkparents(const char *path)
{
    char p[2400]; snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 1; *q; ++q) if (*q == '/') { *q = 0; mkdir(p, 0777); *q = '/'; }
}
/* a game FOLDER, in place: each changed file's original goes to <originals>/<same path> first (never overwritten:
 * the first copy is the real original), then 4-byte writes at the param fields; param.json rewritten. */
int pp_backport_folder(const char *dir, const char *originals, int major, int minor, const char *fakelib_dir, struct pp_bp_report *r, char *err, int errcap)
{
    memset(r, 0, sizeof *r);   /* a clean report even when the source cannot be opened */
    char flnames[64][128];
    const int nfl = bp_list_fakelibs(fakelib_dir, flnames, 64);
    struct stat st;
    mkdir(originals, 0777);
    int added = 0;
    if (nfl) {   /* fakelibs into <game>/fakelib FIRST (the plan then lowers them): a replaced file keeps its original,
                  * a new one is listed for undo */
        char fdir[2048], al_path[2048]; snprintf(fdir, sizeof fdir, "%.2000s/fakelib", dir); snprintf(al_path, sizeof al_path, "%.2000s/added.txt", originals);
        FILE *al = fopen(al_path, "ab");
        if (stat(fdir, &st) != 0) { mkdir(fdir, 0777); if (al) fprintf(al, "D /fakelib\n"); }
        for (int i = 0; i < nfl; ++i) {
            char from[2048], to[2200], keep[2300]; snprintf(from, sizeof from, "%.1800s/%.127s", fakelib_dir, flnames[i]);
            snprintf(to, sizeof to, "%.2000s/%.127s", fdir, flnames[i]); snprintf(keep, sizeof keep, "%.2000s/fakelib/%.127s", originals, flnames[i]);
            if (stat(to, &st) == 0) { if (stat(keep, &st) != 0) { bp_mkparents(keep); bp_copy(to, keep); } }
            else if (al) fprintf(al, "F /fakelib/%s\n", flnames[i]);
            if (bp_copy(from, to)) { if (al) fclose(al); snprintf(err, (size_t)errcap, "cannot copy the fakelib %s", flnames[i]); return -1; }
            added++;
        }
        if (al) fclose(al);
    }
    struct bctx b;
    if (load(&b, dir, err, errcap)) { unload(&b); return -1; }
    if (b.kind != PP_IMG_FOLDER) { snprintf(err, (size_t)errcap, "not a folder"); unload(&b); return -1; }
    b.chosen = flnames; b.nchosen = nfl;
    if (bp_plan(&b, major, minor, r, 1)) { snprintf(err, (size_t)errcap, "backport plan failed"); unload(&b); return -1; }
    r->fakelib_added = added;
    if (r->encrypted || r->unreadable) { snprintf(err, (size_t)errcap, "%s", r->problem); unload(&b); return -1; }
    if (!r->need && !r->param_changes && !added && !r->retargets && !r->tls_fixed && !r->gp_fixed && !r->sdp_fixed && !r->ww_fixed && !r->mf_fixed && !r->sdm_fixed && !r->fb_fixed) { snprintf(err, (size_t)errcap, "nothing to lower: the game already declares this firmware or an older one"); unload(&b); return -1; }
    if (b.cur_fd >= 0) { close(b.cur_fd); b.cur_fd = -1; b.cur_node = -1; }
    int rc = 0;
    for (int k = 0; k < b.bp_n && rc == 0; ) {   /* per changed file */
        const int node = b.bp[k].node;
        char rel[1024], keep[2048]; bp_node_path(&b.t, node, rel, sizeof rel);
        snprintf(keep, sizeof keep, "%s%s", originals, rel);
        struct stat st;
        if (stat(keep, &st) != 0) { bp_mkparents(keep); if (bp_copy(b.t.path[node], keep)) { snprintf(err, (size_t)errcap, "cannot keep the original %s", rel); rc = -1; break; } }
        const int fd = open(b.t.path[node], O_RDWR);
        if (fd < 0) { snprintf(err, (size_t)errcap, "cannot open %s", rel); rc = -1; break; }
        for (; k < b.bp_n && b.bp[k].node == node; ++k)
            if (pwrite(fd, b.bp[k].v, (size_t)b.bp[k].n, (off_t)b.bp[k].off) != b.bp[k].n) { snprintf(err, (size_t)errcap, "write failed: %s", rel); rc = -1; break; }
        if (fsync(fd) != 0 && rc == 0) { snprintf(err, (size_t)errcap, "flush failed: %s", rel); rc = -1; }
        close(fd);
    }
    if (rc == 0 && b.ovr && b.ovr_node > 0) {   /* param.json */
        char rel[1024], keep[2048], tmp[2048]; bp_node_path(&b.t, b.ovr_node, rel, sizeof rel);
        snprintf(keep, sizeof keep, "%s%s", originals, rel);
        struct stat st;
        if (stat(keep, &st) != 0) { bp_mkparents(keep); bp_copy(b.t.path[b.ovr_node], keep); }
        snprintf(tmp, sizeof tmp, "%s.tmp", b.t.path[b.ovr_node]);
        FILE *f = fopen(tmp, "wb");
        if (!f || fwrite(b.ovr, 1, b.ovr_len, f) != b.ovr_len) { if (f) fclose(f); unlink(tmp); snprintf(err, (size_t)errcap, "cannot write param.json"); rc = -1; }
        else { fclose(f); if (rename(tmp, b.t.path[b.ovr_node]) != 0) { unlink(tmp); snprintf(err, (size_t)errcap, "cannot write param.json"); rc = -1; } }
    }
    if (rc == 0) {   /* what was done, next to the originals (undo reads nothing from it: it is for the user) */
        char note[2048]; snprintf(note, sizeof note, "%s/backport.txt", originals);
        FILE *f = fopen(note, "wb");
        if (f) { fprintf(f, "PS Play backport: target firmware %d.%02d (PS5 SDK 0x%08X)\n%d executables lowered, param.json %s\nUndo: PKG Matrix > Undo backport (copies these originals back)\n",
                         major, minor, r->target_ps5, r->need, r->param_changes ? "lowered" : "unchanged"); fclose(f); }
    }
    unload(&b);
    return rc;
}
/* puts every original kept in <originals> back over <dir>, then removes <originals> */
static int bp_restore(const char *orig, const char *dir, const char *rel, int *count)
{
    char from[2048]; snprintf(from, sizeof from, "%s%s", orig, rel);
    DIR *d = opendir(from); if (!d) return -1;
    int rc = 0; struct dirent *e;
    while ((e = readdir(d)) && rc == 0) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!rel[0] && (!strcmp(e->d_name, "backport.txt") || !strcmp(e->d_name, "added.txt"))) continue;
        char sub[1024], src[2048], dst[2048]; snprintf(sub, sizeof sub, "%s/%s", rel, e->d_name);
        snprintf(src, sizeof src, "%s%s", orig, sub); snprintf(dst, sizeof dst, "%s%s", dir, sub);
        struct stat st; if (stat(src, &st)) continue;
        if (S_ISDIR(st.st_mode)) rc = bp_restore(orig, dir, sub, count);
        else {
            char tmp[2100]; snprintf(tmp, sizeof tmp, "%s.undo", dst);
            if (bp_copy(src, tmp) || rename(tmp, dst)) { unlink(tmp); rc = -1; } else (*count)++;
        }
    }
    closedir(d);
    return rc;
}
static void bp_rmtree(const char *p)
{
    struct stat st; if (lstat(p, &st)) return;
    if (S_ISDIR(st.st_mode)) { DIR *d = opendir(p); if (d) { struct dirent *e; while ((e = readdir(d))) { if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue; char c[2048]; snprintf(c, sizeof c, "%s/%s", p, e->d_name); bp_rmtree(c); } closedir(d); } rmdir(p); }
    else unlink(p);
}
int pp_backport_undo(const char *dir, const char *originals, int *restored, char *err, int errcap)
{
    *restored = 0;
    if (bp_restore(originals, dir, "", restored)) { snprintf(err, (size_t)errcap, "restore failed after %d files - the originals are kept", *restored); return -1; }
    {   /* files the backport ADDED (fakelibs): removed, then the folders it created */
        char added[2048], line[1200]; snprintf(added, sizeof added, "%s/added.txt", originals);
        FILE *f = fopen(added, "rb");
        char dirs[16][1100]; int nd = 0;
        while (f && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (strlen(line) < 3) continue;
            char p[2400]; snprintf(p, sizeof p, "%s%s", dir, line + 2);
            if (line[0] == 'F' && unlink(p) == 0) (*restored)++;
            else if (line[0] == 'D' && nd < 16) snprintf(dirs[nd++], sizeof dirs[0], "%.1099s", p);
        }
        if (f) fclose(f);
        for (int i = nd - 1; i >= 0; --i) rmdir(dirs[i]);   /* only if empty */
    }
    bp_rmtree(originals);
    return 0;
}
