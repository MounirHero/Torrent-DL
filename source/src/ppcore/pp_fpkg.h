/* pp_fpkg.h - PS Play v1.005: read a PS4 FAKE package (fPKG: passcode-derived keys, e.g. the PS Classics emulator
 * templates) and write its inner PFS image (decrypted, decompressed) - then pp_tree_extract() opens it like any .ffpfs.
 * Chain (checked on real fPKGs): EKPFS = SHA256(SHA256(BE32(1)) || SHA256(content ID padded to 48) || passcode);
 * PFS keys = HMAC-SHA256(EKPFS, LE32(1) || seed): tweak = [0:16], data = [16:32]; AES-128-XTS over 0x1000 sectors from
 * sector block_size/0x1000 (block 0 is plain), tweak = LE64(sector); signed inodes (S32 0x2C8 / S64 0x310); the single
 * file (pfs_image.dat) is PFSC-compressed. Self-contained crypto (no mbedtls dependency). */
#ifndef PP_FPKG_H
#define PP_FPKG_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 1 = a PS4 package (magic 7F 'CNT') with a PFS image, 0 = not */
int pp_fpkg_is_pkg(const char *path);
/* passcode NULL = 32 x '0' (fake packages). progress(ctx, done, total) may be NULL, cancel may be NULL. 0 ok, -1 err. */
int pp_fpkg_inner_image(const char *pkg, const char *out_path, const char *passcode,
                        void (*progress)(void *, uint64_t, uint64_t), void *ctx, volatile int *cancel, char *err, size_t cap);
#ifdef __cplusplus
}
#endif
#endif
