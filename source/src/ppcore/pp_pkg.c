/*
 * pp_pkg.c — PS Play v1.005: PS4 and PS5 package inspection, integrity check and plain-entry extraction.
 * Layout from LibOrbisPkg (PS4, LGPL-3.0) and LibProsperoPKG's ps5-pkg-format.md (PS5, GPL-3.0):
 *   PS4: \x7FCNT container, big-endian header (entry count @0x10, sc entries @0x14, entry table @0x18, body
 *        @0x20/0x28, content id @0x40, drm/content type @0x70/0x74, flags @0x78, PFS image @0x410/0x418), 0x20-byte
 *        entries (id, name offset, flags1, flags2, data offset, data size), header digest @0xFE0 over 0..0xFE0.
 *   PS5: \x7FFIH finalized image, little-endian header (signed byte @5: 0 debug / 0x80 retail, PFS @0x10/0x18,
 *        embedded CNT @0x58/0xA0) wrapping a CNT with the same entry table.
 * The checks need NO key: every digest covers the bytes as stored (encrypted entries included), so matching
 * digests on a real package prove the layout was read right. PS5 per-entry digests are tried as SHA-256 and
 * SHA3-256 (the write-up uses SHA3-256 in places) and the one that matches is reported.
 * Not done here (keys/signing): header RSA signature, decrypting entries, rebuilding a package.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pp_hash.h"
#include "pp_pkg.h"

typedef unsigned long long u64;
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static u64 be64(const uint8_t *p) { return (u64)be32(p) << 32 | be32(p + 4); }
static u64 le64(const uint8_t *p) { u64 v = 0; for (int i = 7; i >= 0; --i) v = v << 8 | p[i]; return v; }
static int rd(int fd, u64 off, void *buf, u64 len) { u64 got = 0; while (got < len) { ssize_t r = pread(fd, (char *)buf + got, len - got, (off_t)(off + got)); if (r <= 0) return 0; got += (u64)r; } return 1; }

static const char *known_name(uint32_t id)
{
    switch (id) {
    case 0x0001: return "digests";        case 0x0010: return "entry_keys";     case 0x0020: return "image_key";
    case 0x0080: return "general_digests"; case 0x0100: return "metas";         case 0x0200: return "entry_names";
    case 0x0400: return "license.dat";     case 0x0401: return "license.info";  case 0x0402: return "nptitle.dat";
    case 0x0403: return "npbind.dat";      case 0x0404: return "selfinfo.dat";  case 0x040A: return "imagedigs.dat";
    case 0x1000: return "param.sfo";       case 0x1001: return "playgo-chunk.dat"; case 0x1200: return "icon0.png";
    case 0x1220: return "pic0.png";        case 0x1240: return "snd0.at9";      case 0x1280: return "icon0.dds";
    case 0x12A0: return "pic0.dds";        case 0x12C0: return "pic1.dds";      case 0x2000: return "param.json";
    default: return NULL;
    }
}

void pp_pkg_free(struct pp_pkg_info *p) { free(p->entries); memset(p, 0, sizeof *p); }

int pp_pkg_open(const char *path, struct pp_pkg_info *o, char *err, int errcap)
{
    memset(o, 0, sizeof *o);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { snprintf(err, (size_t)errcap, "cannot open the PKG"); return -1; }
    struct stat st; fstat(fd, &st); o->file_size = (u64)st.st_size;
    uint8_t h[0x1000];
    if (o->file_size < 0x100 || !rd(fd, 0, h, o->file_size < sizeof h ? o->file_size : sizeof h)) { close(fd); snprintf(err, (size_t)errcap, "PKG too small"); return -1; }
    u64 base = 0;
    if (!memcmp(h, "\x7F" "FIH", 4)) {
        o->kind = PP_PKG_PS5_FIH;
        o->fih_signed = h[5];
        o->fih_pfs_off = le64(h + 0x10); o->fih_pfs_size = le64(h + 0x18);
        o->fih_sc_off = le64(h + 0x58); o->fih_sc_size = le64(h + 0xA0);
        base = o->fih_sc_off;
        if (base == 0 || base >= o->file_size || !rd(fd, base, h, 0x1000 < o->file_size - base ? 0x1000 : o->file_size - base) || memcmp(h, "\x7F" "CNT", 4)) {
            close(fd); snprintf(err, (size_t)errcap, "PS5 package: embedded CNT not found"); return -1;
        }
    } else if (!memcmp(h, "\x7F" "CNT", 4)) o->kind = PP_PKG_CNT;
    else { close(fd); snprintf(err, (size_t)errcap, "not a PKG (no \\x7FCNT / \\x7FFIH)"); return -1; }
    o->cnt_base = base;
    o->flags = be32(h + 4);
    o->entry_count = be32(h + 0x10); o->sc_entry_count = be16(h + 0x14); o->entry_table_offset = be32(h + 0x18);
    o->body_offset = be64(h + 0x20); o->body_size = be64(h + 0x28);
    memcpy(o->content_id, h + 0x40, 36); o->content_id[36] = 0;
    o->drm_type = be32(h + 0x70); o->content_type = be32(h + 0x74); o->content_flags = be32(h + 0x78);
    o->pfs_offset = be64(h + 0x410); o->pfs_size = be64(h + 0x418); o->package_size = be64(h + 0x430);
    if (o->entry_count == 0 || o->entry_count > 0x10000) { close(fd); snprintf(err, (size_t)errcap, "PKG: bad entry count"); return -1; }
    /* entry offsets: relative to the CNT (PS4: the file) - fall back to absolute if they do not fit */
    u64 rel = base;
    if (base && base + o->entry_table_offset + (u64)o->entry_count * 32 > o->file_size) rel = 0;
    o->entry_base = rel;
    uint8_t *t = malloc((size_t)o->entry_count * 32);
    o->entries = calloc(o->entry_count, sizeof *o->entries);
    if (!t || !o->entries || !rd(fd, rel + o->entry_table_offset, t, (u64)o->entry_count * 32)) { free(t); close(fd); snprintf(err, (size_t)errcap, "PKG: entry table unreadable"); pp_pkg_free(o); return -1; }
    char *names = NULL; u64 names_len = 0;
    for (uint32_t i = 0; i < o->entry_count; ++i) {
        struct pp_pkg_entry *e = &o->entries[i]; const uint8_t *r = t + 32 * i;
        e->id = be32(r); e->name_off = be32(r + 4); e->flags1 = be32(r + 8); e->flags2 = be32(r + 12);
        e->off = be32(r + 16); e->size = be32(r + 20);
        e->encrypted = (e->flags1 & 0x80000000u) != 0; e->key_index = (int)((e->flags2 & 0xF000) >> 12);
        if (e->id == 0x0200 && !names && e->size < (8u << 20)) { names = malloc(e->size + 1); if (names && rd(fd, rel + e->off, names, e->size)) { names[e->size] = 0; names_len = e->size; } else { free(names); names = NULL; } }
    }
    o->nentries = (int)o->entry_count;
    int ps4 = 0, ps5 = 0;
    for (int i = 0; i < o->nentries; ++i) {
        struct pp_pkg_entry *e = &o->entries[i];
        const char *kn = known_name(e->id);
        if (names && e->name_off && e->name_off < names_len && names[e->name_off]) snprintf(e->name, sizeof e->name, "%s", names + e->name_off);
        else if (kn) snprintf(e->name, sizeof e->name, "%s", kn);
        else snprintf(e->name, sizeof e->name, "entry_%04x.bin", e->id);
        if (e->id == 0x1000) ps4 = 1;
        if (e->id == 0x2000) ps5 = 1;
    }
    if (o->kind == PP_PKG_CNT) o->kind = ps5 && !ps4 ? PP_PKG_PS5_CNT : PP_PKG_PS4;
    free(names); free(t); close(fd);
    return 0;
}

int pp_pkg_find(const struct pp_pkg_info *p, uint32_t id) { for (int i = 0; i < p->nentries; ++i) if (p->entries[i].id == id) return i; return -1; }

long long pp_pkg_entry_read(const char *path, const struct pp_pkg_info *p, int idx, void *buf, unsigned long long cap)
{
    if (idx < 0 || idx >= p->nentries) return -1;
    const struct pp_pkg_entry *e = &p->entries[idx];
    const u64 n = e->size < cap ? e->size : cap;
    int fd = open(path, O_RDONLY); if (fd < 0) return -1;
    const int ok = rd(fd, p->entry_base + e->off, buf, n);
    close(fd);
    return ok ? (long long)n : -1;
}

/* streams [off, off+len) through SHA-256 and/or SHA3-256 */
static int hash_range(int fd, u64 off, u64 len, uint8_t s2[32], uint8_t s3[32], int (*prog)(void *, u64, u64), void *pctx, u64 *done, u64 total)
{
    struct pp_sha256 a; struct pp_sha3 b; pp_sha256_init(&a); pp_sha3_256_init(&b);
    const u64 chunk = 1u << 20; uint8_t *buf = malloc(chunk); if (!buf) return -1;
    for (u64 o = 0; o < len;) {
        const u64 n = len - o < chunk ? len - o : chunk;
        if (!rd(fd, off + o, buf, n)) { free(buf); return -1; }
        if (s2) pp_sha256_update(&a, buf, n);
        if (s3) pp_sha3_256_update(&b, buf, n);
        o += n;
        if (done) { *done += n; if (prog && prog(pctx, *done, total)) { free(buf); return 1; } }
    }
    free(buf);
    if (s2) pp_sha256_final(&a, s2);
    if (s3) pp_sha3_256_final(&b, s3);
    return 0;
}
static void add(struct pp_pkg_check *c, int cap, int *n, const char *name, int status, const char *note)
{
    if (*n >= cap) return;
    snprintf(c[*n].name, sizeof c[*n].name, "%s", name); c[*n].status = status;
    snprintf(c[*n].note, sizeof c[*n].note, "%s", note ? note : ""); (*n)++;
}
int pp_pkg_verify(const char *path, const struct pp_pkg_info *p, int deep,
                  int (*progress)(void *ctx, unsigned long long done, unsigned long long total), void *pctx,
                  struct pp_pkg_check *c, int cap)
{
    int n = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) { add(c, cap, &n, "open", 0, "cannot open"); return n; }
    const u64 B = p->cnt_base, E = p->entry_base;
    uint8_t h[0x1000], d2[32], d3[32];
    u64 done = 0, total = 0;
    for (int i = 0; i < p->nentries; ++i) total += p->entries[i].size;
    if (p->kind == PP_PKG_PS4) total += p->body_size + 0x10000 + (deep ? p->pfs_size : 0);
    rd(fd, B, h, sizeof h);
    /* per-entry digests: the DIGESTS entry holds 32 bytes per entry, in table order */
    const int di = pp_pkg_find(p, 0x0001);
    uint8_t *dig = NULL;
    if (di >= 0 && p->entries[di].size >= 32u * (uint32_t)p->nentries) {
        dig = malloc(p->entries[di].size);
        if (dig && !rd(fd, E + p->entries[di].off, dig, p->entries[di].size)) { free(dig); dig = NULL; }
    }
    if (dig) {
        int ok = 0, bad = 0, s2n = 0, s3n = 0; char first[64] = "";
        for (int j = 1; j < p->nentries; ++j) {
            const struct pp_pkg_entry *e = &p->entries[j];
            const int want3 = p->kind != PP_PKG_PS4;
            if (hash_range(fd, E + e->off, e->size, d2, want3 ? d3 : NULL, progress, pctx, &done, total)) { bad++; continue; }
            if (!memcmp(dig + 32 * j, d2, 32)) { ok++; s2n++; }
            else if (want3 && !memcmp(dig + 32 * j, d3, 32)) { ok++; s3n++; }
            else { bad++; if (!first[0]) snprintf(first, sizeof first, "first mismatch: %.40s", e->name); }
        }
        char note[64];
        if (bad) snprintf(note, sizeof note, "%d/%d OK - %s", ok, ok + bad, first);
        else snprintf(note, sizeof note, "%d/%d OK%s", ok, ok, s3n && !s2n ? " (SHA3-256)" : s3n ? " (SHA-256 + SHA3-256)" : " (SHA-256)");
        add(c, cap, &n, "Entry digests", bad ? 0 : 1, note);
    } else add(c, cap, &n, "Entry digests", -1, "no DIGESTS entry");
    if (p->kind != PP_PKG_PS4) {
        add(c, cap, &n, "PS5 container digests", -1, "layout not documented enough to check");
        free(dig); close(fd); return n;
    }
    /* PS4 header */
    { struct pp_sha256 s; pp_sha256_init(&s); pp_sha256_update(&s, h, 0xFE0); pp_sha256_final(&s, d2);
      add(c, cap, &n, "Header digest (0xFE0)", !memcmp(d2, h + 0xFE0, 32), "SHA-256 of bytes 0..0xFE0"); }
    if (dig) { struct pp_sha256 s; pp_sha256_init(&s); pp_sha256_update(&s, dig, p->entries[di].size); pp_sha256_final(&s, d2);
               add(c, cap, &n, "Digest table (0x140)", !memcmp(d2, h + 0x140, 32), NULL); }
    /* system ("sc") entries: ENTRY_KEYS, IMAGE_KEY, GENERAL_DIGESTS, METAS (+ DIGESTS) */
    {
        const uint32_t ids[5] = {0x0010, 0x0020, 0x0080, 0x0100, 0x0001};
        struct pp_sha256 s1, s2; pp_sha256_init(&s1); pp_sha256_init(&s2);
        int okk = 1;
        for (int k = 0; k < 5 && okk; ++k) {
            const int ix = pp_pkg_find(p, ids[k]);
            if (ix < 0) { okk = 0; break; }
            const struct pp_pkg_entry *e = &p->entries[ix];
            uint8_t *b = malloc(e->size ? e->size : 1);
            if (!b || !rd(fd, E + e->off, b, e->size)) { free(b); okk = 0; break; }
            pp_sha256_update(&s1, b, e->size);
            if (k < 4) pp_sha256_update(&s2, b, ids[k] == 0x0100 && (u64)p->sc_entry_count * 32 < e->size ? (u64)p->sc_entry_count * 32 : e->size);
            free(b);
        }
        if (okk) {
            pp_sha256_final(&s1, d2); add(c, cap, &n, "System entries hash 1 (0x100)", !memcmp(d2, h + 0x100, 32), NULL);
            pp_sha256_final(&s2, d2); add(c, cap, &n, "System entries hash 2 (0x120)", !memcmp(d2, h + 0x120, 32), NULL);
        } else add(c, cap, &n, "System entries hashes", -1, "an entry is missing");
    }
    int r = hash_range(fd, p->body_offset, p->body_size, d2, NULL, progress, pctx, &done, total);
    if (r == 1) { add(c, cap, &n, "Cancelled", -1, NULL); free(dig); close(fd); return n; }
    add(c, cap, &n, "Body digest (0x160)", r == 0 && !memcmp(d2, h + 0x160, 32), NULL);
    if (p->pfs_size >= 0x10000) {
        r = hash_range(fd, p->pfs_offset, 0x10000, d2, NULL, progress, pctx, &done, total);
        add(c, cap, &n, "PFS start digest (0x460)", r == 0 && !memcmp(d2, h + 0x460, 32), "first 64 KiB of the PFS image");
        if (deep) {
            r = hash_range(fd, p->pfs_offset, p->pfs_size, d2, NULL, progress, pctx, &done, total);
            if (r == 1) add(c, cap, &n, "Cancelled", -1, NULL);
            else add(c, cap, &n, "PFS image digest (0x440)", r == 0 && !memcmp(d2, h + 0x440, 32), "whole PFS image");
        } else add(c, cap, &n, "PFS image digest (0x440)", -1, "full check only");
    }
    add(c, cap, &n, "Header signature (RSA)", -1, "needs the signing key");
    free(dig); close(fd);
    return n;
}

int pp_pkg_extract_plain(const char *path, const struct pp_pkg_info *p, const char *out_dir, char *err, int errcap)
{
    struct stat st;
    if (stat(out_dir, &st) != 0 && mkdir(out_dir, 0777) != 0) { snprintf(err, (size_t)errcap, "cannot create %s", out_dir); return -1; }
    int fd = open(path, O_RDONLY); if (fd < 0) { snprintf(err, (size_t)errcap, "cannot open the PKG"); return -1; }
    int written = 0;
    for (int i = 0; i < p->nentries; ++i) {
        const struct pp_pkg_entry *e = &p->entries[i];
        if (e->encrypted || e->size == 0 || e->size > (256u << 20)) continue;
        char name[96]; snprintf(name, sizeof name, "%s", e->name);
        for (char *q = name; *q; ++q) if (*q == '/' || *q == '\\') *q = '_';
        char out[2048]; snprintf(out, sizeof out, "%s/%s", out_dir, name);
        uint8_t *b = malloc(e->size);
        if (!b || !rd(fd, p->entry_base + e->off, b, e->size)) { free(b); continue; }
        FILE *f = fopen(out, "wb");
        if (f) { if (fwrite(b, 1, e->size, f) == e->size) written++; fclose(f); }
        free(b);
    }
    close(fd);
    return written;
}
