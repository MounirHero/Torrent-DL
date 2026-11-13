/* pp_pfs_pack.c - PS Play v1.005: see pp_pfs_pack.h. Same file operations, in the same order, as MkPFS. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>
#include "pp_pfs_pack.h"

#define BS 0x10000ull                 /* block size (pack file default) */
#define LBS 0x10000ull                /* PFSC logical block size */
#define INODE_SIZE 0xA8
#define MODE_DIR 0x4000
#define MODE_FILE 0x8000
#define RX_ONLY 0x16D                 /* o/g/u read + exec */
#define FL_COMPRESSED 0x1
#define FL_READONLY 0x10
#define FL_INTERNAL 0x20000
#define DT_FILE 2
#define DT_DIR 3
#define DT_DOT 4
#define DT_DOTDOT 5

typedef struct { uint16_t mode, nlink; uint32_t flags; int64_t size, size_c; uint32_t blocks; int32_t db[12], ib[5]; int64_t t; } ino_t2;
static void put16(unsigned char *p, uint16_t v) { memcpy(p, &v, 2); }
static void put32(unsigned char *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(unsigned char *p, uint64_t v) { memcpy(p, &v, 8); }
static void inode_bytes(const ino_t2 *n, unsigned char *o)   /* Inode.to_bytes (d32) */
{
    memset(o, 0, INODE_SIZE);
    put16(o, n->mode); put16(o + 2, n->nlink); put32(o + 4, n->flags);
    put64(o + 8, (uint64_t)n->size); put64(o + 16, (uint64_t)n->size_c);
    for (int i = 0; i < 4; ++i) put64(o + 24 + 8 * i, (uint64_t)n->t);   /* 4 times; nsec, uid, gid, unk = 0 */
    put32(o + 0x60, n->blocks);
    for (int i = 0; i < 12; ++i) put32(o + 0x64 + 4 * i, (uint32_t)n->db[i]);
    for (int i = 0; i < 5; ++i) put32(o + 0x94 + 4 * i, (uint32_t)n->ib[i]);
}
static size_t dirent_bytes(uint32_t ino, int type, const char *name, unsigned char *o)
{
    const size_t nl = strlen(name); size_t es = nl + 17; if (es % 8) es += 8 - es % 8;
    memset(o, 0, es); put32(o, ino); put32(o + 4, (uint32_t)type); put32(o + 8, (uint32_t)nl); put32(o + 12, (uint32_t)es);
    memcpy(o + 16, name, nl);
    return es;
}
static uint32_t fpt_hash(const char *s) { uint32_t h = 0; for (; *s; ++s) h = (uint32_t)toupper((unsigned char)*s) + 31u * h; return h; }
static void header_block(unsigned char *h, int64_t now, uint64_t final_ndblock)   /* _pack_pfs_header_block (unsigned) */
{
    memset(h, 0, BS);
    put64(h + 0x00, 2); put64(h + 0x08, 20130315); put64(h + 0x10, 0);
    h[0x18] = 0; h[0x19] = 0; h[0x1A] = 1; h[0x1B] = 0;
    put16(h + 0x1C, 0x8);                       /* case-insensitive, 32-bit inodes */
    put32(h + 0x20, (uint32_t)BS);
    put64(h + 0x28, 1); put64(h + 0x30, 4); put64(h + 0x38, final_ndblock); put64(h + 0x40, 1);
    unsigned char *s = h + 0x50;                /* build_inode_block_sig_s64(1, BS, now, unsigned) */
    put16(s + 0x02, 1); put32(s + 0x04, FL_READONLY); put64(s + 0x08, BS); put64(s + 0x10, BS);
    for (int i = 0; i < 4; ++i) put64(s + 0x18 + 8 * i, (uint64_t)now);
    put32(s + 0x60, 1);
    put64(s + 0x68 + 32, 1);                    /* db[0] = block 1 */
    put32(h + 0x368, 1);
}
static int is_tid(const char *p) { for (int i = 0; i < 4; ++i) if (p[i] < 'A' || p[i] > 'Z') return 0; for (int i = 4; i < 9; ++i) if (!isdigit((unsigned char)p[i])) return 0; return 1; }
static int alnum_up(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
void pp_pfs_inner_name(const char *source_name, char *out, size_t cap)
{
    const char *base = strrchr(source_name, '/'); base = base ? base + 1 : source_name;
    const char *dot = strchr(base, '.');        /* Path.suffixes: everything from the first dot (after a leading one) */
    if (dot == base) dot = strchr(base + 1, '.');
    const size_t sl = dot ? (size_t)(dot - base) : strlen(base);
    char stem[512]; snprintf(stem, sizeof stem, "%.*s", (int)sl, base);
    char ext[64] = ""; if (dot) { snprintf(ext, sizeof ext, "%s", dot); for (char *c = ext; *c; ++c) *c = (char)tolower((unsigned char)*c); }
    char safe[64] = "";
    for (size_t i = 0; i + 9 <= sl && !safe[0]; ++i)   /* (?<![A-Z0-9])([A-Z]{4}\d{5})(?![A-Z0-9]) */
        if (is_tid(stem + i) && (i == 0 || !alnum_up(stem[i - 1])) && (i + 9 == sl || !alnum_up(stem[i + 9]))) snprintf(safe, 10, "%.9s", stem + i);
    for (size_t i = 0; i + 12 <= sl && !safe[0]; ++i)  /* ([A-Z]{4}\d{5})_\d{2} */
        if (is_tid(stem + i) && stem[i + 9] == '_' && isdigit((unsigned char)stem[i + 10]) && isdigit((unsigned char)stem[i + 11])) snprintf(safe, 10, "%.9s", stem + i);
    for (size_t i = 0; i + 10 <= sl && !safe[0]; ++i)  /* (?<![A-Z0-9-])([A-Z]{4}-\d{5})(?![A-Z0-9-]) */
    {
        const char *p = stem + i; int ok = 1;
        for (int k = 0; k < 4; ++k) ok = ok && p[k] >= 'A' && p[k] <= 'Z';
        ok = ok && p[4] == '-'; for (int k = 5; k < 10; ++k) ok = ok && isdigit((unsigned char)p[k]);
        if (ok && (i == 0 || (!alnum_up(stem[i - 1]) && stem[i - 1] != '-')) && (i + 10 == sl || (!alnum_up(stem[i + 10]) && stem[i + 10] != '-'))) snprintf(safe, 11, "%.10s", p);
    }
    if (!safe[0]) {   /* ASCII letters/digits, ' ' -> '_', keep '_' '-' as separators, 15 chars */
        char col[600]; size_t n = 0; char pend = 0;
        for (size_t i = 0; i < sl; ++i) {
            const char c = stem[i];
            if ((unsigned char)c < 0x80 && isalnum((unsigned char)c)) { if (pend && n) col[n++] = pend; col[n++] = c; pend = 0; }
            else if (c == ' ') pend = '_';
            else if (c == '_' || c == '-') pend = c;
        }
        col[n] = 0; snprintf(safe, 16, "%.15s", col);
        if (!safe[0]) snprintf(safe, sizeof safe, "PSPLAYIMAGE");   /* MkPFS: a random hex stem */
    }
    snprintf(out, cap, "%s%s", safe, ext);
}
static int skip_exec(const char *n)   /* should_skip_executable_compression (the inner name only) */
{
    char l[512]; size_t i = 0; for (; n[i] && i < sizeof l - 1; ++i) l[i] = (char)tolower((unsigned char)n[i]); l[i] = 0;
    const size_t L = strlen(l);
#define ENDS(s) (L >= sizeof(s) - 1 && !strcmp(l + L - (sizeof(s) - 1), s))
    return (!strncmp(l, "eboot", 5) && ENDS(".bin")) || (!strncmp(l, "param", 5) && ENDS(".sfx")) || ENDS(".prx") || ENDS(".sprx") ||
           ENDS(".json") || ENDS(".txt") || ENDS(".png") || ENDS("keystone") || strstr(l, "sce_module") || strstr(l, "sce_sys");
#undef ENDS
}
static int wr(FILE *f, uint64_t off, const void *p, size_t n) { return fseeko(f, (off_t)off, SEEK_SET) == 0 && fwrite(p, 1, n, f) == n ? 0 : -1; }
int pp_pfs_pack_file(const char *src, const char *out_path, const char *inner_name, int compress, int64_t now,
                     pp_pfs_progress cb, void *ctx, volatile int *cancel, pp_pfs_stats *st, char *err, size_t cap)
{
    pp_pfs_stats z; memset(&z, 0, sizeof z); if (st) *st = z;
    FILE *in = fopen(src, "rb");
    if (!in) { snprintf(err, cap, "cannot open %s", src); return -1; }
    fseeko(in, 0, SEEK_END); const uint64_t raw = (uint64_t)ftello(in); fseeko(in, 0, SEEK_SET);
    char name[256];
    if (inner_name && inner_name[0]) snprintf(name, sizeof name, "%s", inner_name); else pp_pfs_inner_name(src, name, sizeof name);
    for (const char *c = name; *c; ++c) if ((unsigned char)*c >= 0x80) { fclose(in); snprintf(err, cap, "the inner name must be ASCII"); return -1; }
    const int should_compress = compress && raw > 0 && raw >= BS && !skip_exec(name);
    /* inodes and layout, as MkPFS */
    ino_t2 sr = {MODE_DIR | RX_ONLY, 1, FL_INTERNAL | FL_READONLY, (int64_t)BS, (int64_t)BS, 1, {0}, {0}, now};
    ino_t2 fp = {MODE_FILE | RX_ONLY, 1, FL_INTERNAL | FL_READONLY, 0, 0, 1, {0}, {0}, now};
    ino_t2 ur = {MODE_DIR | RX_ONLY, 3, FL_READONLY, (int64_t)BS, (int64_t)BS, 1, {0}, {0}, now};
    ino_t2 fi = {MODE_FILE | RX_ONLY, 1, FL_READONLY, 0, 0, 1, {0}, {0}, now};
    char path[300]; snprintf(path, sizeof path, "/%s", name);
    unsigned char fpt[8]; put32(fpt, fpt_hash(path)); put32(fpt + 4, 3);
    unsigned char urb[600]; size_t ul = 0;
    ul += dirent_bytes(2, DT_DOT, ".", urb + ul); ul += dirent_bytes(2, DT_DOTDOT, "..", urb + ul); ul += dirent_bytes(3, DT_FILE, name, urb + ul);
    unsigned char srb[128]; size_t sl = 0;
    sl += dirent_bytes(1, DT_FILE, "flat_path_table", srb + sl); sl += dirent_bytes(2, DT_DIR, "uroot", srb + sl);
    uint64_t nd = 1 + 1;                       /* header + 1 inode block */
    sr.db[0] = (int32_t)nd; nd += sr.blocks;
    fp.size = fp.size_c = 8; fp.blocks = 1; fp.db[0] = (int32_t)nd; for (int i = 1; i < 12; ++i) fp.db[i] = -1; nd += fp.blocks;
    nd += 1;                                   /* reserved empty block (no collision resolver) */
    ur.blocks = 1; ur.size = ur.size_c = (int64_t)BS; ur.db[0] = (int32_t)nd; for (int i = 1; i < 12; ++i) ur.db[i] = -1; nd += ur.blocks;
    fi.db[0] = (int32_t)nd; for (int i = 1; i < 12; ++i) fi.db[i] = -1;
    const uint64_t base = (uint64_t)fi.db[0] * BS;
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.tmp", out_path);
    FILE *o = fopen(tmp, "w+b");
    if (!o) { fclose(in); snprintf(err, cap, "cannot create %s", tmp); return -1; }
    unsigned char *hb = calloc(1, BS), *blk = malloc(LBS), *cbuf = malloc(compressBound(LBS));
    unsigned char ib[4 * INODE_SIZE];
    int rc = 0;
    if (!hb || !blk || !cbuf) { rc = -1; snprintf(err, cap, "out of memory"); goto done; }
    header_block(hb, now, 0); rc |= wr(o, 0, hb, BS);
    inode_bytes(&sr, ib); inode_bytes(&fp, ib + INODE_SIZE); inode_bytes(&ur, ib + 2 * INODE_SIZE); inode_bytes(&fi, ib + 3 * INODE_SIZE);
    rc |= wr(o, BS, ib, sizeof ib);
    rc |= wr(o, (uint64_t)sr.db[0] * BS, srb, sl);
    rc |= wr(o, (uint64_t)fp.db[0] * BS, fpt, 8);
    rc |= wr(o, (uint64_t)ur.db[0] * BS, urb, ul);
    if (rc) { snprintf(err, cap, "write failed"); goto done; }
    uint64_t stored = raw; int is_c = 0; double gain = 0;
    if (should_compress) {   /* _encode_pfsc_into_handle, one worker */
        const uint64_t bc = (raw + LBS - 1) / LBS;
        const uint64_t ptab = (bc + 1) * 8, cap0 = 0x10000 - 0x400;
        const uint64_t hsize = 0x10000 + (ptab > cap0 ? ((ptab - cap0 + LBS - 1) / LBS) * LBS : 0);
        uint64_t *offs = malloc(sizeof *offs * (size_t)(bc + 1));
        if (!offs) { rc = -1; snprintf(err, cap, "out of memory"); goto done; }
        offs[0] = hsize; uint64_t ncomp = 0;
        if (fseeko(o, (off_t)(base + hsize), SEEK_SET)) rc = -1;
        for (uint64_t b = 0; b < bc && !rc; ++b) {
            if (cancel && *cancel) { rc = -1; snprintf(err, cap, "cancelled"); break; }
            memset(blk, 0, LBS);
            const size_t got = fread(blk, 1, LBS, in);
            if (got == 0) { rc = -1; snprintf(err, cap, "read failed"); break; }
            uLongf cl = compressBound(LBS);
            if (compress2(cbuf, &cl, blk, LBS, 7) != Z_OK) { rc = -1; snprintf(err, cap, "zlib failed"); break; }
            const int keep_c = cl < LBS;   /* gain >= threshold 0 whenever it shrinks */
            if (keep_c) ++ncomp;
            if (fwrite(keep_c ? cbuf : blk, 1, keep_c ? cl : LBS, o) != (keep_c ? cl : LBS)) { rc = -1; snprintf(err, cap, "write failed"); break; }
            offs[b + 1] = offs[b] + (keep_c ? cl : LBS);
            if (cb) cb(ctx, (b + 1) * LBS > raw ? raw : (b + 1) * LBS, raw);
        }
        if (!rc) {
            const uint64_t enc = offs[bc];
            if (ncomp && enc < raw) {   /* min_file_gain 0 */
                gain = (double)(raw - enc) / (double)raw * 100.0;
                unsigned char *ha = calloc(1, hsize);
                if (!ha) { rc = -1; snprintf(err, cap, "out of memory"); }
                else {
                    put32(ha, 0x43534650); put32(ha + 4, 0); put32(ha + 8, 6); put32(ha + 12, (uint32_t)LBS);
                    put64(ha + 16, LBS); put64(ha + 24, 0x400); put64(ha + 32, hsize); put64(ha + 40, bc * LBS);
                    for (uint64_t b = 0; b <= bc; ++b) put64(ha + 0x400 + 8 * b, offs[b]);
                    rc |= wr(o, base, ha, hsize); free(ha);
                    stored = enc; is_c = 1;
                }
            }
        }
        free(offs);
        if (rc) goto done;
    }
    if (!is_c) {   /* write_source_to_offset (over a refused PFSC attempt, as MkPFS) + the first-block padding */
        if (fseeko(in, 0, SEEK_SET) || fseeko(o, (off_t)base, SEEK_SET)) { rc = -1; snprintf(err, cap, "seek failed"); goto done; }
        for (uint64_t left = raw; left && !rc; ) {
            if (cancel && *cancel) { rc = -1; snprintf(err, cap, "cancelled"); break; }
            const size_t want = left > LBS ? (size_t)LBS : (size_t)left;
            if (fread(blk, 1, want, in) != want || fwrite(blk, 1, want, o) != want) { rc = -1; snprintf(err, cap, "copy failed"); break; }
            left -= want;
            if (cb) cb(ctx, raw - left, raw);
        }
        if (rc) goto done;
        if (raw < BS) { memset(blk, 0, LBS); rc |= wr(o, base + raw, blk, (size_t)(BS - raw)); }
        stored = raw;
    }
    fi.blocks = stored > 0 ? (uint32_t)((stored + BS - 1) / BS) : 1;
    fi.size = (int64_t)stored; fi.flags = FL_READONLY | (is_c ? FL_COMPRESSED : 0); fi.size_c = (int64_t)(is_c ? raw : stored);
    const uint64_t fnd = (uint64_t)fi.db[0] + fi.blocks;
    header_block(hb, now, fnd); rc |= wr(o, 0, hb, BS);
    inode_bytes(&fi, ib + 3 * INODE_SIZE); rc |= wr(o, BS, ib, sizeof ib);
    if (fflush(o) || ftruncate(fileno(o), (off_t)(fnd * BS))) rc = -1;
    if (rc && !err[0]) snprintf(err, cap, "write failed");
    if (!rc && st) { st->raw_size = raw; st->stored_size = stored; st->image_size = fnd * BS; st->compressed = is_c; st->gain_pct = gain; }
done:
    free(hb); free(blk); free(cbuf); fclose(in);
    if (fclose(o)) rc = -1;
    if (rc) { unlink(tmp); return -1; }
    if (rename(tmp, out_path)) { unlink(tmp); snprintf(err, cap, "cannot rename to %s", out_path); return -1; }
    return 0;
}
