/* pp_pfs_pack.h - PS Play v1.005: wrap one image file (.ffpkg / .exfat) into a PS5 PFS image whose single file is
 * stored PFSC-compressed (.ffpfsc, mounted by ShadowMountPlus) - a C port of MkPFS's build_pfs_stream_single_file
 * (PSBrew/MkPFS, GPL-3.0; PS Play is GPL-3.0-or-later) with its "pack file" defaults: 64 KiB blocks, PFS version 2,
 * 32-bit inodes, case-insensitive, unsigned, unencrypted, zlib level 7, PFSC blocks of 64 KiB, a block kept raw when it
 * does not shrink, the file kept raw when nothing shrinks. Byte-identical to MkPFS (tools/pfspack). */
#ifndef PP_PFS_PACK_H
#define PP_PFS_PACK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*pp_pfs_progress)(void *ctx, uint64_t done, uint64_t total);
typedef struct { uint64_t raw_size, stored_size, image_size; int compressed; double gain_pct; } pp_pfs_stats;
/* MkPFS's inner name rule: the title ID found in the name, else its ASCII letters/digits (15 max) + the extension */
void pp_pfs_inner_name(const char *source_name, char *out, size_t cap);
/* 0 ok; -1 err. now = the inode/header time (MkPFS: the current time). cancel may be NULL. */
int pp_pfs_pack_file(const char *src, const char *out_path, const char *inner_name, int compress, int64_t now,
                     pp_pfs_progress cb, void *ctx, volatile int *cancel, pp_pfs_stats *st, char *err, size_t cap);
#ifdef __cplusplus
}
#endif
#endif
