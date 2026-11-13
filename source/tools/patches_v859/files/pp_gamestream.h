/* v8.59: GameStream control protocol (Sunshine / GeForce Experience): pairing, server info, app list */
#ifndef PP_GAMESTREAM_H
#define PP_GAMESTREAM_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { char hostname[128], appversion[64], state[64]; int paired, current_game; } pp_gs_info;
int pp_gs_init(const char *dir);                 /* certificate, key, unique id (created once) */
const char *pp_gs_uniqueid(void);
int pp_gs_serverinfo(const char *host, int https, pp_gs_info *out, char *err, size_t ecap);
int pp_gs_pair(const char *host, const char *pin, char *err, size_t ecap); /* blocks until done (PIN on the PC) */
int pp_gs_applist(const char *host, char *json, size_t cap, char *err, size_t ecap); /* [{"n":..,"id":..}] */
int pp_gs_is_paired_file(const char *host);
#ifdef __cplusplus
}
#endif
#endif
