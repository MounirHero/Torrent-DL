/* pp_classics.h — PS Play v1.005 PKG Matrix: PS1 / PS2 / PSP games as PS4 Classics app folders (pp_classics.c) */
#ifndef PP_CLASSICS_H
#define PP_CLASSICS_H
#ifdef __cplusplus
extern "C" {
#endif
enum { PP_CL_UNKNOWN = 0, PP_CL_PS1 = 1, PP_CL_PS2 = 2, PP_CL_PSP = 3 };
struct pp_classic_info {
    int platform;
    char game_id[32];           /* SLUS_215.89 / SCUS_944.26 / ULUS-10041 */
    char title[128];            /* PSP: PARAM.SFO TITLE (PS1/PS2 discs carry none) */
    int encrypted;              /* PSP: EBOOT.BIN still encrypted (~PSP) */
    unsigned long long size;
    char cue[1024];             /* PS1: the .cue next to the .bin, if any */
};
/* reads an ISO (PS2, PSP) or a raw 2352-byte BIN (PS1); icon_out receives PSP_GAME/ICON0.PNG. 0 ok */
int pp_classic_probe(const char *path, struct pp_classic_info *out, const char *icon_out);
/* any file of a disc image ("PSP_GAME/PIC1.PNG") copied to out_path; 0 ok */
int pp_classic_extract_file(const char *image, const char *inner, const char *out_path, unsigned max_size);
/* PS4 param.sfo with the builder's field set (APP_TYPE 1, CATEGORY gd, ...) */
int pp_sfo_write(const char *out_path, const char *title, const char *title_id, const char *content_id);
void pp_classic_content_id(int platform, const char *title_id, const char *game_id, char *out, int cap);
struct pp_classic_opts {
    int platform;
    const char *template_dir;   /* the user's emulator template (has eboot.bin) */
    const char *disc, *cue, *icon, *pic;   /* icon -> sce_sys/icon0.png, pic -> sce_sys/pic0.png (both optional) */
    const char *out_dir;        /* created; must not exist */
    const char *title, *title_id, *game_id;
    int skip_disc;              /* 1 = the disc is not copied (pp_pkg_build adds it from where it is, as the GP4 orig_path
                                   of PS-Classics-fPKG-Builder): PS1 data/disc1.bin, PS2 image/disc01.iso, PSP data/USER_L0.IMG */
};
/* where the disc goes inside the app / package ("image/disc01.iso" ...) */
const char *pp_classic_disc_target(int platform);
/* 0 ok, 1 cancelled, -1 error (err); the partial folder is removed on failure */
int pp_classic_build(const struct pp_classic_opts *o, int (*progress)(void *ctx, unsigned long long done, unsigned long long total),
                     void *pctx, char *err, int errcap);
#ifdef __cplusplus
}
#endif
#endif
