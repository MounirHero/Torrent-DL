/* pp_fakelib.h — PS Play v1.005: BPS patcher, make_fself port, fakelib preparation (pp_fakelib.c) */
#ifndef PP_FAKELIB_H
#define PP_FAKELIB_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 0 ok; -2 = the source is not the file the patch was made for (size / CRC); -1 other errors */
int pp_bps_apply(const unsigned char *src, size_t src_len, const unsigned char *bps, size_t bps_len,
                 unsigned char **out, size_t *out_len, char *err, int errcap);
struct pp_fself_opts { unsigned long long paid, ptype, app_version, fw_version; };   /* NULL = make_fself.py's defaults */
int pp_make_fself(const unsigned char *elf, size_t len, const struct pp_fself_opts *o, unsigned char **out, size_t *out_len, char *err, int errcap);
/* lowers the SDK pair of an ELF in memory: 1 lowered, 0 already low / no param, -1 bad */
int pp_elf_sdk_lower(unsigned char *elf, size_t len, unsigned ps5, unsigned ps4, unsigned *old_ps5);
int pp_fakelib_prepare(const char *libs_dir, const char *patch_dir, const char *out_dir, unsigned ps5, unsigned ps4,
                       char *report, int report_cap);
#ifdef __cplusplus
}
#endif
#endif
