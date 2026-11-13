/* v8.59: GameStream control protocol (Sunshine / GeForce Experience): pairing, server info, app list */
#ifndef PP_GAMESTREAM_H
#define PP_GAMESTREAM_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { char hostname[128], appversion[64], state[64], gfeversion[64]; int paired, current_game, codec_support; } pp_gs_info;
int pp_gs_init(const char *dir);                 /* certificate, key, unique id (created once) */
const char *pp_gs_uniqueid(void);
int pp_gs_serverinfo(const char *host, int https, pp_gs_info *out, char *err, size_t ecap);
int pp_gs_pair(const char *host, const char *pin, char *err, size_t ecap); /* blocks until done (PIN on the PC) */
int pp_gs_applist(const char *host, char *json, size_t cap, char *err, size_t ecap); /* [{"n":..,"id":..}] */
int pp_gs_is_paired_file(const char *host);
/* v8.60: start (or resume, if it is the game already running) a game; rikey = 16-byte input key.
   Returns 0 and the RTSP session URL. */
int pp_gs_launch(const char *host, int appid, int resume, int w, int h, int fps, const unsigned char rikey[16], int rikeyid,
                 char *session_url, size_t ucap, char *err, size_t ecap);
#ifdef __cplusplus
}
#endif
#endif
