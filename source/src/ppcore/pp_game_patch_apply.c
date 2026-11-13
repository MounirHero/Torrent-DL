/* pp_game_patch_apply.c - PS Play v1.005: see pp_game_patch_apply.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_game_patch.h"
#include "pp_game_patch_apply.h"

typedef struct { uint64_t va, memsz, filesz, foff; } gseg;
typedef struct { FILE *f; gseg s[64]; int n; uint64_t size; } gmod;
static uint64_t rd64(const unsigned char *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static int mod_open(const char *path, gmod *m, char *err, size_t cap)
{
    memset(m, 0, sizeof *m);
    unsigned char h[64];
    if (!(m->f = fopen(path, "rb")) || fread(h, 1, 64, m->f) != 64) { snprintf(err, cap, "cannot read the game's executable"); return -1; }
    uint64_t elf = 0; unsigned char ent[512 * 32]; int ne = 0;
    if (!memcmp(h, "\x4F\x15\x3D\x1D", 4) || !memcmp(h, "\x54\x14\xF5\xEE", 4)) {   /* SELF */
        uint16_t n16; memcpy(&n16, h + 0x18, 2); ne = n16;
        if (!ne || ne > 512 || fseek(m->f, 0x20, SEEK_SET) || fread(ent, 32, (size_t)ne, m->f) != (size_t)ne) { snprintf(err, cap, "bad SELF header"); return -1; }
        elf = 0x20 + 32ull * (uint64_t)ne;
        if (fseek(m->f, (long)elf, SEEK_SET) || fread(h, 1, 64, m->f) != 64) { snprintf(err, cap, "bad SELF header"); return -1; }
    }
    if (memcmp(h, "\x7F" "ELF", 4)) { snprintf(err, cap, "the game's executable is not an ELF"); return -1; }
    const uint64_t phoff = rd64(h + 0x20); uint16_t phnum; memcpy(&phnum, h + 0x38, 2);
    if (!phnum || phnum > 128) { snprintf(err, cap, "bad program headers"); return -1; }
    unsigned char ph[128 * 0x38];
    if (fseek(m->f, (long)(elf + phoff), SEEK_SET) || fread(ph, 0x38, phnum, m->f) != phnum) { snprintf(err, cap, "bad program headers"); return -1; }
    for (int j = 0; j < phnum && m->n < 64; ++j) {
        const unsigned char *p = ph + 0x38 * j;
        if (rd32(p) != 1) continue;   /* PT_LOAD */
        gseg g = { rd64(p + 0x10), rd64(p + 0x28), rd64(p + 0x20), rd64(p + 8) };
        if (ne) {   /* SELF: the segment's blocked entry; refused when encrypted or compressed */
            int found = 0;
            for (int k = 0; k < ne; ++k) {
                const uint64_t pr = rd64(ent + 32 * k);
                if (!(pr & 0x800) || (int)((pr >> 20) & 0xFFF) != j) continue;
                if (pr & 0xA) { snprintf(err, cap, "the game's executable is encrypted: patches need a decrypted game"); return -1; }
                const uint64_t efs = rd64(ent + 32 * k + 16);
                g.foff = rd64(ent + 32 * k + 8); if (efs < g.filesz) g.filesz = efs; found = 1; break;
            }
            if (!found) g.filesz = 0;
        }
        m->s[m->n++] = g;
        if (g.va + g.memsz > m->size) m->size = g.va + g.memsz;
    }
    for (int a = 1; a < m->n; ++a) for (int b = a; b > 0 && m->s[b - 1].va > m->s[b].va; --b) { gseg t = m->s[b]; m->s[b] = m->s[b - 1]; m->s[b - 1] = t; }
    if (!m->n) { snprintf(err, cap, "the game's executable has no loadable segment"); return -1; }
    return 0;
}
static void mod_close(gmod *m) { if (m->f) fclose(m->f); m->f = NULL; }
static int mod_read(gmod *m, uint64_t va, unsigned char *buf, size_t n)   /* file-backed bytes only */
{
    for (int i = 0; i < m->n; ++i) {
        const gseg *g = &m->s[i];
        if (va >= g->va && va + n <= g->va + g->filesz)
            return fseek(m->f, (long)(g->foff + (va - g->va)), SEEK_SET) == 0 && fread(buf, 1, n, m->f) == n ? 0 : -1;
    }
    return -1;
}
/* first match in ascending address order, streaming each segment in 1 MB chunks overlapping by len - 1 */
static int64_t mod_find(gmod *m, const uint8_t *pat, const uint8_t *wild, int len)
{
    enum { CH = 1 << 20 };
    unsigned char *buf = malloc(CH + 256);
    if (!buf || len <= 0) { free(buf); return -1; }
    for (int i = 0; i < m->n; ++i) {
        const gseg *g = &m->s[i];
        for (uint64_t pos = 0; pos < g->filesz; ) {
            size_t want = (size_t)(g->filesz - pos > CH + (uint64_t)len - 1 ? CH + (uint64_t)len - 1 : g->filesz - pos);
            if (fseek(m->f, (long)(g->foff + pos), SEEK_SET) || fread(buf, 1, want, m->f) != want) break;
            const long at = gp_find(buf, want, pat, wild, len);
            if (at >= 0) { free(buf); return (int64_t)(g->va + pos + (uint64_t)at); }
            if (want < (size_t)len) break;
            pos += want - (size_t)len + 1;
        }
    }
    free(buf);
    return -1;
}
int pp_gp_applicable(const char *xml, int entry, const char *content_ver, const char *app_ver, char *why, size_t cap)
{
    gp_meta_t m;
    if (gp_meta(xml, entry, &m) != 0) { snprintf(why, cap, "no such patch"); return 0; }
    if (gp_elf_is_module(m.app_elf)) { snprintf(why, cap, "for the game module %s (only the game's executable is supported)", m.app_elf); return 0; }
    if (!gp_elf_ok(m.app_elf, "eboot.bin")) { snprintf(why, cap, "for another executable (%s)", m.app_elf); return 0; }
    if (!gp_version_ok(m.app_ver, content_ver ? content_ver : "", app_ver ? app_ver : "")) { snprintf(why, cap, "for game version %s", m.app_ver); return 0; }
    why[0] = 0;
    return 1;
}
static int push(pp_gp_rec **v, int *n, int *cap, uint64_t off, const uint8_t *b, int len)
{
    if (len <= 0 || len > (int)sizeof((*v)->v)) return -1;
    if (*n == *cap) { int nc = *cap ? *cap * 2 : 16; pp_gp_rec *nv = realloc(*v, sizeof **v * (size_t)nc); if (!nv) return -1; *v = nv; *cap = nc; }
    pp_gp_rec *r = &(*v)[(*n)++]; r->off = off; r->len = len; memcpy(r->v, b, (size_t)len);
    return 0;
}
int pp_gp_resolve(const char *xml, int entry, const char *eboot_path, const char *content_ver, const char *app_ver,
                  pp_gp_rec **out, char *err, size_t cap)
{
    *out = NULL; err[0] = 0;
    char why[200];
    if (!pp_gp_applicable(xml, entry, content_ver, app_ver, why, sizeof why)) { snprintf(err, cap, "%s", why); return -1; }
    gp_line_t *l = NULL;
    const int nl = gp_lines(xml, entry, &l, err, cap);
    if (nl <= 0) { free(l); if (!err[0]) snprintf(err, cap, "the patch has no lines"); return -1; }
    gmod m;
    if (mod_open(eboot_path, &m, err, cap)) { mod_close(&m); free(l); return -1; }
    pp_gp_rec *v = NULL; int n = 0, vcap = 0, rc = 0;
    uint8_t site_b[GP_PATTERN_MAX], cave_b[GP_VALUE_MAX + 5];
    for (int i = 0; i < nl && rc == 0; ++i) {
        const gp_line_t *x = &l[i];
        int64_t base;
        if (x->by_pattern) {
            const int64_t s = mod_find(&m, x->pat, x->wild, x->pat_len);
            if (s < 0) { snprintf(err, cap, "line %d: its pattern is not in the game (another game version?); nothing was written", i + 1); rc = -1; break; }
            base = s + x->match_offset;
        } else base = (int64_t)x->offset;
        if (x->kind == GP_WRITE || x->kind == GP_MASK) rc = push(&v, &n, &vcap, (uint64_t)base, x->value, x->value_len);
        else if (x->kind == GP_CALL) {
            unsigned char c[5];
            if (base < 0 || mod_read(&m, (uint64_t)base, c, 5) || (c[0] != 0xE8 && c[0] != 0xE9)) { snprintf(err, cap, "line %d: no call at 0x%llx; nothing was written", i + 1, (unsigned long long)base); rc = -1; break; }
            int32_t rel; memcpy(&rel, c + 1, 4);
            rc = push(&v, &n, &vcap, (uint64_t)(base + 5 + rel), x->value, x->value_len);
        } else if (x->kind == GP_JUMP32) {
            const int64_t cave = mod_find(&m, x->tpat, x->twild, x->tpat_len);
            if (cave < 0 || base < 0 || gp_jump32((uint64_t)base, (uint64_t)cave, x->jump_size, x->value, x->value_len, site_b, cave_b) != 0) {
                snprintf(err, cap, "line %d: its code cave is not in the game; nothing was written", i + 1); rc = -1; break;
            }
            rc = push(&v, &n, &vcap, (uint64_t)cave, cave_b, x->value_len + 5);   /* the cave first */
            if (rc == 0) rc = push(&v, &n, &vcap, (uint64_t)base, site_b, x->jump_size);
        } else { snprintf(err, cap, "line %d: unsupported line type", i + 1); rc = -1; }
        if (rc != 0 && !err[0]) snprintf(err, cap, "the patch is too large for the engine");
    }
    for (int i = 0; i < n && rc == 0; ++i)   /* every write inside the module */
        if (v[i].off + (uint64_t)v[i].len > m.size || (int64_t)v[i].off < 0) { snprintf(err, cap, "a write at 0x%llx lies outside the game's executable; nothing was written", (unsigned long long)v[i].off); rc = -1; }
    mod_close(&m); free(l);
    if (rc) { free(v); return -1; }
    *out = v;
    return n;
}
