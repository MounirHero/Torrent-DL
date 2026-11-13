/* pp_pkg_build.h - PS Play: build a PS4 fake package (fPKG, "UP9000-..._00-...-A0100-V0100.pkg") from an app folder,
 * on the console. C port of LibOrbisPkg's PkgBuilder + PfsBuilder (maxton/LibOrbisPkg, LGPL-3.0; PS Play is
 * GPL-3.0-or-later), the open reimplementation of Sony's "orbis-pub-cmd img_create" that PS-Classics-fPKG-Builder
 * (SvenGDK) runs on Windows/Linux. Same entries, keys, fake license, PlayGo data, inner PFS, signed + encrypted outer
 * PFS and digests. One addition, as orbis-pub-cmd does for pfs_compression="enable": the blocks of files marked
 * `compress` (the disc images) are zlib-compressed inside pfs_image.dat (PFSC), so a PS2 game takes far less space. */
#ifndef PP_PKG_BUILD_H
#define PP_PKG_BUILD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* a file added to the package from elsewhere (GP4 orig_path): the disc images are never copied into the app folder */
typedef struct {
    const char *target;     /* path inside the package, e.g. "image/disc01.iso" */
    const char *source;     /* file on disk */
    int compress;           /* 1 = PFSC zlib (pfs_compression="enable") */
    /* optional: data from a reader instead of `source` (e.g. a disc inside a CHD, pp_chd_read_iso); 0 ok */
    int (*read)(void *rctx, uint64_t off, void *buf, size_t n);
    void *rctx;
    uint64_t size;          /* bytes, when read != NULL */
} pp_pkg_extra;

enum { PP_PKG_STAGE_IMAGE = 1, PP_PKG_STAGE_PACKAGE = 2 };

typedef struct {
    const char *app_dir;            /* eboot.bin, sce_sys/param.sfo (CONTENT_ID, 36 chars) ... */
    const pp_pkg_extra *extra;      /* may be NULL */
    int nextra;
    const char *out_pkg;            /* written as <out_pkg>.part (+ <out_pkg>.pfsimg scratch), renamed when complete */
    const char *passcode;           /* NULL = 32 x '0' (fake packages) */
    int64_t time;                   /* PFS / inode time and c_date, UTC seconds; 0 = now */
    int threads;                    /* compression workers; 0 = 4 */
    int compat;                     /* 1 = no compression at all: byte-identical to LibOrbisPkg (host tests) */
    void (*progress)(void *ctx, int stage, uint64_t done, uint64_t total);
    void *ctx;
    volatile int *cancel;           /* may be NULL */
} pp_pkg_opts;

typedef struct {
    uint64_t raw_bytes;             /* files in the inner image */
    uint64_t image_bytes;           /* inner PFS image */
    uint64_t stored_bytes;          /* pfs_image.dat (PFSC, compressed blocks) */
    uint64_t pkg_bytes;             /* final package */
    char content_id[40];
} pp_pkg_result;

/* 0 ok, 1 cancelled, -1 error (err). Nothing is left behind on failure. */
int pp_pkg_build(const pp_pkg_opts *o, pp_pkg_result *res, char *err, size_t cap);

/* self-test of the crypto paths (SHA-NI / AES-NI vs portable code); 0 ok */
int pp_pkg_selftest(char *err, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
