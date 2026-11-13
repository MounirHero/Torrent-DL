/*
 * pp_mkexfat.h — PS Play v1.005: native exFAT image builder.
 *
 * Builds a raw exFAT disk image (.exfat / .ffpkg) from a PS5 game folder,
 * on the console, with no external tool. The image is what ShadowMount
 * mounts: a single-partition exFAT volume containing the game's files.
 *
 * .ffpfsc (compressed PFS) needs Sony's PFS library — see pp_mkpfs_hook().
 * That path is stubbed for a future native mkpfs payload.
 */
#ifndef PP_MKEXFAT_H
#define PP_MKEXFAT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Progress callback: phase text, bytes done, bytes total. May be NULL. */
typedef void (*pp_mkexfat_progress)(const char *phase, uint64_t done,
                                    uint64_t total, void *user);

/* Build a raw exFAT image at out_path from the directory src_dir.
 * The volume label is taken from label (max 11 UTF-16 units; may be NULL).
 * cluster_bytes: 0 = auto (picks 32 KiB..1 MiB by total size), else a power of two.
 * Returns 0 on success, negative on error. */
int pp_mkexfat_build(const char *src_dir, const char *out_path,
                     const char *label, uint32_t cluster_bytes,
                     pp_mkexfat_progress cb, void *user);

/* Hook for the future native PFS compressor (mkpfs). Not yet implemented:
 * returns -1 (ENOSYS-style) so callers fall back to exFAT. When a native
 * mkpfs payload is wired in, this becomes its entry point. */
int pp_mkpfs_hook(const char *src_dir, const char *out_path,
                  const char *label, int compression_level,
                  pp_mkexfat_progress cb, void *user);

#ifdef __cplusplus
}
#endif

#endif /* PP_MKEXFAT_H */
