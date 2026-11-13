/*
 * ufs2_verify.c — PS Play v1.005: fsck-style check of a .ffpkg (UFS2), compiled against the FreeBSD headers.
 * Every address comes from the kernel's macros (cgtod, cgsblock, cgbase, ino_to_fsba, ino_to_fsbo, fsbtodb,
 * cg_blksfree, cg_inosused...), independently of the writer. Walks the whole tree, compares every file with the
 * source folder ("-" = structure only, e.g. exFAT sources), and checks superblock (+ a copy per group), every
 * cylinder group, the csum array, the totals, and the free maps block by block.
 * Usage: ufs2_verify <image> <source_dir|-> [param.json override]
 */
#include <sys/param.h>
#include <sys/types.h>
#include <ufs/ufs/dinode.h>
#include <ufs/ffs/fs.h>
#include <ufs/ufs/dir.h>
#ifndef ROOTINO
#define ROOTINO UFS_ROOTINO
#endif
#ifndef NDADDR
#define NDADDR UFS_NDADDR
#define NIADDR UFS_NIADDR
#endif
int printf(const char *, ...); int snprintf(char *, unsigned long, const char *, ...);
int open(const char *, int, ...); long pread(int, void *, unsigned long, long); int close(int);
void *calloc(unsigned long, unsigned long); void free(void *); int memcmp(const void *, const void *, unsigned long);
#define O_RDONLY 0

static int g_img, g_errors, g_nocontent; static struct fs *fs; static unsigned char *used; static const char *g_ovr;
static long g_files, g_dirs;
#define ERR(...) do { if (g_errors < 40) { printf("ERROR: " __VA_ARGS__); printf("\n"); } g_errors++; } while (0)

static int rd(long off, void *buf, unsigned long len) { return pread(g_img, buf, len, off) == (long)len; }
static long boff(ufs2_daddr_t b) { return (long)fsbtodb(fs, b) * DEV_BSIZE; }
static void mark(ufs2_daddr_t b, const char *what)
{
    if (b < 0 || b >= fs->fs_size || b < cgdmin(fs, dtog(fs, b))) { ERR("%s block %ld outside a data area", what, (long)b); return; }
    if (used[b]) ERR("%s block %ld used twice", what, (long)b);
    used[b] = 1;
}
static int get_inode(ino_t ino, struct ufs2_dinode *out)
{
    static unsigned char blk[MAXBSIZE];
    if (!rd(boff(ino_to_fsba(fs, ino)), blk, fs->fs_bsize)) return 0;
    __builtin_memcpy(out, (struct ufs2_dinode *)blk + ino_to_fsbo(fs, ino), sizeof *out);
    return 1;
}
static ufs2_daddr_t ind_get(ufs2_daddr_t blk, long idx)
{
    static ufs2_daddr_t cache[2][MAXBSIZE / sizeof(ufs2_daddr_t)]; static ufs2_daddr_t key[2] = {-1, -1}; static int rr;
    for (int k = 0; k < 2; ++k) if (key[k] == blk) return cache[k][idx];
    rr ^= 1; if (!rd(boff(blk), cache[rr], fs->fs_bsize)) return 0; key[rr] = blk;
    return cache[rr][idx];
}
static ufs2_daddr_t bmap(struct ufs2_dinode *di, long lbn)
{
    const long N = NINDIR(fs);
    if (lbn < NDADDR) return di->di_db[lbn];
    lbn -= NDADDR;
    if (lbn < N) return ind_get(di->di_ib[0], lbn);
    lbn -= N;
    if (lbn < N * N) { const ufs2_daddr_t s = ind_get(di->di_ib[1], lbn / N); return ind_get(s, lbn % N); }
    ERR("triple indirect not expected"); return 0;
}
static void check_file(struct ufs2_dinode *di, const char *srcpath, const char *rel)
{
    const long N = NINDIR(fs), nblk = (long)howmany(di->di_size, fs->fs_bsize);
    long blocks = nblk;
    static unsigned char a[MAXBSIZE], b[MAXBSIZE];
    int fd = -1;
    if (!g_nocontent) {
        fd = g_ovr && memcmp(rel, "sce_sys/param.json", 19) == 0 ? open(g_ovr, O_RDONLY) : open(srcpath, O_RDONLY);
        if (fd < 0) { ERR("source missing for %s", rel); return; }
    }
    for (long l = 0; l < nblk; ++l) {
        const ufs2_daddr_t pb = bmap(di, l);
        mark(pb, rel);
        if (fd < 0) continue;
        long want = (long)(di->di_size - (u_int64_t)l * fs->fs_bsize); if (want > fs->fs_bsize) want = fs->fs_bsize;
        if (!rd(boff(pb), a, fs->fs_bsize)) { ERR("read %s", rel); close(fd); fd = -1; continue; }
        if (pread(fd, b, want, l * (long)fs->fs_bsize) != want || memcmp(a, b, want)) { ERR("content differs: %s block %ld", rel, l); close(fd); fd = -1; }
    }
    if (fd >= 0) { if (pread(fd, b, 1, (long)di->di_size) != 0) ERR("source longer than the image file: %s", rel); close(fd); }
    if (nblk > NDADDR) { mark(di->di_ib[0], "indirect"); blocks++; }
    if (nblk > NDADDR + N) {
        mark(di->di_ib[1], "double indirect"); blocks++;
        for (long s = 0; s < (nblk - NDADDR - N + N - 1) / N; ++s) { mark(ind_get(di->di_ib[1], s), "indirect (dind)"); blocks++; }
    }
    if (di->di_ib[2]) ERR("%s: unexpected triple indirect", rel);
    if (di->di_blocks != (u_int64_t)blocks * (fs->fs_bsize / DEV_BSIZE)) ERR("%s: di_blocks %lu, expected %ld", rel, (unsigned long)di->di_blocks, blocks * (fs->fs_bsize / DEV_BSIZE));
    g_files++;
}
static void walk(ino_t ino, ino_t parent, const char *srcdir, const char *rel, int depth)
{
    struct ufs2_dinode di; unsigned char *blk = calloc(1, MAXBSIZE);
    if (!get_inode(ino, &di) || (di.di_mode & IFMT) != IFDIR) { ERR("inode %lu is not a directory", (unsigned long)ino); free(blk); return; }
    if (di.di_size == 0 || di.di_size % DIRBLKSIZ || di.di_size > (u_int64_t)fs->fs_bsize) { ERR("dir %s: size %lu", rel, (unsigned long)di.di_size); free(blk); return; }
    mark(di.di_db[0], "directory");
    if (!rd(boff(di.di_db[0]), blk, fs->fs_bsize)) { free(blk); return; }
    int subdirs = 0; g_dirs++;
    for (unsigned c = 0; c < di.di_size; c += DIRBLKSIZ) {
        unsigned pos = c, k = 0;
        while (pos < c + DIRBLKSIZ) {
            struct direct *de = (struct direct *)(blk + pos);
            if (de->d_reclen < DIRSIZ(0, de) || pos + de->d_reclen > c + DIRBLKSIZ || (de->d_reclen & 3)) { ERR("dir %s: bad record at %u", rel, pos); free(blk); return; }
            char name[MAXNAMLEN + 1]; __builtin_memcpy(name, de->d_name, de->d_namlen); name[de->d_namlen] = 0;
            if (c == 0 && k == 0 && (de->d_ino != ino || de->d_namlen != 1 || name[0] != '.')) ERR("dir %s: first entry is not '.'", rel);
            if (c == 0 && k == 1 && (de->d_ino != parent || de->d_namlen != 2)) ERR("dir %s: second entry is not '..'", rel);
            if (k >= 2 || c > 0) {
                char sp[1024], rp[1024];
                snprintf(sp, sizeof sp, "%s/%s", srcdir, name); snprintf(rp, sizeof rp, "%s%s%s", rel, rel[0] ? "/" : "", name);
                struct ufs2_dinode ci; if (!get_inode(de->d_ino, &ci)) { free(blk); return; }
                if (de->d_type == DT_DIR) { if ((ci.di_mode & IFMT) != IFDIR) ERR("%s: type mismatch", rp); subdirs++; if (depth < 48) walk(de->d_ino, ino, sp, rp, depth + 1); }
                else if (de->d_type == DT_REG) { if ((ci.di_mode & IFMT) != IFREG || ci.di_nlink != 1) ERR("%s: regular file inode bad", rp); check_file(&ci, sp, rp); }
                else ERR("%s: unexpected d_type %d", rp, de->d_type);
            }
            pos += de->d_reclen; k++;
        }
    }
    if (di.di_nlink != 2 + subdirs) ERR("dir %s: nlink %d, expected %d", rel, di.di_nlink, 2 + subdirs);
    free(blk);
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: %s image source_dir|- [param.json override]\n", argv[0]); return 2; }
    g_nocontent = argv[2][0] == '-' && !argv[2][1];
    g_ovr = argc > 3 ? argv[3] : 0;
    if ((g_img = open(argv[1], O_RDONLY)) < 0) { printf("cannot open %s\n", argv[1]); return 2; }
    fs = calloc(1, SBLOCKSIZE);
    if (!rd(SBLOCK_UFS2, fs, SBLOCKSIZE)) { printf("cannot read superblock\n"); return 1; }
    if (fs->fs_magic != FS_UFS2_MAGIC) { ERR("magic %x", fs->fs_magic); return 1; }
    if (fs->fs_sblockloc != SBLOCK_UFS2) ERR("fs_sblockloc");
    if (fs->fs_bsize > MAXBSIZE || fs->fs_bsize < (int)sizeof(struct fs) || fs->fs_fsize * fs->fs_frag != fs->fs_bsize) ERR("block/frag sizes");
    if ((1 << fs->fs_bshift) != fs->fs_bsize || (1 << fs->fs_fshift) != fs->fs_fsize || fs->fs_bmask != ~(fs->fs_bsize - 1)) ERR("shifts/masks");
    if ((fs->fs_fsize >> fs->fs_fsbtodb) != DEV_BSIZE) ERR("fs_fsbtodb");
    if (fs->fs_sbsize > SBLOCKSIZE || fs->fs_sbsize < (int)sizeof(struct fs)) ERR("fs_sbsize");
    if (fs->fs_nindir != fs->fs_bsize / (int)sizeof(ufs2_daddr_t) || fs->fs_inopb != fs->fs_bsize / (int)sizeof(struct ufs2_dinode)) ERR("nindir/inopb");
    if (fs->fs_sblkno != roundup(howmany(fs->fs_sblockloc + SBLOCKSIZE, fs->fs_fsize), fs->fs_frag)) ERR("fs_sblkno");
    if (fs->fs_cblkno != fs->fs_sblkno + roundup(howmany(SBLOCKSIZE, fs->fs_fsize), fs->fs_frag)) ERR("fs_cblkno");
    if (fs->fs_iblkno != fs->fs_cblkno + fs->fs_frag) ERR("fs_iblkno");
    if (fs->fs_dblkno != fs->fs_iblkno + (int)(fs->fs_ipg / INOPB(fs))) ERR("fs_dblkno");
    if (fs->fs_ipg % INOPB(fs)) ERR("fs_ipg not a multiple of INOPB");
    if ((long)fs->fs_ncg * fs->fs_fpg < fs->fs_size || (long)(fs->fs_ncg - 1) * fs->fs_fpg >= fs->fs_size) ERR("ncg/fpg/size");
    if (fs->fs_size - (long)(fs->fs_ncg - 1) * fs->fs_fpg <= fs->fs_dblkno) ERR("last group has no data area");
    if (fs->fs_cssize != fragroundup(fs, fs->fs_ncg * (int)sizeof(struct csum))) ERR("fs_cssize");
    if (CGSIZE(fs) > (unsigned long)fs->fs_cgsize || fs->fs_cgsize > fs->fs_bsize) ERR("cg size %lu", (unsigned long)CGSIZE(fs));
    if (fs->fs_maxsymlinklen != (NDADDR + NIADDR) * (int)sizeof(ufs2_daddr_t)) ERR("maxsymlinklen");
    if (fs->fs_csaddr != cgdmin(fs, 0)) ERR("fs_csaddr");
    if (fs->fs_dsize != fs->fs_size - fs->fs_sblkno - (long)fs->fs_ncg * (fs->fs_dblkno - fs->fs_sblkno) - howmany(fs->fs_cssize, fs->fs_fsize)) ERR("fs_dsize");
    if (fs->fs_clean != 1) ERR("not clean");
    { static unsigned char b2[SBLOCKSIZE];
      for (unsigned c = 0; c < fs->fs_ncg; ++c) { rd(boff(cgsblock(fs, c)), b2, SBLOCKSIZE); if (memcmp(b2, fs, SBLOCKSIZE)) ERR("superblock copy in group %u differs", c); } }
    used = calloc(1, (unsigned long)fs->fs_size);
    for (long f = fs->fs_csaddr; f < fs->fs_csaddr + howmany(fs->fs_cssize, fs->fs_fsize); ++f) mark(f, "csum");
    walk(ROOTINO, ROOTINO, argv[2], "", 0);
    struct csum *csa = calloc(1, (unsigned long)fs->fs_cssize);
    rd(boff(fs->fs_csaddr), csa, fs->fs_cssize);
    static unsigned char cgb[MAXBSIZE]; struct cg *cg = (struct cg *)cgb;
    long tfree = 0, tifree = 0, tdirs = 0, usedino = 0, mismatch = 0;
    for (unsigned c = 0; c < fs->fs_ncg; ++c) {
        rd(boff(cgtod(fs, c)), cgb, fs->fs_cgsize);
        const long base = cgbase(fs, c), ndblk = (fs->fs_size - base < fs->fs_fpg) ? fs->fs_size - base : fs->fs_fpg;
        if (!cg_chkmagic(cg) || cg->cg_cgx != c) ERR("group %u: magic/index", c);
        if (cg->cg_ndblk != ndblk || cg->cg_niblk != fs->fs_ipg) ERR("group %u: ndblk/niblk", c);
        long freeb = 0, ui = 0;
        for (long r = 0; r < ndblk; ++r) {
            const int isfree = isset(cg_blksfree(cg), r) != 0;
            if (r < fs->fs_dblkno) { if (isfree) mismatch++; continue; }
            if (isfree == (used[base + r] != 0)) mismatch++;
            freeb += isfree;
        }
        for (unsigned long i = 0; i < fs->fs_ipg; ++i) ui += isset(cg_inosused(cg), i) != 0;
        if (cg->cg_cs.cs_nbfree != freeb || csa[c].cs_nbfree != freeb) ERR("group %u: free blocks cg %d csum %d map %ld", c, cg->cg_cs.cs_nbfree, csa[c].cs_nbfree, freeb);
        if (cg->cg_cs.cs_nifree != (long)fs->fs_ipg - ui || csa[c].cs_nifree != cg->cg_cs.cs_nifree) ERR("group %u: free inodes", c);
        if (csa[c].cs_ndir != cg->cg_cs.cs_ndir) ERR("group %u: ndir", c);
        tfree += freeb; tifree += cg->cg_cs.cs_nifree; tdirs += cg->cg_cs.cs_ndir; usedino += ui;
    }
    if (mismatch) ERR("free maps disagree with the tree on %ld blocks", mismatch);
    if (fs->fs_cstotal.cs_nbfree != tfree || fs->fs_cstotal.cs_nifree != tifree || fs->fs_cstotal.cs_ndir != tdirs) ERR("superblock totals");
    if (usedino != ROOTINO + g_files + g_dirs) ERR("inode maps: %ld used, tree has %ld", usedino, (long)(ROOTINO + g_files + g_dirs));
    if (tdirs != g_dirs) ERR("directory count %ld, tree has %ld", tdirs, g_dirs);
    printf("%s: %ld files, %ld dirs, %u group(s) x %d blocks, size %ld, ipg %u, free %ld -> %s (%d errors)\n", argv[1],
           g_files, g_dirs, fs->fs_ncg, fs->fs_fpg, (long)fs->fs_size, fs->fs_ipg, tfree, g_errors ? "FAILED" : "OK", g_errors);
    return g_errors ? 1 : 0;
}
