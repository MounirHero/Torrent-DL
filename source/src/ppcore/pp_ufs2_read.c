/*
 * pp_ufs2_read.c — PS Play v1.005: reads a UFS2 image (.ffpkg) through a pp_bsrc (a file, or a UFS2 image
 * wrapped inside a PFS). Compiled ONLY against the FreeBSD headers, like pp_ufs2_layout.c: inode and block
 * addresses come from the kernel's macros (ino_to_fsba, ino_to_fsbo, fsbtodb...). Direct, single and double
 * indirect blocks (what pp_ufs2_layout.c writes; triple indirect is refused).
 */
#include <sys/param.h>
#include <sys/types.h>
#include <ufs/ufs/dinode.h>
#include <ufs/ffs/fs.h>
#include <ufs/ufs/dir.h>
#include "pp_ufs2.h"

void *calloc(unsigned long, unsigned long);
void free(void *);
#ifndef ROOTINO
#define ROOTINO UFS_ROOTINO
#endif
#ifndef NDADDR
#define NDADDR UFS_NDADDR
#endif

typedef unsigned long long u64;
struct pp_ufs2_rd {
    struct pp_bsrc src;
    struct fs *fs;
    unsigned char *blk;                 /* inode block / directory block */
    ufs2_daddr_t *ind[2]; ufs2_daddr_t key[2]; int rr;   /* indirect block cache */
    struct ufs2_dinode cur; ino_t cur_ino;               /* last inode read */
};

static int rd(struct pp_ufs2_rd *r, u64 off, void *buf, u64 len) { return r->src.read_at(r->src.ctx, off, buf, len) == (long long)len; }
static u64 boff(struct pp_ufs2_rd *r, ufs2_daddr_t b) { return (u64)fsbtodb(r->fs, b) * DEV_BSIZE; }

static void setmsg(char *err, int cap, const char *m) { int i = 0; while (m[i] && i < cap - 1) { err[i] = m[i]; ++i; } if (cap > 0) err[i] = 0; }

struct pp_ufs2_rd *pp_ufs2_open(const struct pp_bsrc *src, char *err, int errcap)
{
    struct pp_ufs2_rd *r = calloc(1, sizeof *r);
    if (!r) { setmsg(err, errcap, "out of memory"); return 0; }
    r->src = *src; r->cur_ino = (ino_t)-1; r->key[0] = r->key[1] = -1;
    r->fs = calloc(1, SBLOCKSIZE);
    if (!r->fs || !rd(r, SBLOCK_UFS2, r->fs, SBLOCKSIZE)) { setmsg(err, errcap, "cannot read the UFS2 superblock"); pp_ufs2_close(r); return 0; }
    if (r->fs->fs_magic != FS_UFS2_MAGIC || r->fs->fs_bsize <= 0 || r->fs->fs_bsize > MAXBSIZE ||
        r->fs->fs_inopb <= 0 || r->fs->fs_nindir <= 0) {
        setmsg(err, errcap, "not a UFS2 image"); pp_ufs2_close(r); return 0;
    }
    r->blk = calloc(1, (unsigned long)r->fs->fs_bsize);
    r->ind[0] = calloc(1, (unsigned long)r->fs->fs_bsize); r->ind[1] = calloc(1, (unsigned long)r->fs->fs_bsize);
    if (!r->blk || !r->ind[0] || !r->ind[1]) { setmsg(err, errcap, "out of memory"); pp_ufs2_close(r); return 0; }
    return r;
}
void pp_ufs2_close(struct pp_ufs2_rd *r)
{
    if (!r) return;
    free(r->fs); free(r->blk); free(r->ind[0]); free(r->ind[1]); free(r);
}
unsigned pp_ufs2_root(void) { return (unsigned)ROOTINO; }

static struct ufs2_dinode *inode(struct pp_ufs2_rd *r, ino_t ino)
{
    if (r->cur_ino == ino) return &r->cur;
    if (ino >= (ino_t)r->fs->fs_ipg * r->fs->fs_ncg) return 0;
    if (!rd(r, boff(r, ino_to_fsba(r->fs, ino)), r->blk, (u64)r->fs->fs_bsize)) return 0;
    __builtin_memcpy(&r->cur, (struct ufs2_dinode *)r->blk + ino_to_fsbo(r->fs, ino), sizeof r->cur);
    r->cur_ino = ino;
    return &r->cur;
}
static ufs2_daddr_t ind_get(struct pp_ufs2_rd *r, ufs2_daddr_t blk, u64 idx)
{
    if (blk <= 0 || blk >= r->fs->fs_size) return 0;
    for (int k = 0; k < 2; ++k) if (r->key[k] == blk) return r->ind[k][idx];
    r->rr ^= 1;
    if (!rd(r, boff(r, blk), r->ind[r->rr], (u64)r->fs->fs_bsize)) { r->key[r->rr] = -1; return 0; }
    r->key[r->rr] = blk;
    return r->ind[r->rr][idx];
}
static ufs2_daddr_t bmap(struct pp_ufs2_rd *r, struct ufs2_dinode *di, u64 lbn)
{
    const u64 N = (u64)NINDIR(r->fs);
    if (lbn < NDADDR) return di->di_db[lbn];
    lbn -= NDADDR;
    if (lbn < N) return ind_get(r, di->di_ib[0], lbn);
    lbn -= N;
    if (lbn < N * N) { const ufs2_daddr_t s = ind_get(r, di->di_ib[1], lbn / N); return ind_get(r, s, lbn % N); }
    return 0;   /* triple indirect: not written by PS Play */
}
long long pp_ufs2_read(struct pp_ufs2_rd *r, unsigned ino, unsigned long long off, void *buf, unsigned long long len)
{
    struct ufs2_dinode *di = inode(r, (ino_t)ino);
    if (!di) return -1;
    const struct ufs2_dinode d = *di;   /* bmap may not touch r->cur, but keep a copy anyway */
    if (off >= d.di_size) return 0;
    if (off + len > d.di_size) len = d.di_size - off;
    const u64 bs = (u64)r->fs->fs_bsize;
    u64 done = 0;
    while (done < len) {
        const u64 o = off + done, lbn = o / bs, bo = o % bs;
        u64 take = bs - bo; if (take > len - done) take = len - done;
        const ufs2_daddr_t pb = bmap(r, (struct ufs2_dinode *)&d, lbn);
        if (pb == 0) __builtin_memset((char *)buf + done, 0, take);            /* hole */
        else if (pb < 0 || pb >= r->fs->fs_size || !rd(r, boff(r, pb) + bo, (char *)buf + done, take)) return -1;
        done += take;
    }
    return (long long)len;
}
int pp_ufs2_list(struct pp_ufs2_rd *r, unsigned ino,
                 int (*cb)(void *ctx, const char *name, unsigned ino, int is_dir, unsigned long long size), void *ctx)
{
    struct ufs2_dinode *di = inode(r, (ino_t)ino);
    if (!di || (di->di_mode & IFMT) != IFDIR) return -1;
    const u64 size = di->di_size;
    if (size > (u64)64 << 20) return -1;
    unsigned char *d = calloc(1, (unsigned long)(size ? size : 1));
    if (!d) return -1;
    if (pp_ufs2_read(r, ino, 0, d, size) != (long long)size) { free(d); return -1; }
    int rc = 0;
    for (u64 c = 0; c < size && rc == 0; c += DIRBLKSIZ) {
        u64 pos = c;
        while (pos < c + DIRBLKSIZ && pos < size) {
            struct direct *de = (struct direct *)(d + pos);
            if (de->d_reclen < 8 || pos + de->d_reclen > c + DIRBLKSIZ) { rc = -1; break; }
            if (de->d_ino != 0 && !(de->d_namlen == 1 && de->d_name[0] == '.') &&
                !(de->d_namlen == 2 && de->d_name[0] == '.' && de->d_name[1] == '.')) {
                char name[MAXNAMLEN + 1];
                __builtin_memcpy(name, de->d_name, de->d_namlen); name[de->d_namlen] = 0;
                struct ufs2_dinode *ci = inode(r, (ino_t)de->d_ino);
                if (!ci) { rc = -1; break; }
                const int is_dir = (ci->di_mode & IFMT) == IFDIR, is_reg = (ci->di_mode & IFMT) == IFREG;
                if (is_dir || is_reg) rc = cb(ctx, name, (unsigned)de->d_ino, is_dir, is_dir ? 0 : ci->di_size);
                if (rc) break;
            }
            pos += de->d_reclen;
        }
    }
    free(d);
    return rc;
}
