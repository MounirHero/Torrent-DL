/*
 * pp_fakelib.c — PS Play v1.005 backport: fakelibs as BackPork (BestPig, GPL-3.0) describes them:
 *   1. a library from a NEWER firmware (10.01), decrypted (ELF)
 *   2. its BackPork .bps patch for the target series (patches/6xx, patches/7xx) - the BPS source CRC proves it is the
 *      exact library the patch was made for
 *   3. its SDK lowered to the target (as ps5bp does for the fakelibs it installs)
 *   4. fake-signed: a port of the SDK's make_fself.py (flatz / john-tornblom), checked byte for byte against it
 * The result goes to <game>/fakelib/; BackPork mounts that folder over the game's system libraries at launch.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>
#include "pp_fakelib.h"
#include "pp_hash.h"

typedef unsigned long long u64;

/* ------------------------------------------------------------------ BPS (byuu's spec) */
static int bps_num(const unsigned char *p, size_t n, size_t *pos, u64 *out)
{
    u64 data = 0, shift = 1;
    for (;;) {
        if (*pos >= n) return -1;
        const unsigned char x = p[(*pos)++];
        data += (u64)(x & 0x7F) * shift;
        if (x & 0x80) break;
        shift <<= 7;
        data += shift;
        if (shift > (1ull << 56)) return -1;
    }
    *out = data;
    return 0;
}
static uint32_t rd32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
int pp_bps_apply(const unsigned char *src, size_t src_len, const unsigned char *bps, size_t bps_len,
                 unsigned char **out, size_t *out_len, char *err, int errcap)
{
    *out = NULL; *out_len = 0;
    if (bps_len < 4 + 12 || memcmp(bps, "BPS1", 4)) { snprintf(err, (size_t)errcap, "not a BPS patch"); return -1; }
    const size_t end = bps_len - 12;
    if ((uint32_t)crc32(0, bps, (uInt)(bps_len - 4)) != rd32(bps + bps_len - 4)) { snprintf(err, (size_t)errcap, "the patch file is damaged (CRC)"); return -1; }
    if ((uint32_t)crc32(0, src, (uInt)src_len) != rd32(bps + end)) { snprintf(err, (size_t)errcap, "this is not the library the patch was made for (source CRC)"); return -2; }
    size_t pos = 4; u64 ssz, tsz, msz;
    if (bps_num(bps, end, &pos, &ssz) || bps_num(bps, end, &pos, &tsz) || bps_num(bps, end, &pos, &msz) || pos + msz > end) { snprintf(err, (size_t)errcap, "bad BPS header"); return -1; }
    if (ssz != src_len) { snprintf(err, (size_t)errcap, "source size %llu, the patch expects %llu", (u64)src_len, ssz); return -2; }
    if (tsz > (512ull << 20)) { snprintf(err, (size_t)errcap, "target too large"); return -1; }
    pos += (size_t)msz;
    unsigned char *t = malloc(tsz ? (size_t)tsz : 1);
    if (!t) { snprintf(err, (size_t)errcap, "out of memory"); return -1; }
    u64 o = 0; long long srel = 0, trel = 0;
    while (pos < end) {
        u64 d; if (bps_num(bps, end, &pos, &d)) goto bad;
        const unsigned cmd = (unsigned)(d & 3); u64 len = (d >> 2) + 1;
        if (o + len > tsz) goto bad;
        if (cmd == 0) { if (o + len > src_len) goto bad; memcpy(t + o, src + o, (size_t)len); o += len; }
        else if (cmd == 1) { if (pos + len > end) goto bad; memcpy(t + o, bps + pos, (size_t)len); pos += (size_t)len; o += len; }
        else {
            u64 od; if (bps_num(bps, end, &pos, &od)) goto bad;
            const long long delta = (od & 1 ? -1 : 1) * (long long)(od >> 1);
            if (cmd == 2) {
                srel += delta;
                if (srel < 0 || (u64)srel + len > src_len) goto bad;
                memcpy(t + o, src + srel, (size_t)len); srel += (long long)len; o += len;
            } else {
                trel += delta;
                if (trel < 0 || (u64)trel >= o) goto bad;
                while (len--) { if ((u64)trel >= o) goto bad; t[o++] = t[trel++]; }   /* may overlap: byte by byte */
            }
        }
    }
    if (o != tsz) goto bad;
    if ((uint32_t)crc32(0, t, (uInt)tsz) != rd32(bps + end + 4)) { free(t); snprintf(err, (size_t)errcap, "patched result does not match (target CRC)"); return -1; }
    *out = t; *out_len = (size_t)tsz;
    return 0;
bad:
    free(t);
    snprintf(err, (size_t)errcap, "malformed BPS patch");
    return -1;
}

/* ------------------------------------------------------------------ make_fself.py, ported */
#define FS_BLOCK 0x4000u
static u64 align16(u64 x) { return (x + 15) & ~15ull; }
static void w16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void w32(unsigned char *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i)); }
static void w64(unsigned char *p, u64 v) { for (int i = 0; i < 8; ++i) p[i] = (unsigned char)(v >> (8 * i)); }
static int seg_signed(uint32_t t) { return t == 1 || t == 0x61000010 || t == 0x61000000 || t == 0x6FFFFF00; }   /* LOAD, SCE_RELRO, SCE_DYNLIBDATA, SCE_COMMENT */
int pp_make_fself(const unsigned char *elf, size_t len, const struct pp_fself_opts *o, unsigned char **out, size_t *out_len, char *err, int errcap)
{
    *out = NULL; *out_len = 0;
    if (len < 64 || memcmp(elf, "\x7F" "ELF", 4) || elf[4] != 2 || elf[5] != 1) { snprintf(err, (size_t)errcap, "not a 64-bit little-endian ELF"); return -1; }
    uint16_t type, machine, ehsize, phent, phnum, shent; uint32_t version; u64 phoff;
    memcpy(&type, elf + 16, 2); memcpy(&machine, elf + 18, 2); memcpy(&version, elf + 20, 4); memcpy(&phoff, elf + 32, 8);
    memcpy(&ehsize, elf + 52, 2); memcpy(&phent, elf + 54, 2); memcpy(&phnum, elf + 56, 2); memcpy(&shent, elf + 58, 2);
    if (machine != 0x3E || version != 1) { snprintf(err, (size_t)errcap, "unsupported machine type or version"); return -1; }
    if (phent != 0x38 || (shent > 0 && shent != 0x40)) { snprintf(err, (size_t)errcap, "unsupported header entry size"); return -1; }
    if (type != 2 && type != 0xFE00 && type != 0xFE10 && type != 0xFE18) { snprintf(err, (size_t)errcap, "unsupported ELF type 0x%X", type); return -1; }
    if (phoff + (u64)phnum * 0x38 > len) { snprintf(err, (size_t)errcap, "truncated program headers"); return -1; }
    /* segments of each kind, and PT_SCE_VERSION */
    int ns = 0; u64 ver_off = 0, ver_sz = 0; int have_ver = 0;
    for (int i = 0; i < phnum; ++i) {
        const unsigned char *ph = elf + phoff + 0x38u * (unsigned)i;
        uint32_t pt; u64 po, fs; memcpy(&pt, ph, 4); memcpy(&po, ph + 8, 8); memcpy(&fs, ph + 0x20, 8);
        if (fs && po + fs > len) { snprintf(err, (size_t)errcap, "segment %d past the end of the file", i); return -1; }
        if (pt == 0x6FFFFF01) { ver_off = po; ver_sz = fs; have_ver = 1; }
        if (seg_signed(pt)) ns++;
    }
    const unsigned ne = (unsigned)ns * 2;
    const u64 elf_hdr = (u64)ehsize > phoff + (u64)phent * phnum ? (u64)ehsize : phoff + (u64)phent * phnum;
    const u64 header_size = align16(32 + 32ull * ne + elf_hdr) + 64 + 48;
    const u64 meta_size = 80ull * ne + 80 + 0x100;
    if (header_size > 0xFFFF || meta_size > 0xFFFF) { snprintf(err, (size_t)errcap, "too many segments"); return -1; }
    /* layout */
    u64 *eo = calloc(ne ? ne : 1, sizeof *eo), *es = calloc(ne ? ne : 1, sizeof *es), *ep = calloc(ne ? ne : 1, sizeof *ep);
    if (!eo || !es || !ep) { free(eo); free(es); free(ep); snprintf(err, (size_t)errcap, "out of memory"); return -1; }
    u64 off = header_size + meta_size; unsigned k = 0;
    for (int i = 0; i < phnum; ++i) {
        const unsigned char *ph = elf + phoff + 0x38u * (unsigned)i;
        uint32_t pt; u64 fs; memcpy(&pt, ph, 4); memcpy(&fs, ph + 0x20, 8);
        if (!seg_signed(pt)) continue;
        const u64 nb = (fs + FS_BLOCK - 1) / FS_BLOCK;
        /* meta entry: signed | has_digests | segment index = its data entry */
        ep[k] = (1ull << 2) | (1ull << 16) | ((u64)((k + 1) & 0xFFFF) << 20);
        eo[k] = off; es[k] = nb * 32; off = align16(off + es[k]); k++;
        /* data entry: signed | has_blocks | block size 0x4000 (ilog2 - 12 = 2) | program header index */
        ep[k] = (1ull << 2) | (1ull << 11) | (2ull << 12) | ((u64)(i & 0xFFFF) << 20);
        eo[k] = off; es[k] = fs; off = align16(off + fs); k++;
    }
    const u64 file_size = off, total = file_size + (have_ver ? ver_sz : 0);
    unsigned char *f = calloc(1, (size_t)total ? (size_t)total : 1);
    if (!f) { free(eo); free(es); free(ep); snprintf(err, (size_t)errcap, "out of memory"); return -1; }
    /* common + extended header */
    memcpy(f, "\x4F\x15\x3D\x1D", 4); f[4] = 0x00; f[5] = 0x01; f[6] = 0x01; f[7] = 0x12;
    w32(f + 8, 0x101); w16(f + 12, (unsigned)header_size); w16(f + 14, (unsigned)meta_size); w64(f + 16, file_size);
    w16(f + 24, ne); w16(f + 26, 0x2 | (2 << 4));
    for (unsigned i = 0; i < ne; ++i) { unsigned char *e = f + 32 + 32 * i; w64(e, ep[i]); w64(e + 8, eo[i]); w64(e + 16, es[i]); w64(e + 24, es[i]); }
    /* the ELF header (section count zeroed: ignore_shdrs) and the program headers */
    const u64 eoff = 32 + 32ull * ne;
    memcpy(f + eoff, elf, 64);
    w16(f + eoff + 60, 0);
    memcpy(f + eoff + phoff, elf + phoff, (size_t)phnum * 0x38);
    /* extended info: paid, ptype, app version, fw version, SHA-256 of the whole ELF */
    unsigned char *x = f + eoff + align16(elf_hdr);
    w64(x, o ? o->paid : 0x3100000000000002ull); w64(x + 8, o ? o->ptype : 1); w64(x + 16, o ? o->app_version : 0); w64(x + 24, o ? o->fw_version : 0);
    { struct pp_sha256 c; pp_sha256_init(&c); pp_sha256_update(&c, elf, len); pp_sha256_final(&c, x + 32); }
    w16(x + 64, 3);   /* NPDRM control block: type 3, the rest zero */
    /* meta blocks, footer (unk1 0x10000 at +48) and the signature are zero but for the footer field */
    w32(f + header_size + 80ull * ne + 48, 0x10000);
    /* entry data: digests are zero, segment bytes copied */
    k = 0;
    for (int i = 0; i < phnum; ++i) {
        const unsigned char *ph = elf + phoff + 0x38u * (unsigned)i;
        uint32_t pt; u64 po, fs; memcpy(&pt, ph, 4); memcpy(&po, ph + 8, 8); memcpy(&fs, ph + 0x20, 8);
        if (!seg_signed(pt)) continue;
        k++;
        if (fs) memcpy(f + eo[k], elf + po, (size_t)fs);
        k++;
    }
    if (have_ver && ver_sz) memcpy(f + file_size, elf + ver_off, (size_t)ver_sz);
    free(eo); free(es); free(ep);
    *out = f; *out_len = (size_t)total;
    return 0;
}

/* ------------------------------------------------------------------ SDK of an ELF in memory (as ps5bp: vaddr via PT_LOAD) */
int pp_elf_sdk_lower(unsigned char *e, size_t len, unsigned ps5, unsigned ps4, unsigned *old_ps5)
{
    if (len < 64 || memcmp(e, "\x7F" "ELF", 4)) return -1;
    u64 phoff; uint16_t phnum; memcpy(&phoff, e + 32, 8); memcpy(&phnum, e + 56, 2);
    if (phoff + (u64)phnum * 0x38 > len) return -1;
    for (int i = 0; i < phnum; ++i) {
        const unsigned char *ph = e + phoff + 0x38u * (unsigned)i;
        uint32_t t; memcpy(&t, ph, 4);
        if (t != 0x61000001 && t != 0x61000002) continue;
        u64 po, pv; memcpy(&po, ph + 8, 8); memcpy(&pv, ph + 0x10, 8);
        u64 at = po;
        for (int j = 0; j < phnum; ++j) {
            const unsigned char *q = e + phoff + 0x38u * (unsigned)j;
            uint32_t qt; u64 qo, qv, qf; memcpy(&qt, q, 4); memcpy(&qo, q + 8, 8); memcpy(&qv, q + 0x10, 8); memcpy(&qf, q + 0x20, 8);
            if (qt == 1 && pv >= qv && pv < qv + qf) { at = qo + (pv - qv); break; }
        }
        if (at + 0x18 > len) return -1;
        uint32_t sz, mg; memcpy(&sz, e + at, 4); memcpy(&mg, e + at + 8, 4);
        if (sz == 0 && t == 0x61000002) return 0;
        if (mg != (t == 0x61000001 ? 0x4942524Fu : 0x3C13F4BFu) || sz < 0x18) return -1;
        uint32_t cur; memcpy(&cur, e + at + 0x14, 4);
        if (old_ps5) *old_ps5 = cur;
        if (cur > ps5) { w32(e + at + 0x10, ps4); w32(e + at + 0x14, ps5); return 1; }
        return 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ preparation */
static unsigned char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    if (l < 0 || l > (512L << 20)) { fclose(f); return NULL; }
    unsigned char *b = malloc((size_t)l ? (size_t)l : 1);
    if (b && fread(b, 1, (size_t)l, f) != (size_t)l) { free(b); b = NULL; }
    fclose(f); *n = (size_t)l;
    return b;
}
static int spit(const char *p, const unsigned char *b, size_t n)
{
    char tmp[2100]; snprintf(tmp, sizeof tmp, "%.2048s.tmp", p);
    FILE *f = fopen(tmp, "wb"); if (!f) return -1;
    const int ok = fwrite(b, 1, n, f) == n;
    if (fclose(f) != 0 || !ok || rename(tmp, p) != 0) { remove(tmp); return -1; }
    return 0;
}
/* for each <name>.bps of the patch set: <libs>/<name>.sprx (or .prx) -> patched, SDK lowered, fake-signed ->
 * <out>/<name>.sprx. Returns how many were made; the report lists each library's outcome. */
int pp_fakelib_prepare(const char *libs_dir, const char *patch_dir, const char *out_dir, unsigned ps5, unsigned ps4,
                       char *report, int report_cap)
{
    int made = 0; size_t rl = 0; report[0] = 0;
    DIR *d = opendir(patch_dir);
    if (!d) { snprintf(report, (size_t)report_cap, "no patch set at %s", patch_dir); return -1; }
    mkdir(out_dir, 0777);
    struct dirent *e;
    while ((e = readdir(d))) {
        const size_t nl = strlen(e->d_name);
        if (nl < 5 || strcasecmp(e->d_name + nl - 4, ".bps")) continue;
        char base[256]; snprintf(base, sizeof base, "%.*s", (int)(nl - 4), e->d_name);
        char lib[2048], pp[2048], out[2048], err[200] = "";
        size_t sn = 0, pn = 0, tn = 0, fn = 0;
        unsigned char *src = NULL, *bps = NULL, *t = NULL, *fs = NULL;
        snprintf(lib, sizeof lib, "%s/%s.sprx", libs_dir, base);
        src = slurp(lib, &sn);
        if (!src) { snprintf(lib, sizeof lib, "%s/%s.prx", libs_dir, base); src = slurp(lib, &sn); }
        snprintf(pp, sizeof pp, "%s/%s", patch_dir, e->d_name);
        bps = slurp(pp, &pn);
        const char *res;
        if (!src) res = "library not found";
        else if (memcmp(src, "\x7F" "ELF", 4)) res = "not decrypted (an ELF is needed, not a SELF)";
        else if (!bps) res = "patch unreadable";
        else if (pp_bps_apply(src, sn, bps, pn, &t, &tn, err, sizeof err)) res = err;
        else {
            unsigned old = 0;
            const int lowered = pp_elf_sdk_lower(t, tn, ps5, ps4, &old);
            if (lowered < 0) res = "patched library has no readable SDK field";
            else if (pp_make_fself(t, tn, NULL, &fs, &fn, err, sizeof err)) res = err;
            else {
                snprintf(out, sizeof out, "%s/%s.sprx", out_dir, base);
                const int wr = spit(out, fs, fn);
                res = wr ? "cannot write the result" : lowered ? "ready (SDK lowered)" : "ready";
                if (!wr) made++;
            }
        }
        rl += (size_t)snprintf(report + rl, rl < (size_t)report_cap ? (size_t)report_cap - rl : 0, "%s: %s\n", base, res);
        free(src); free(bps); free(t); free(fs);
    }
    closedir(d);
    return made;
}
