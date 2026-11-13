/* pp_pkg.h — PS Play v1.005: PS4 / PS5 package inspection and integrity check (pp_pkg.c) */
#ifndef PP_PKG_H
#define PP_PKG_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { PP_PKG_PS4 = 1, PP_PKG_PS5_FIH = 2, PP_PKG_PS5_CNT = 3, PP_PKG_CNT = 9 /* before classification */ };
struct pp_pkg_entry {
    uint32_t id, name_off, flags1, flags2, off, size;
    int encrypted, key_index;
    char name[64];
};
struct pp_pkg_info {
    int kind;
    unsigned long long file_size, cnt_base, entry_base;
    char content_id[40];
    uint32_t flags, drm_type, content_type, content_flags, entry_count, entry_table_offset;
    uint16_t sc_entry_count;
    unsigned long long body_offset, body_size, pfs_offset, pfs_size, package_size;
    int fih_signed;                                    /* PS5: 0 debug, 0x80 retail */
    unsigned long long fih_pfs_off, fih_pfs_size, fih_sc_off, fih_sc_size;
    int nentries;
    struct pp_pkg_entry *entries;                      /* malloc'd: pp_pkg_free */
};
struct pp_pkg_check { char name[48]; int status; /* 1 ok, 0 failed, -1 not checked */ char note[64]; };

int pp_pkg_open(const char *path, struct pp_pkg_info *out, char *err, int errcap);
void pp_pkg_free(struct pp_pkg_info *p);
int pp_pkg_find(const struct pp_pkg_info *p, uint32_t id);
/* the entry's bytes as stored (encrypted entries stay encrypted) */
long long pp_pkg_entry_read(const char *path, const struct pp_pkg_info *p, int idx, void *buf, unsigned long long cap);
/* digest checks (no key needed); deep = also the whole PFS image. Returns the number of checks written. */
int pp_pkg_verify(const char *path, const struct pp_pkg_info *p, int deep,
                  int (*progress)(void *ctx, unsigned long long done, unsigned long long total), void *pctx,
                  struct pp_pkg_check *checks, int cap);
/* writes every NOT encrypted entry (icon0.png, param.sfo/json, pic0.png...) into out_dir; returns how many */
int pp_pkg_extract_plain(const char *path, const struct pp_pkg_info *p, const char *out_dir, char *err, int errcap);
#ifdef __cplusplus
}
#endif
#endif
