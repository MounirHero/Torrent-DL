/* pp_chd.h - PS Play v1.005: CHD disc images (MAME chdman createcd / createdvd) for the PS Classics converter, read
 * through the libchdr already linked in the eboot (PS1 core). It exposes the disc the PS4 Classics emulators want,
 * without extracting it first:
 *   CD  : the data track (track 1) as a raw 2352-byte BIN (PS1), or as a 2048-byte ISO (PS2 CD games)
 *   DVD : the 2048-byte ISO (PS2)
 * Track layout as PCSX-ReARMed's cdriso.c reads CHDs: track 1 starts at CHD frame PREGAP, frames are 2352 + 96 bytes.
 * CD audio tracks are counted but not exported (PS Play has no cue2toc for the PS1 emulator yet). */
#ifndef PP_CHD_H
#define PP_CHD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct pp_chd pp_chd;
pp_chd *pp_chd_open(const char *path, char *err, size_t cap);
void pp_chd_close(pp_chd *c);
int pp_chd_is_cd(const pp_chd *c);
int pp_chd_audio_tracks(const pp_chd *c);       /* CD: tracks after the data track that are AUDIO */
int pp_chd_raw(const pp_chd *c);                /* 1 = the data track is stored as raw 2352-byte sectors (a BIN can be made) */
/* the exported image: iso = 1 -> 2048 bytes per sector, iso = 0 -> raw 2352 (CD with raw data track only) */
uint64_t pp_chd_size(const pp_chd *c, int iso);
int pp_chd_read(pp_chd *c, int iso, uint64_t off, void *buf, size_t n);   /* 0 ok */
/* for callers with the pp_pkg_extra / pread shape */
int pp_chd_read_iso(void *c, uint64_t off, void *buf, size_t n);
int pp_chd_read_bin(void *c, uint64_t off, void *buf, size_t n);
/* writes the exported image to a file (iso / bin); progress may be NULL and returns non-zero to cancel. 0 ok, 1 cancelled */
int pp_chd_export(pp_chd *c, int iso, const char *out_path, int (*progress)(void *, unsigned long long, unsigned long long),
                  void *ctx, char *err, size_t cap);
/* 1 if the path ends with .chd (any case) */
int pp_chd_is_chd_path(const char *path);
#ifdef __cplusplus
}
#endif
#endif
