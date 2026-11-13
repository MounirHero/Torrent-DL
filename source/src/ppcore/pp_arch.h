/* PS PLAY 3.0 v76 — archivi zip/rar/7z/tar (libarchive) */
#ifndef PP_ARCH_H
#define PP_ARCH_H

#define PP_ARCH_MAX_ENTRIES 512
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[512];
    long size;
    int  is_dir;
} PpArchEntry;

/* enumera le voci di un archivio (zip/rar/7z/tar; multipart rar seguito
 * automaticamente se i segmenti .r00/.r01 sono nella stessa dir) */
int pp_arch_list(const char *path, PpArchEntry *out, int max);

/* estrai TUTTO l'archivio in dest_dir (crea se serve). 0 ok. */
int pp_arch_extract_here(const char *arch, const char *dest_dir);

/* estrai una singola voce in dest_dir. 0 ok. */
int pp_arch_extract_entry(const char *arch, const char *entry, const char *dest_dir);

int pp_arch_is_archive(const char *path);

/* ultimo errore libarchive (per diagnostica) */
const char *pp_arch_last_error(void);

#ifdef __cplusplus
}
#endif
#endif
