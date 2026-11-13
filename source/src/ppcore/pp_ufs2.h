/* pp_ufs2.h — PS Play v1.005: ShadowMountPlus .ffpkg (UFS2) creation. No system headers: this is included by
 * pp_ufs2_layout.c, which is compiled against the FreeBSD headers only. */
#ifndef PP_UFS2_H
#define PP_UFS2_H
#ifdef __cplusplus
extern "C" {
#endif

/* one entry of the tree: node 0 is the root (parent -1); a parent always comes before its children */
struct pp_u2node {
    const char *name;
    int parent;
    int is_dir;
    unsigned long long size;
    unsigned ino;   /* set by the writer */
    int nsub;       /* set by the writer */
};
struct pp_u2io {
    int (*write_at)(void *ctx, unsigned long long off, const void *buf, unsigned long long len);       /* 0 = ok */
    long long (*read_file)(void *ctx, int node, unsigned long long off, void *buf, unsigned long long len);
    int (*progress)(void *ctx, unsigned long long done, unsigned long long total);                      /* !0 = cancel */
    void *ctx;
    unsigned long long now, seed;
    unsigned long long fpg_override;   /* tests only: force a small cylinder group (0 = automatic) */
};
/* 0 ok, 1 cancelled, -1 error (err) */
int pp_ufs2_build(struct pp_u2node *n, int count, const char *volname, struct pp_u2io *io,
                  unsigned long long *out_size, char *err, int errcap);

/* ---- a readable byte range: a file, or a file INSIDE another image (PFS, decompressed on the fly) ---- */
struct pp_bsrc {
    long long (*read_at)(void *ctx, unsigned long long off, void *buf, unsigned long long len); /* bytes read */
    void *ctx;
    unsigned long long size;
};

/* ---- UFS2 reading (pp_ufs2_read.c, FreeBSD headers + the kernel's address macros) ---- */
struct pp_ufs2_rd;
struct pp_ufs2_rd *pp_ufs2_open(const struct pp_bsrc *src, char *err, int errcap);
void pp_ufs2_close(struct pp_ufs2_rd *r);
unsigned pp_ufs2_root(void);
/* every entry of directory ino except . and ..: cb(ctx, name, ino, is_dir, size); a non-zero return stops */
int pp_ufs2_list(struct pp_ufs2_rd *r, unsigned ino,
                 int (*cb)(void *ctx, const char *name, unsigned ino, int is_dir, unsigned long long size), void *ctx);
long long pp_ufs2_read(struct pp_ufs2_rd *r, unsigned ino, unsigned long long off, void *buf, unsigned long long len);

/* ---- high level (pp_ufs2_src.c) ---- */
enum {
    PP_IMG_UNKNOWN = 0, PP_IMG_EXFAT = 1, PP_IMG_UFS2 = 2, PP_IMG_PFS = 3,   /* top-level kinds (pp_image_kind) */
    PP_IMG_PFS_EXFAT = 4, PP_IMG_PFS_UFS2 = 5,                               /* a PFS wrapping one exFAT / UFS2 image */
    PP_IMG_FOLDER = 9
};
int pp_image_kind(const char *path);
/* reads sce_sys/param.json of a folder or any readable image (layers are opened automatically):
 * title ID, title, total bytes, files and the effective kind (e.g. PP_IMG_PFS_EXFAT). Optional: icon_out (path)
 * receives sce_sys/icon0.png for a preview; *param_out receives the whole param.json (malloc'd, free()). 0 ok */
int pp_ffpkg_probe(const char *src, char *title_id, int tid_cap, char *title, int title_cap,
                   unsigned long long *bytes, int *files, int *kind, const char *icon_out, char **param_out);
/* builds out (UFS2 .ffpkg) from a folder or any readable image. new_title_id: NULL keeps the ID, else every
 * occurrence of the old ID in param.json is replaced (same length). 0 ok, 1 cancelled, -1 error (err). */
int pp_ffpkg_create(const char *src, const char *out, const char *new_title_id, const char *volname,
                    int (*progress)(void *ctx, unsigned long long done, unsigned long long total), void *pctx,
                    unsigned long long fpg_override, char *err, int errcap);
/* extracts a folder or any readable image into out_dir (created; must not exist). Same return values. */
int pp_tree_extract(const char *src, const char *out_dir, const char *new_title_id,
                    int (*progress)(void *ctx, unsigned long long done, unsigned long long total), void *pctx,
                    char *err, int errcap);

/* ---- v1.005: PS5 BACKPORT (lower the firmware a game declares: every executable's SDK pair + param.json) ---- */
struct pp_bp_report {
    unsigned target_ps5;                 /* the PS5 SDK written */
    int execs, need, ok_already, no_param, encrypted, unreadable;
    unsigned eboot_sdk, max_sdk;         /* eboot.bin's PS5 SDK, the highest of all */
    int param_changes; char old_sdk[24], old_req[24];  /* param.json: values changed, the first previous values */
    int fakelibs, ampr_index;            /* fakelib/ files, ampr_emu.index present (reported, never touched) */
    int fakelib_added, fakelib_skipped, fakelib_lowered;   /* fakelibs added / already in the image / SDK lowered */
    int retargets;                       /* imports renamed (ps5bp nid_retarget: 4h6F1LLbTiw -> IWIBBdTHit4, fw <= 7) */
    int tls_fixed, tls_done, tls_unknown;   /* ps5bp tls-atexit (target < 11): patched / already / not recognised */
    int gp_fixed, gp_done, gp_unknown;      /* ps5bp gamepresets-28 (target <= 4): request size 0x30 -> 0x28 */
    int sdp_fixed, sdp_done, sdp_unknown;   /* ps5bp savedata-prepare (target <= 4): mode 2/3/6 -> 0 */
    int ww_fixed;                           /* ps5bp wwise-71 (target <= 4, Wwise games): 7.1.4 configs -> 7.1 */
    int mf_fixed;                           /* ps5bp mapflex-flags (with the retarget, <= 7): flag 0x8000 cleared */
    int sdm_fixed, sdm_done, sdm_readonly, sdm_unknown;   /* ps5bp savedata-mount (target <= 4) */
    int fb_fixed, fb_done, fb_unknown;      /* ps5bp frostbite-8ch (target <= 4): EA AudioOut2 12 -> 8 channels */
    char problem[256];                   /* first encrypted / unreadable executable */
};
/* target firmware major (+ minor) -> the PS5 SDK / PS4 version pair (idlesauce's table, 11-13 ps5bp's lead); 0 ok */
int pp_bp_target(int major, int minor, unsigned *ps5, unsigned *ps4);   /* majors 1-13 */
void pp_bp_set_cap(unsigned console_ps5);   /* auto target: the PS5 SDK written never exceeds the console's own (0 = no cap) */
int pp_bp_verified(int major);              /* 1-10 confirmed; 11-13 = ps5bp's unconfirmed lead */
int pp_backport_analyze(const char *src, int major, int minor, struct pp_bp_report *r, char *err, int errcap);
/* any readable source -> a new .ffpkg, patched on the fly (the source is untouched) */
int pp_backport_image(const char *src, const char *out, int major, int minor, const char *volname,
                      const char *fakelib_dir /* NULL: none */, int (*progress)(void *, unsigned long long, unsigned long long), void *pctx,
                      struct pp_bp_report *r, char *err, int errcap);
/* a game folder in place; the originals of the changed files go to <originals>/<same path> (undo puts them back) */
int pp_backport_folder(const char *dir, const char *originals, int major, int minor, const char *fakelib_dir, struct pp_bp_report *r, char *err, int errcap);
int pp_backport_undo(const char *dir, const char *originals, int *restored, char *err, int errcap);
/* tests: the rows of ps5bp's rule `which` (0 gamepresets-28, 1 savedata-prepare) for one binary file, at address base */
int pp_bp_rule_rows(const char *path, int which, unsigned long long base, char *out, int cap);
#ifdef __cplusplus
}
#endif
#endif
