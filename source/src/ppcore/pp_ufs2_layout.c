/*
 * pp_ufs2_layout.c — PS Play v1.005: UFS2 image writer (ShadowMountPlus ".ffpkg").
 *
 * Lays out the filesystem the way FreeBSD's `newfs -O 2 -b 65536 -f 65536 -m 0 -S 4096 -i 262144` does (the
 * profile ShadowMountPlus recommends) and fills it like makefs, in ONE streaming pass:
 *   - block = fragment = 64 KiB; as many cylinder groups as needed (each cg: superblock copy, cg block, inode
 *     blocks, data); the cg block must fit one block, which bounds the group size (~25 GiB);
 *   - every inode in cg 0 (ipg is raised so they fit); directories first, then files, allocated in order across
 *     the groups' data areas; direct, single and double indirect blocks (files up to 4 TiB);
 *   - blocks that are all zero are allocated but not written (the image file reads zeros there).
 * Compiled ONLY against the FreeBSD headers (the PS5 SDK's, or -nostdinc for the host test), so struct fs /
 * struct cg / struct ufs2_dinode / struct direct are the real ones. No libc headers here: the I/O and the source
 * (folder or exFAT image) live in pp_ufs2_src.c and reach this file through struct pp_u2io.
 */
#include <sys/param.h>
#include <sys/types.h>
#include <ufs/ufs/dinode.h>
#include <ufs/ffs/fs.h>
#include <ufs/ufs/dir.h>
#include "pp_ufs2.h"

void *calloc(unsigned long, unsigned long);
void free(void *);
#define MEMSET __builtin_memset
#define MEMCPY __builtin_memcpy
#ifndef ROOTINO
#define ROOTINO UFS_ROOTINO
#endif
#ifndef NDADDR
#define NDADDR UFS_NDADDR
#define NIADDR UFS_NIADDR
#endif
#ifndef MAXBLKPG
#define MAXBLKPG(bsize) ((bsize) / sizeof(ufs2_daddr_t))   /* as in newfs.h */
#endif

typedef unsigned long long u64;
#define BSIZE 65536u
#define INOSZ ((u64)sizeof(struct ufs2_dinode))
#define INOPBK (BSIZE / INOSZ)                     /* 256 */
#define NIND ((u64)(BSIZE / sizeof(ufs2_daddr_t)))  /* 8192 */

static u64 rnd(u64 *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }
static u64 dirsiz(u64 namlen) { return (u64)__builtin_offsetof(struct direct, d_name) + ((namlen + 1 + 3) & ~3ull); }
static u64 slen(const char *s) { u64 n = 0; while (s[n]) ++n; return n; }
static u64 nblocks_of(u64 size) { return (size + BSIZE - 1) / BSIZE; }
/* indirect blocks a file of n data blocks needs */
static u64 nind_of(u64 n)
{
    if (n <= NDADDR) return 0;
    if (n <= NDADDR + NIND) return 1;
    return 1 + 1 + (n - NDADDR - NIND + NIND - 1) / NIND;
}
static u64 dir_bytes(const struct pp_u2node *n, int count, int d)
{
    u64 used = 0, chunk = 0;
    for (int k = 0; k < 2; ++k) { u64 r = dirsiz((u64)k + 1); if (chunk + r > DIRBLKSIZ) { used += DIRBLKSIZ; chunk = 0; } chunk += r; }
    for (int i = 1; i < count; ++i)
        if (n[i].parent == d) {
            u64 r = dirsiz(slen(n[i].name));
            if (chunk + r > DIRBLKSIZ) { used += DIRBLKSIZ; chunk = 0; }
            chunk += r;
        }
    return used + DIRBLKSIZ;
}

/* ---- geometry ---- */
struct geo { u64 fpg, ipg, ncg, size, dblkno, sblkno, cblkno, iblkno, cssize_frags; };
static u64 cgbytes(u64 fpg, u64 ipg) { return (u64)__builtin_offsetof(struct cg, cg_space) + (ipg + 7) / 8 + (fpg + 7) / 8; }
static int plan(struct geo *g, u64 data_blocks, u64 ninodes, u64 fpg_cap)
{
    g->sblkno = (SBLOCK_UFS2 + SBLOCKSIZE + BSIZE - 1) / BSIZE;      /* 2 */
    g->cblkno = g->sblkno + (SBLOCKSIZE + BSIZE - 1) / BSIZE;        /* 3 */
    g->iblkno = g->cblkno + 1;                                       /* 4 */
    const u64 slack = 32 + data_blocks / 50;                         /* ~2% + 2 MiB */
    const u64 need = data_blocks + slack;
    /* biggest group whose cg block fits: ipg from -i 262144 (4 data blocks per inode), at least every inode */
    u64 fpg = fpg_cap ? fpg_cap : 600000;
    for (;;) {
        u64 ipg = fpg * BSIZE / 262144;
        if (ipg < ninodes) ipg = ninodes;
        ipg = (ipg + INOPBK - 1) / INOPBK * INOPBK;
        const u64 dblk = g->iblkno + ipg / INOPBK;
        if (fpg > dblk + 16 && cgbytes(fpg, ipg) <= BSIZE) { g->ipg = ipg; g->fpg = fpg; g->dblkno = dblk; break; }
        if (fpg <= 1024) return -1;
        fpg -= fpg / 64 + 1;
    }
    /* groups needed: cg 0 also holds the csum area */
    g->cssize_frags = 1;
    u64 ncg = 1, cap = g->fpg - g->dblkno - g->cssize_frags;
    while (cap < need) { ++ncg; cap += g->fpg - g->dblkno; if ((ncg * 16 + BSIZE - 1) / BSIZE > g->cssize_frags) { g->cssize_frags++; cap--; } }
    /* one group: exactly as big as needed; several: the last one trimmed (but keeps its metadata + some data) */
    if (ncg == 1) {   /* one group: inode table sized for the real image (-i 262144), not for the largest group */
        u64 fpg1 = g->dblkno + g->cssize_frags + need;
        for (int it = 0; it < 4; ++it) {
            u64 ipg = fpg1 * BSIZE / 262144;
            if (ipg < ninodes) ipg = ninodes;
            ipg = (ipg + INOPBK - 1) / INOPBK * INOPBK;
            g->ipg = ipg; g->dblkno = g->iblkno + ipg / INOPBK;
            fpg1 = g->dblkno + g->cssize_frags + need;
        }
        if (cgbytes(fpg1, g->ipg) > BSIZE) return -1;
        g->fpg = fpg1; g->size = fpg1;
    }
    else {
        const u64 last_data = need - (cap - (g->fpg - g->dblkno));   /* data the last group must hold */
        g->size = (ncg - 1) * g->fpg + g->dblkno + (last_data > 64 ? last_data : 64);
    }
    g->ncg = ncg;
    return 0;
}

/* ---- streaming allocator: next free data block, groups' metadata skipped ---- */
struct alloc { const struct geo *g; u64 next; };
static u64 cgend(const struct geo *g, u64 c) { u64 e = (c + 1) * g->fpg; return e < g->size ? e : g->size; }
static u64 take(struct alloc *a)
{
    /* a block inside a group's metadata (superblock copy, cg block, inode blocks) moves to its data area */
    const u64 c = a->next / a->g->fpg;
    if (a->next - c * a->g->fpg < a->g->dblkno) a->next = c * a->g->fpg + a->g->dblkno;
    return a->next++;
}

struct ctx {
    struct pp_u2io *io; const struct geo *g; struct alloc al;
    unsigned char *buf; u64 done, total; int cancelled;
};
static int wr(struct ctx *c, u64 frag, const void *p, int skip_zero)
{
    if (skip_zero) {
        const u64 *w = (const u64 *)p; int z = 1;
        for (u64 i = 0; i < BSIZE / 8; ++i) if (w[i]) { z = 0; break; }
        if (z) return 0;
    }
    return c->io->write_at(c->io->ctx, frag * BSIZE, p, BSIZE);
}

int pp_ufs2_build(struct pp_u2node *n, int count, const char *volname, struct pp_u2io *io, u64 *out_size,
                  char *err, int errcap)
{
#define FAIL(msg) do { int _i = 0; const char *_m = (msg); while (_m[_i] && _i < errcap - 1) { err[_i] = _m[_i]; ++_i; } err[_i] = 0; goto fail; } while (0)
    u64 seed = io->seed ? io->seed : 0x9E3779B97F4A7C15ull;
    unsigned char *blk = 0, *ind1 = 0, *dind = 0, *sub = 0, *cgb = 0;
    struct fs *fs = 0;
    struct ufs2_dinode *ino_tab = 0;
    struct geo g;
    struct ctx c;
    MEMSET(&c, 0, sizeof c);
    /* --- inodes in tree order from ROOTINO; counts --- */
    u64 data = 1 /* csum */, total = 0; unsigned ndirs = 0;
    for (int i = 0; i < count; ++i) { n[i].ino = (unsigned)ROOTINO + (unsigned)i; n[i].nsub = 0; }
    for (int i = 1; i < count; ++i) if (n[i].is_dir) n[n[i].parent].nsub++;
    for (int i = 0; i < count; ++i) {
        if (n[i].is_dir) { if (dir_bytes(n, count, i) > BSIZE) FAIL("a folder has too many entries for one 64 KiB block"); data += 1; ndirs++; }
        else {
            const u64 nb = nblocks_of(n[i].size);
            if (nb > NDADDR + NIND + NIND * NIND) FAIL("a file is larger than 4 TiB");
            data += nb + nind_of(nb); total += n[i].size;
        }
    }
    if (plan(&g, data, ROOTINO + (u64)count + 16, io->fpg_override) != 0) FAIL("geometry: too many files for one cylinder group's inode table");
    blk = calloc(1, BSIZE); ind1 = calloc(1, BSIZE); dind = calloc(1, BSIZE); sub = calloc(1, BSIZE); cgb = calloc(1, BSIZE);
    fs = calloc(1, SBLOCKSIZE); ino_tab = calloc((unsigned long)count, sizeof(struct ufs2_dinode));
    if (!blk || !ind1 || !dind || !sub || !cgb || !fs || !ino_tab) FAIL("out of memory");
    c.io = io; c.g = &g; c.buf = blk; c.total = total;
    c.al.g = &g; c.al.next = g.dblkno + g.cssize_frags;
    const u64 t = io->now;

    /* --- directories (one block each) --- */
    for (int d = 0; d < count; ++d) {
        if (!n[d].is_dir) continue;
        struct ufs2_dinode *di = &ino_tab[d];
        const u64 b = take(&c.al);
        MEMSET(blk, 0, BSIZE);
        u64 chunk0 = 0, pos = 0; struct direct *last = 0;
#define ADD(INO, TYPE, NAME, NL) do { u64 r = dirsiz(NL); \
            if (pos - chunk0 + r > DIRBLKSIZ) { last->d_reclen = (u_int16_t)(chunk0 + DIRBLKSIZ - (u64)((unsigned char *)last - blk)); chunk0 += DIRBLKSIZ; pos = chunk0; } \
            struct direct *de = (struct direct *)(blk + pos); de->d_ino = (INO); de->d_reclen = (u_int16_t)r; de->d_type = (TYPE); \
            de->d_namlen = (u_int8_t)(NL); MEMCPY(de->d_name, (NAME), (NL)); last = de; pos += r; } while (0)
        ADD(n[d].ino, DT_DIR, ".", 1);
        ADD(n[n[d].parent < 0 ? d : n[d].parent].ino, DT_DIR, "..", 2);
        for (int i = 1; i < count; ++i) if (n[i].parent == d) {
            const u64 l = slen(n[i].name);
            if (l == 0 || l > MAXNAMLEN) FAIL("bad file name length");
            ADD(n[i].ino, n[i].is_dir ? DT_DIR : DT_REG, n[i].name, l);
        }
#undef ADD
        last->d_reclen = (u_int16_t)(chunk0 + DIRBLKSIZ - (u64)((unsigned char *)last - blk));
        if (wr(&c, b, blk, 0)) FAIL("write error (folder)");
        di->di_mode = IFDIR | 0755; di->di_nlink = (int16_t)(2 + n[d].nsub);
        di->di_size = dir_bytes(n, count, d); di->di_db[0] = (ufs2_daddr_t)b;
        di->di_blocks = BSIZE / DEV_BSIZE;
    }

    /* --- files, streamed: direct, then single indirect, then double indirect (each sub-block before its data) --- */
    for (int i = 0; i < count; ++i) {
        if (n[i].is_dir) continue;
        struct ufs2_dinode *di = &ino_tab[i];
        const u64 nb = nblocks_of(n[i].size);
        const char *nm = n[i].name; const u64 l = slen(nm);
        const int exe = l >= 4 && nm[l - 4] == '.' && ((nm[l-3] == 'b' && nm[l-2] == 'i' && nm[l-1] == 'n') ||
                        (nm[l-3] == 'e' && nm[l-2] == 'l' && nm[l-1] == 'f') || (nm[l-3] == 'p' && nm[l-2] == 'r' && nm[l-1] == 'x'));
        di->di_mode = IFREG | (exe ? 0755 : 0644); di->di_nlink = 1; di->di_size = n[i].size;
        u64 off = 0, sub_blk = 0, sub_n = 0;
        ufs2_daddr_t *p1 = (ufs2_daddr_t *)ind1, *p2 = (ufs2_daddr_t *)dind, *ps = (ufs2_daddr_t *)sub;
        for (u64 j = 0; j < nb; ++j) {
            if (j == NDADDR) { MEMSET(ind1, 0, BSIZE); di->di_ib[0] = (ufs2_daddr_t)take(&c.al); }
            if (j == NDADDR + NIND) { MEMSET(dind, 0, BSIZE); di->di_ib[1] = (ufs2_daddr_t)take(&c.al); }
            if (j >= NDADDR + NIND && (j - NDADDR - NIND) % NIND == 0) {
                if (sub_n) { if (wr(&c, sub_blk, sub, 0)) FAIL("write error (indirect)"); }
                MEMSET(sub, 0, BSIZE); sub_blk = take(&c.al); sub_n = 0;
                p2[(j - NDADDR - NIND) / NIND] = (ufs2_daddr_t)sub_blk;
            }
            const u64 b = take(&c.al);
            if (j < NDADDR) di->di_db[j] = (ufs2_daddr_t)b;
            else if (j < NDADDR + NIND) p1[j - NDADDR] = (ufs2_daddr_t)b;
            else { ps[(j - NDADDR - NIND) % NIND] = (ufs2_daddr_t)b; sub_n++; }
            MEMSET(blk, 0, BSIZE);
            const u64 want = n[i].size - off < BSIZE ? n[i].size - off : BSIZE;
            if (io->read_file(io->ctx, i, off, blk, want) != (long long)want) FAIL("read error (source file)");
            if (wr(&c, b, blk, 1)) FAIL("write error (data)");
            off += want; c.done += want;
            if (io->progress && io->progress(io->ctx, c.done, c.total)) { c.cancelled = 1; FAIL("cancelled"); }
        }
        if (nb > NDADDR && wr(&c, (u64)di->di_ib[0], ind1, 0)) FAIL("write error (indirect)");
        if (nb > NDADDR + NIND) { if (wr(&c, sub_blk, sub, 0) || wr(&c, (u64)di->di_ib[1], dind, 0)) FAIL("write error (indirect)"); }
        di->di_blocks = (nb + nind_of(nb)) * (BSIZE / DEV_BSIZE);
    }
    const u64 used_end = c.al.next;   /* everything allocated lies before this point (in data areas) */

    /* --- superblock --- */
    fs->fs_magic = FS_UFS2_MAGIC; fs->fs_sblockloc = SBLOCK_UFS2;
    fs->fs_sblkno = (int32_t)g.sblkno; fs->fs_cblkno = (int32_t)g.cblkno; fs->fs_iblkno = (int32_t)g.iblkno; fs->fs_dblkno = (int32_t)g.dblkno;
    fs->fs_ncg = (uint32_t)g.ncg;
    fs->fs_bsize = BSIZE; fs->fs_fsize = BSIZE; fs->fs_frag = 1;
    fs->fs_minfree = 0; fs->fs_optim = FS_OPTSPACE;
    fs->fs_bmask = ~(int32_t)(BSIZE - 1); fs->fs_fmask = ~(int32_t)(BSIZE - 1);
    fs->fs_bshift = 16; fs->fs_fshift = 16; fs->fs_fragshift = 0; fs->fs_fsbtodb = 7;
    fs->fs_sbsize = SBLOCKSIZE;
    fs->fs_nindir = (int32_t)NIND; fs->fs_inopb = (int32_t)INOPBK;
    fs->fs_maxsymlinklen = (NDADDR + NIADDR) * sizeof(ufs2_daddr_t);
    fs->fs_maxbsize = BSIZE; fs->fs_maxcontig = 1; fs->fs_contigsumsize = 0;
    fs->fs_maxbpg = (int32_t)MAXBLKPG(BSIZE);
    fs->fs_cssize = (int32_t)(g.cssize_frags * BSIZE); fs->fs_cgsize = BSIZE;
    fs->fs_csaddr = (ufs2_daddr_t)g.dblkno;
    fs->fs_ipg = (uint32_t)g.ipg; fs->fs_fpg = (int32_t)g.fpg; fs->fs_size = (int64_t)g.size;
    fs->fs_dsize = (int64_t)(g.size - g.sblkno - g.ncg * (g.dblkno - g.sblkno) - g.cssize_frags);
    fs->fs_avgfilesize = AVFILESIZ; fs->fs_avgfpdir = AFPDIR;
    fs->fs_clean = 1; fs->fs_flags = 0; fs->fs_time = (int64_t)t;
    fs->fs_id[0] = (int32_t)t; fs->fs_id[1] = (int32_t)rnd(&seed);
    fs->fs_qbmask = ~(int64_t)fs->fs_bmask; fs->fs_qfmask = ~(int64_t)fs->fs_fmask;
    {   int64_t sizepb = BSIZE, mx = (int64_t)BSIZE * NDADDR - 1;
        for (int k = 0; k < NIADDR; ++k) { sizepb *= (int64_t)NIND; mx += sizepb; }
        fs->fs_maxfilesize = (u_int64_t)mx; }
    for (int k = 0; volname && volname[k] && k < MAXVOLLEN - 1; ++k) fs->fs_volname[k] = volname[k];

    /* --- cylinder groups + csum array + totals --- */
    struct csum *csa = (struct csum *)calloc((unsigned long)g.cssize_frags, BSIZE);
    if (!csa) FAIL("out of memory");
    for (u64 cg_i = 0; cg_i < g.ncg; ++cg_i) {
        const u64 base = cg_i * g.fpg, end = cgend(&g, cg_i), ndblk = end - base;
        MEMSET(cgb, 0, BSIZE);
        struct cg *cg = (struct cg *)cgb;
        cg->cg_magic = CG_MAGIC; cg->cg_cgx = (uint32_t)cg_i;
        cg->cg_ndblk = (int32_t)ndblk; cg->cg_niblk = (uint32_t)g.ipg; cg->cg_initediblk = (uint32_t)g.ipg;
        cg->cg_time = (int64_t)t;
        cg->cg_iusedoff = (uint32_t)__builtin_offsetof(struct cg, cg_space);
        cg->cg_freeoff = cg->cg_iusedoff + (uint32_t)((g.ipg + 7) / 8);
        cg->cg_nextfreeoff = cg->cg_freeoff + (uint32_t)((g.fpg + 7) / 8);
        unsigned char *iused = cgb + cg->cg_iusedoff, *freem = cgb + cg->cg_freeoff;
        u64 nifree = g.ipg, nbfree = 0;
        if (cg_i == 0) {
            for (u64 k = 0; k < ROOTINO + (u64)count; ++k) iused[k / 8] |= (unsigned char)(1u << (k % 8));
            nifree -= ROOTINO + (u64)count;
            cg->cg_cs.cs_ndir = (int32_t)ndirs;
        }
        for (u64 f = base + g.dblkno; f < end; ++f)
            if (f >= used_end) { const u64 r = f - base; freem[r / 8] |= (unsigned char)(1u << (r % 8)); nbfree++; }
        cg->cg_cs.cs_nbfree = (int32_t)nbfree; cg->cg_cs.cs_nifree = (int32_t)nifree;
        csa[cg_i] = cg->cg_cs;
        fs->fs_cstotal.cs_nbfree += (int64_t)nbfree; fs->fs_cstotal.cs_nifree += (int64_t)nifree;
        if (io->write_at(io->ctx, (base + g.cblkno) * BSIZE, cgb, BSIZE)) { free(csa); FAIL("write error (cylinder group)"); }
    }
    fs->fs_cstotal.cs_ndir = ndirs;
    for (u64 k = 0; k < g.cssize_frags; ++k)
        if (io->write_at(io->ctx, (g.dblkno + k) * BSIZE, (unsigned char *)csa + k * BSIZE, BSIZE)) { free(csa); FAIL("write error (csum)"); }
    free(csa);
    /* superblock: primary + a copy in every group (as newfs) */
    if (io->write_at(io->ctx, SBLOCK_UFS2, fs, SBLOCKSIZE)) FAIL("write error (superblock)");
    for (u64 cg_i = 0; cg_i < g.ncg; ++cg_i)
        if (io->write_at(io->ctx, (cg_i * g.fpg + g.sblkno) * BSIZE, fs, SBLOCKSIZE)) FAIL("write error (superblock copy)");
    /* inode blocks of cg 0 (every used inode lives there); the other groups' inodes stay zero = free */
    for (u64 b = 0; b < g.ipg / INOPBK; ++b) {
        MEMSET(blk, 0, BSIZE);
        int any = 0;
        for (u64 k = 0; k < INOPBK; ++k) {
            const u64 ino = b * INOPBK + k;
            struct ufs2_dinode *di = (struct ufs2_dinode *)(blk + k * INOSZ);
            if (ino >= ROOTINO && ino < ROOTINO + (u64)count) {
                *di = ino_tab[ino - ROOTINO];
                di->di_atime = di->di_mtime = di->di_ctime = di->di_birthtime = (int64_t)t;
                any = 1;
            }
            di->di_gen = (uint32_t)(rnd(&seed) | 1);
        }
        (void)any;
        if (io->write_at(io->ctx, (g.iblkno + b) * BSIZE, blk, BSIZE)) FAIL("write error (inodes)");
    }
    /* last block, so the image has its full size even if its tail is free */
    MEMSET(blk, 0, BSIZE);
    if (io->write_at(io->ctx, (g.size - 1) * BSIZE, blk, BSIZE)) FAIL("write error (tail)");
    *out_size = g.size * BSIZE;
    free(blk); free(ind1); free(dind); free(sub); free(cgb); free(fs); free(ino_tab);
    return 0;
fail:
    free(blk); free(ind1); free(dind); free(sub); free(cgb); free(fs); free(ino_tab);
    return c.cancelled ? 1 : -1;
#undef FAIL
}
