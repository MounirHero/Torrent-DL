#ifndef PP_XTREAM_H
#define PP_XTREAM_H
/* pp_xtream.h - client Xtream Codes API (IPTV panel) per PSPlay. C99.
 *
 * Flusso tipico:
 *   pp_xt_config cfg = {"http", "host.panel", 8080, "user", "pass"};
 *   pp_xt_account acc;
 *   pp_xt_account_info(http, &cfg, &acc);
 *   pp_xt_category *cats; int n;
 *   pp_xt_get_live_categories(http, &cfg, &cats, &n);
 *   pp_xt_stream *chs;
 *   pp_xt_get_live_streams(http, &cfg, cats[0].id, &chs, &n);
 *   char url[1024];
 *   pp_xt_live_url(url, sizeof(url), &cfg, chs[0].stream_id, "m3u8");
 *   // passare url al player
 */

#ifdef __cplusplus
extern "C" {
#endif

#include "psport_common.h"

#define PP_XT_ID_CAP   32
#define PP_XT_NAME_CAP 512
#define PP_XT_URL_CAP  1600

typedef struct {
    const char *scheme;   /* "http" o "https" */
    const char *host;     /* senza porta, senza slash */
    int port;             /* 0 = default (80/443) */
    const char *username;
    const char *password;
} pp_xt_config;

typedef struct {
    int auth;                        /* 1 = login ok */
    char status[32];                 /* "Active", "Expired"... */
    char exp_date[32];               /* unix timestamp in stringa */
    char is_trial[8];
    char max_connections[16];
    int max_connections_num;
    char allowed_output_formats[64]; /* "m3u8,ts" */
} pp_xt_account;

typedef struct {
    char id[PP_XT_ID_CAP];
    char name[PP_XT_NAME_CAP];
} pp_xt_category;

typedef struct {
    char stream_id[PP_XT_ID_CAP];
    char name[PP_XT_NAME_CAP];
    char icon[PP_XT_URL_CAP];
    char epg_channel_id[256];
    char category_id[PP_XT_ID_CAP];
    char added[32];
    int is_adult;
} pp_xt_stream;

typedef struct {
    char series_id[PP_XT_ID_CAP];
    char name[PP_XT_NAME_CAP];
    char cover[PP_XT_URL_CAP];
    char plot[1024];
    char genre[256];
    char rating[16];
} pp_xt_series;

typedef struct {
    char name[PP_XT_NAME_CAP];
    char cover[PP_XT_URL_CAP];
    char plot[2048];
    char cast[1024];
    char director[256];
    char genre[256];
    char rating[16];
    char release_date[32];
    char duration[64];
    char container_extension[16];    /* mp4, mkv... serve per l'URL VOD */
} pp_xt_vod_info;

/* --- account --- */
int pp_xt_account_info(psport_http *http, const pp_xt_config *cfg,
                       pp_xt_account *out);

/* --- categorie (array malloc'd, liberare con free()) --- */
int pp_xt_get_live_categories(psport_http *http, const pp_xt_config *cfg,
                              pp_xt_category **out, int *count);
int pp_xt_get_vod_categories(psport_http *http, const pp_xt_config *cfg,
                             pp_xt_category **out, int *count);
int pp_xt_get_series_categories(psport_http *http, const pp_xt_config *cfg,
                                pp_xt_category **out, int *count);

/* --- liste: category_id NULL = tutte --- */
int pp_xt_get_live_streams(psport_http *http, const pp_xt_config *cfg,
                           const char *category_id,
                           pp_xt_stream **out, int *count);
int pp_xt_get_vod_streams(psport_http *http, const pp_xt_config *cfg,
                          const char *category_id,
                          pp_xt_stream **out, int *count);
int pp_xt_get_series(psport_http *http, const pp_xt_config *cfg,
                     const char *category_id,
                     pp_xt_series **out, int *count);

/* --- dettaglio --- */
int pp_xt_get_vod_info(psport_http *http, const pp_xt_config *cfg,
                       const char *vod_id, pp_xt_vod_info *out);

/* serie: ritorna il JSON grezzo {info:{}, episodes:{}} come cJSON* in *out_json
 * (cast a void*; liberare con cJSON_Delete). Le chiavi di episodes sono i
 * numeri di stagione. */
int pp_xt_get_series_info(psport_http *http, const pp_xt_config *cfg,
                          const char *series_id, void **out_json);
/* EPG breve di un canale live (lista programmi "now/next"). */
int pp_xt_get_short_epg(psport_http *http, const pp_xt_config *cfg,
                        const char *stream_id, void **out_json);

/* --- costruttori URL (0 = ok) --- */
int pp_xt_live_url(char *out, size_t cap, const pp_xt_config *cfg,
                   const char *stream_id, const char *ext);  /* "m3u8" o "ts" */
int pp_xt_vod_url(char *out, size_t cap, const pp_xt_config *cfg,
                  const char *stream_id, const char *ext);   /* mp4, mkv... */
int pp_xt_episode_url(char *out, size_t cap, const pp_xt_config *cfg,
                      const char *episode_id, const char *ext);
int pp_xt_m3u_url(char *out, size_t cap, const pp_xt_config *cfg,
                  const char *output); /* "ts" o "m3u8" (get.php type=m3u_plus) */
int pp_xt_xmltv_url(char *out, size_t cap, const pp_xt_config *cfg);

#ifdef __cplusplus
}
#endif
#endif /* PP_XTREAM_H */
