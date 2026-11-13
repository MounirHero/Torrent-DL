/* pp_chd.c - PS Play v1.005: CHD discs for the PS Classics converter (API and notes in pp_chd.h). */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "pp_chd.h"
#include "../emu/psx2/deps/libchdr/include/libchdr/chd.h"

#define FRAME 2448u   /* a CD frame in a CHD: 2352 sector bytes + 96 subcode bytes (CD_FRAME_SIZE) */

struct pp_chd {
    chd_file *f;
    uint32_t hunkbytes, totalhunks;
    uint64_t logical;
    int cd, raw, audio;
    uint32_t user_off;   /* CD: offset of the 2048 user bytes in the stored sector (16 MODE1 raw, 24 MODE2 raw, 8 2336) */
    uint64_t first;      /* CD: first CHD frame of the data track */
    uint64_t nsect;      /* sectors of the data track (CD) / of the image (DVD) */
    unsigned char *hunk;
    int64_t cur;
};

static int load_hunk(pp_chd *c, uint64_t h)
{
    if ((int64_t)h == c->cur) return 0;
    if (h >= c->totalhunks) return -1;
    c->cur = -1;
    if (chd_read(c->f, (uint32_t)h, c->hunk) != CHDERR_NONE) return -1;
    c->cur = (int64_t)h;
    return 0;
}
static const unsigned char *cd_frame(pp_chd *c, uint64_t frame)
{
    const uint64_t fph = c->hunkbytes / FRAME;
    if (!fph || load_hunk(c, frame / fph)) return NULL;
    return c->hunk + (frame % fph) * FRAME;
}
static int pvd_at(pp_chd *c, uint64_t first)   /* ISO9660 volume descriptor at sector 16 of the data track */
{
    const unsigned char *p = cd_frame(c, first + 16);
    return p && p[c->user_off] == 1 && !memcmp(p + c->user_off + 1, "CD001", 5);
}

int pp_chd_is_chd_path(const char *path)
{
    const size_t n = path ? strlen(path) : 0;
    return n > 4 && !strcasecmp(path + n - 4, ".chd");
}

pp_chd *pp_chd_open(const char *path, char *err, size_t cap)
{
    pp_chd *c = calloc(1, sizeof *c);
    if (!c) { snprintf(err, cap, "out of memory"); return NULL; }
    c->cur = -1;
    const chd_error e = chd_open(path, CHD_OPEN_READ, NULL, &c->f);
    if (e != CHDERR_NONE) { snprintf(err, cap, "CHD: %s", chd_error_string(e)); free(c); return NULL; }
    const chd_header *h = chd_get_header(c->f);
    c->hunkbytes = h->hunkbytes; c->totalhunks = h->totalhunks; c->logical = h->logicalbytes;
    if (!c->hunkbytes || !(c->hunk = malloc(c->hunkbytes))) { snprintf(err, cap, "CHD: bad header"); pp_chd_close(c); return NULL; }
    /* CD track metadata (chdman createcd): CHT2, or the older CHTR */
    char type1[64] = "", pgt1[32] = "";
    uint32_t frames1 = 0, pregap1 = 0;
    for (uint32_t i = 0; i < 99; ++i) {
        char meta[256], type[64] = "", sub[32] = "", pgt[32] = "", pgs[32] = "";
        uint32_t len = 0, trk = 0, frames = 0, pregap = 0, postgap = 0;
        memset(meta, 0, sizeof meta);
        if (chd_get_metadata(c->f, CDROM_TRACK_METADATA2_TAG, i, meta, sizeof meta - 1, &len, NULL, NULL) == CHDERR_NONE)
            sscanf(meta, "TRACK:%u TYPE:%63s SUBTYPE:%31s FRAMES:%u PREGAP:%u PGTYPE:%31s PGSUB:%31s POSTGAP:%u",
                   &trk, type, sub, &frames, &pregap, pgt, pgs, &postgap);
        else if (chd_get_metadata(c->f, CDROM_TRACK_METADATA_TAG, i, meta, sizeof meta - 1, &len, NULL, NULL) == CHDERR_NONE)
            sscanf(meta, "TRACK:%u TYPE:%63s SUBTYPE:%31s FRAMES:%u", &trk, type, sub, &frames);
        else break;
        c->cd = 1;
        if (i == 0) { snprintf(type1, sizeof type1, "%s", type); snprintf(pgt1, sizeof pgt1, "%s", pgt); frames1 = frames; pregap1 = pregap; }
        else if (!strncmp(type, "AUDIO", 5)) ++c->audio;
    }
    if (c->cd) {
        if (c->hunkbytes % FRAME) { snprintf(err, cap, "CHD: unexpected CD hunk size"); pp_chd_close(c); return NULL; }
        if (!strcmp(type1, "MODE2_RAW") || !strcmp(type1, "MODE2/2352")) { c->raw = 1; c->user_off = 24; }
        else if (!strcmp(type1, "MODE1_RAW") || !strcmp(type1, "MODE1/2352")) { c->raw = 1; c->user_off = 16; }
        else if (!strcmp(type1, "MODE1") || !strcmp(type1, "MODE1/2048") || !strcmp(type1, "MODE2_FORM1") || !strcmp(type1, "MODE2/2048")) c->user_off = 0;
        else if (!strcmp(type1, "MODE2") || !strcmp(type1, "MODE2/2336") || !strcmp(type1, "MODE2_FORM_MIX")) c->user_off = 8;
        else { snprintf(err, cap, "CHD: the first track is %s, not data", type1[0] ? type1 : "unknown"); pp_chd_close(c); return NULL; }
        /* PCSX-ReARMed: track 1 starts at frame PREGAP; a pregap not stored in the file (PGTYPE without 'V') starts at 0.
           The ISO9660 descriptor decides when the two disagree. */
        const uint64_t stored = pgt1[0] == 'V' ? pregap1 : 0, cand[3] = {stored, 0, pregap1};
        c->first = stored;
        for (int k = 0; k < 3; ++k) if (pvd_at(c, cand[k])) { c->first = cand[k]; break; }
        c->nsect = frames1 > c->first ? frames1 - c->first : frames1;
        const uint64_t avail = (uint64_t)c->totalhunks * (c->hunkbytes / FRAME);
        if (c->first + c->nsect > avail) c->nsect = avail > c->first ? avail - c->first : 0;
    } else {   /* chdman createdvd (or a raw 2048-byte image): the logical bytes are the ISO */
        if (c->logical % 2048) { snprintf(err, cap, "CHD: not a CD or 2048-byte DVD image"); pp_chd_close(c); return NULL; }
        c->nsect = c->logical / 2048;
    }
    if (!c->nsect) { snprintf(err, cap, "CHD: empty disc"); pp_chd_close(c); return NULL; }
    return c;
}

void pp_chd_close(pp_chd *c)
{
    if (!c) return;
    if (c->f) chd_close(c->f);
    free(c->hunk);
    free(c);
}
int pp_chd_is_cd(const pp_chd *c) { return c && c->cd; }
int pp_chd_audio_tracks(const pp_chd *c) { return c ? c->audio : 0; }
int pp_chd_raw(const pp_chd *c) { return c && c->cd && c->raw; }
uint64_t pp_chd_size(const pp_chd *c, int iso)
{
    if (!c) return 0;
    if (iso) return c->nsect * 2048;
    return c->cd && c->raw ? c->nsect * 2352 : 0;
}

int pp_chd_read(pp_chd *c, int iso, uint64_t off, void *buf, size_t n)
{
    unsigned char *o = (unsigned char *)buf;
    if (!c || off + n > pp_chd_size(c, iso) || off + n < off) return -1;
    if (!c->cd) {
        while (n) {
            const uint64_t h = off / c->hunkbytes, in = off % c->hunkbytes;
            size_t take = (size_t)(c->hunkbytes - in); if (take > n) take = n;
            if (load_hunk(c, h)) return -1;
            memcpy(o, c->hunk + in, take);
            o += take; off += take; n -= take;
        }
        return 0;
    }
    const uint32_t ss = iso ? 2048 : 2352, base = iso ? c->user_off : 0;
    while (n) {
        const uint64_t s = off / ss, in = off % ss;
        size_t take = (size_t)(ss - in); if (take > n) take = n;
        const unsigned char *p = cd_frame(c, c->first + s);
        if (!p) return -1;
        memcpy(o, p + base + in, take);
        o += take; off += take; n -= take;
    }
    return 0;
}
int pp_chd_read_iso(void *c, uint64_t off, void *buf, size_t n) { return pp_chd_read((pp_chd *)c, 1, off, buf, n); }
int pp_chd_read_bin(void *c, uint64_t off, void *buf, size_t n) { return pp_chd_read((pp_chd *)c, 0, off, buf, n); }

int pp_chd_export(pp_chd *c, int iso, const char *out_path, int (*progress)(void *, unsigned long long, unsigned long long),
                  void *ctx, char *err, size_t cap)
{
    const uint64_t total = pp_chd_size(c, iso);
    if (!total) { snprintf(err, cap, iso ? "CHD: no data track" : "CHD: the data track is not raw (2352 bytes), no BIN can be made"); return -1; }
    const int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { snprintf(err, cap, "cannot create %s", out_path); return -1; }
    const size_t CH = 1u << 20;
    unsigned char *b = malloc(CH);
    int rc = b ? 0 : -1;
    if (!b) snprintf(err, cap, "out of memory");
    for (uint64_t off = 0; rc == 0 && off < total;) {
        const size_t n = total - off < CH ? (size_t)(total - off) : CH;
        if (pp_chd_read(c, iso, off, b, n)) { snprintf(err, cap, "CHD read error"); rc = -1; break; }
        for (size_t w = 0; w < n;) {
            const ssize_t k = write(fd, b + w, n - w);
            if (k <= 0) { if (k < 0 && errno == EINTR) continue; snprintf(err, cap, "write error (disk full?)"); rc = -1; break; }
            w += (size_t)k;
        }
        off += n;
        if (rc == 0 && progress && progress(ctx, off, total)) { rc = 1; snprintf(err, cap, "cancelled"); }
    }
    free(b);
    if (close(fd) && rc == 0) { snprintf(err, cap, "write error"); rc = -1; }
    if (rc) unlink(out_path);
    return rc;
}
