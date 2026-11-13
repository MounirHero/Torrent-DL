#include "pp_xtream.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* helper interni                                                      */
/* ------------------------------------------------------------------ */

static char *xt_action_url(const pp_xt_config *cfg, const char *action,
                           const char *extra /* gia' escaped "k=v&k=v" o NULL */)
{
    char *u = psport_url_escape(cfg->username);
    char *p = psport_url_escape(cfg->password);
    char *e = extra ? psport_strdup(extra) : NULL;
    size_t cap;
    char *q, *url;
    if (!u || !p) { free(u); free(p); free(e); return NULL; }
    cap = strlen(u) + strlen(p) + (action ? strlen(action) + 8 : 0)
        + (e ? strlen(e) + 1 : 0) + 32;
    q = (char *)malloc(cap);
    if (!q) { free(u); free(p); free(e); return NULL; }
    snprintf(q, cap, "username=%s&password=%s", u, p);
    if (action)
        snprintf(q + strlen(q), cap - strlen(q), "&action=%s", action);
    if (e && e[0])
        snprintf(q + strlen(q), cap - strlen(q), "&%s", e);
    url = psport_url_build(cfg->scheme, cfg->host, cfg->port,
                           "/player_api.php", q);
    free(u); free(p); free(e); free(q);
    return url;
}

static int xt_get_json(psport_http *http, const pp_xt_config *cfg,
                       const char *action, const char *extra,
                       cJSON **out, long *status)
{
    char *url = xt_action_url(cfg, action, extra);
    char *body = NULL;
    long st = 0;
    int rc;
    if (!url) return PSPORT_ERR_MEM;
    rc = http->get(http, url, NULL, 0, 15000, &body, &st);
    free(url);
    if (rc != PSPORT_OK || !body) { free(body); if (status) *status = st; return PSPORT_ERR_HTTP; }
    if (status) *status = st;
    *out = cJSON_Parse(body);
    free(body);
    if (!*out) return PSPORT_ERR_JSON;
    return PSPORT_OK;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    snprintf(dst, cap, "%s", src);
}

static void copy_item_str(cJSON *obj, const char *key, char *dst, size_t cap)
{
    copy_str(dst, cap, psport_json_str(cJSON_GetObjectItemCaseSensitive(obj, key)));
}

static void copy_id(char *dst, size_t cap, cJSON *item)
{
    char buf[32];
    if (cJSON_IsString(item)) copy_str(dst, cap, item->valuestring);
    else if (cJSON_IsNumber(item)) {
        snprintf(buf, sizeof(buf), "%lld", (long long)item->valuedouble);
        copy_str(dst, cap, buf);
    } else dst[0] = '\0';
}

/* ------------------------------------------------------------------ */
/* account                                                             */
/* ------------------------------------------------------------------ */

int pp_xt_account_info(psport_http *http, const pp_xt_config *cfg,
                       pp_xt_account *out)
{
    cJSON *root = NULL, *ui;
    int rc;
    if (!http || !cfg || !out) return PSPORT_ERR_ARG;
    memset(out, 0, sizeof(*out));
    rc = xt_get_json(http, cfg, NULL, NULL, &root, NULL);
    if (rc != PSPORT_OK) return rc;
    ui = cJSON_GetObjectItemCaseSensitive(root, "user_info");
    if (!ui || cJSON_IsArray(ui)) {
        /* risposta di errore: {"user_info":[]} */
        cJSON_Delete(root);
        return PSPORT_ERR_AUTH;
    }
    out->auth = (int)psport_json_num(
        cJSON_GetObjectItemCaseSensitive(ui, "auth"), 0);
    copy_item_str(ui, "status", out->status, sizeof(out->status));
    copy_item_str(ui, "exp_date", out->exp_date, sizeof(out->exp_date));
    copy_item_str(ui, "is_trial", out->is_trial, sizeof(out->is_trial));
    copy_item_str(ui, "max_connections", out->max_connections,
                  sizeof(out->max_connections));
    out->max_connections_num = (int)psport_json_num(
        cJSON_GetObjectItemCaseSensitive(ui, "max_connections"), 0);
    cJSON_Delete(root);
    return out->auth ? PSPORT_OK : PSPORT_ERR_AUTH;
}

/* ------------------------------------------------------------------ */
/* categorie                                                           */
/* ------------------------------------------------------------------ */

static int xt_get_categories(psport_http *http, const pp_xt_config *cfg,
                             const char *action,
                             pp_xt_category **out, int *count)
{
    cJSON *root = NULL, *it = NULL;
    pp_xt_category *arr;
    int n = 0, i = 0;
    int rc = xt_get_json(http, cfg, action, NULL, &root, NULL);
    if (rc != PSPORT_OK) return rc;
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return PSPORT_ERR_JSON; }
    n = cJSON_GetArraySize(root);
    arr = (pp_xt_category *)calloc((size_t)(n ? n : 1), sizeof(*arr));
    if (!arr) { cJSON_Delete(root); return PSPORT_ERR_MEM; }
    cJSON_ArrayForEach(it, root) {
        copy_id(arr[i].id, sizeof(arr[i].id),
                cJSON_GetObjectItemCaseSensitive(it, "category_id"));
        copy_item_str(it, "category_name", arr[i].name, sizeof(arr[i].name));
        i++;
    }
    cJSON_Delete(root);
    *out = arr;
    *count = n;
    return PSPORT_OK;
}

int pp_xt_get_live_categories(psport_http *http, const pp_xt_config *cfg,
                              pp_xt_category **out, int *count)
{
    return xt_get_categories(http, cfg, "get_live_categories", out, count);
}

int pp_xt_get_vod_categories(psport_http *http, const pp_xt_config *cfg,
                             pp_xt_category **out, int *count)
{
    return xt_get_categories(http, cfg, "get_vod_categories", out, count);
}

int pp_xt_get_series_categories(psport_http *http, const pp_xt_config *cfg,
                                pp_xt_category **out, int *count)
{
    return xt_get_categories(http, cfg, "get_series_categories", out, count);
}

/* ------------------------------------------------------------------ */
/* stream (live + vod)                                                 */
/* ------------------------------------------------------------------ */

static int xt_get_streams(psport_http *http, const pp_xt_config *cfg,
                          const char *action, const char *category_id,
                          pp_xt_stream **out, int *count)
{
    char extra[128];
    cJSON *root = NULL, *it = NULL;
    pp_xt_stream *arr;
    int n = 0, i = 0;
    int rc;
    extra[0] = '\0';
    if (category_id && category_id[0])
        snprintf(extra, sizeof(extra), "category_id=%s", category_id);
    rc = xt_get_json(http, cfg, action, extra[0] ? extra : NULL, &root, NULL);
    if (rc != PSPORT_OK) return rc;
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return PSPORT_ERR_JSON; }
    n = cJSON_GetArraySize(root);
    arr = (pp_xt_stream *)calloc((size_t)(n ? n : 1), sizeof(*arr));
    if (!arr) { cJSON_Delete(root); return PSPORT_ERR_MEM; }
    cJSON_ArrayForEach(it, root) {
        cJSON *adult = cJSON_GetObjectItemCaseSensitive(it, "is_adult");
        copy_id(arr[i].stream_id, sizeof(arr[i].stream_id),
                cJSON_GetObjectItemCaseSensitive(it, "stream_id"));
        copy_item_str(it, "name", arr[i].name, sizeof(arr[i].name));
        copy_item_str(it, "stream_icon", arr[i].icon, sizeof(arr[i].icon));
        copy_item_str(it, "epg_channel_id", arr[i].epg_channel_id,
                      sizeof(arr[i].epg_channel_id));
        copy_id(arr[i].category_id, sizeof(arr[i].category_id),
                cJSON_GetObjectItemCaseSensitive(it, "category_id"));
        copy_item_str(it, "added", arr[i].added, sizeof(arr[i].added));
        arr[i].is_adult = (int)psport_json_num(adult, 0);
        i++;
    }
    cJSON_Delete(root);
    *out = arr;
    *count = n;
    return PSPORT_OK;
}

int pp_xt_get_live_streams(psport_http *http, const pp_xt_config *cfg,
                           const char *category_id,
                           pp_xt_stream **out, int *count)
{
    return xt_get_streams(http, cfg, "get_live_streams", category_id, out, count);
}

int pp_xt_get_vod_streams(psport_http *http, const pp_xt_config *cfg,
                          const char *category_id,
                          pp_xt_stream **out, int *count)
{
    return xt_get_streams(http, cfg, "get_vod_streams", category_id, out, count);
}

int pp_xt_get_series(psport_http *http, const pp_xt_config *cfg,
                     const char *category_id,
                     pp_xt_series **out, int *count)
{
    char extra[128];
    cJSON *root = NULL, *it = NULL;
    pp_xt_series *arr;
    int n = 0, i = 0;
    int rc;
    extra[0] = '\0';
    if (category_id && category_id[0])
        snprintf(extra, sizeof(extra), "category_id=%s", category_id);
    rc = xt_get_json(http, cfg, "get_series", extra[0] ? extra : NULL, &root, NULL);
    if (rc != PSPORT_OK) return rc;
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return PSPORT_ERR_JSON; }
    n = cJSON_GetArraySize(root);
    arr = (pp_xt_series *)calloc((size_t)(n ? n : 1), sizeof(*arr));
    if (!arr) { cJSON_Delete(root); return PSPORT_ERR_MEM; }
    cJSON_ArrayForEach(it, root) {
        copy_id(arr[i].series_id, sizeof(arr[i].series_id),
                cJSON_GetObjectItemCaseSensitive(it, "series_id"));
        copy_item_str(it, "name", arr[i].name, sizeof(arr[i].name));
        copy_item_str(it, "cover", arr[i].cover, sizeof(arr[i].cover));
        copy_item_str(it, "plot", arr[i].plot, sizeof(arr[i].plot));
        copy_item_str(it, "genre", arr[i].genre, sizeof(arr[i].genre));
        copy_item_str(it, "rating", arr[i].rating, sizeof(arr[i].rating));
        i++;
    }
    cJSON_Delete(root);
    *out = arr;
    *count = n;
    return PSPORT_OK;
}

/* ------------------------------------------------------------------ */
/* dettaglio VOD / serie / EPG                                         */
/* ------------------------------------------------------------------ */

int pp_xt_get_vod_info(psport_http *http, const pp_xt_config *cfg,
                       const char *vod_id, pp_xt_vod_info *out)
{
    char extra[128];
    cJSON *root = NULL, *info = NULL, *md = NULL;
    int rc;
    if (!http || !cfg || !vod_id || !out) return PSPORT_ERR_ARG;
    memset(out, 0, sizeof(*out));
    snprintf(extra, sizeof(extra), "vod_id=%s", vod_id);
    rc = xt_get_json(http, cfg, "get_vod_info", extra, &root, NULL);
    if (rc != PSPORT_OK) return rc;
    info = cJSON_GetObjectItemCaseSensitive(root, "info");
    md = cJSON_GetObjectItemCaseSensitive(root, "movie_data");
    if (info && cJSON_IsObject(info)) {
        copy_item_str(info, "movie_image", out->cover, sizeof(out->cover));
        copy_item_str(info, "plot", out->plot, sizeof(out->plot));
        copy_item_str(info, "cast", out->cast, sizeof(out->cast));
        copy_item_str(info, "director", out->director, sizeof(out->director));
        copy_item_str(info, "genre", out->genre, sizeof(out->genre));
        copy_item_str(info, "rating", out->rating, sizeof(out->rating));
        copy_item_str(info, "releasedate", out->release_date,
                      sizeof(out->release_date));
        copy_item_str(info, "duration", out->duration, sizeof(out->duration));
    }
    if (md && cJSON_IsObject(md)) {
        copy_item_str(md, "name", out->name, sizeof(out->name));
        copy_item_str(md, "container_extension", out->container_extension,
                      sizeof(out->container_extension));
    }
    cJSON_Delete(root);
    return PSPORT_OK;
}

int pp_xt_get_series_info(psport_http *http, const pp_xt_config *cfg,
                          const char *series_id, void **out_json)
{
    char extra[128];
    int rc;
    if (!out_json) return PSPORT_ERR_ARG;
    *out_json = NULL;
    if (!http || !cfg || !series_id) return PSPORT_ERR_ARG;
    snprintf(extra, sizeof(extra), "series_id=%s", series_id);
    rc = xt_get_json(http, cfg, "get_series_info", extra, (cJSON **)out_json, NULL);
    return rc;
}

int pp_xt_get_short_epg(psport_http *http, const pp_xt_config *cfg,
                        const char *stream_id, void **out_json)
{
    char extra[160];
    int rc;
    if (!out_json) return PSPORT_ERR_ARG;
    *out_json = NULL;
    if (!http || !cfg || !stream_id) return PSPORT_ERR_ARG;
    snprintf(extra, sizeof(extra), "stream_id=%s", stream_id);
    rc = xt_get_json(http, cfg, "get_short_epg", extra, (cJSON **)out_json, NULL);
    return rc;
}

/* ------------------------------------------------------------------ */
/* URL                                                                 */
/* ------------------------------------------------------------------ */

static int xt_stream_url(char *out, size_t cap, const pp_xt_config *cfg,
                         const char *kind, const char *id, const char *ext)
{
    char path[PP_XT_URL_CAP];
    char *u, *p;
    int n;
    if (!out || !cfg || !id || !ext) return PSPORT_ERR_ARG;
    u = psport_url_escape(cfg->username);
    p = psport_url_escape(cfg->password);
    if (!u || !p) { free(u); free(p); return PSPORT_ERR_MEM; }
    n = snprintf(path, sizeof(path), "/%s/%s/%s/%s.%s",
                 kind, u, p, id, ext);
    free(u); free(p);
    if (n < 0 || (size_t)n >= sizeof(path)) return PSPORT_ERR_ARG;
    {
        char portbuf[16];
        portbuf[0] = '\0';
        if (cfg->port > 0)
            snprintf(portbuf, sizeof(portbuf), ":%d", cfg->port);
        n = snprintf(out, cap, "%s://%s%s%s", cfg->scheme, cfg->host,
                     portbuf, path);
    }
    return (n < 0 || (size_t)n >= cap) ? PSPORT_ERR_ARG : PSPORT_OK;
}

int pp_xt_live_url(char *out, size_t cap, const pp_xt_config *cfg,
                   const char *stream_id, const char *ext)
{
    return xt_stream_url(out, cap, cfg, "live", stream_id, ext);
}

int pp_xt_vod_url(char *out, size_t cap, const pp_xt_config *cfg,
                  const char *stream_id, const char *ext)
{
    return xt_stream_url(out, cap, cfg, "movie", stream_id, ext);
}

int pp_xt_episode_url(char *out, size_t cap, const pp_xt_config *cfg,
                      const char *episode_id, const char *ext)
{
    return xt_stream_url(out, cap, cfg, "series", episode_id, ext);
}

int pp_xt_m3u_url(char *out, size_t cap, const pp_xt_config *cfg,
                  const char *output)
{
    char *u, *p, *q;
    size_t need;
    int n;
    if (!out || !cfg || !output) return PSPORT_ERR_ARG;
    u = psport_url_escape(cfg->username);
    p = psport_url_escape(cfg->password);
    if (!u || !p) { free(u); free(p); return PSPORT_ERR_MEM; }
    need = strlen(u) + strlen(p) + strlen(output) + 48;
    q = (char *)malloc(need);
    if (!q) { free(u); free(p); return PSPORT_ERR_MEM; }
    snprintf(q, need, "username=%s&password=%s&type=m3u_plus&output=%s", u, p, output);
    {
        char portbuf[16];
        portbuf[0] = '\0';
        if (cfg->port > 0) snprintf(portbuf, sizeof(portbuf), ":%d", cfg->port);
        n = snprintf(out, cap, "%s://%s%s/get.php?%s",
                     cfg->scheme, cfg->host, portbuf, q);
    }
    free(u); free(p); free(q);
    return (n < 0 || (size_t)n >= cap) ? PSPORT_ERR_ARG : PSPORT_OK;
}

int pp_xt_xmltv_url(char *out, size_t cap, const pp_xt_config *cfg)
{
    char *u, *p, *q;
    size_t need;
    int n;
    if (!out || !cfg) return PSPORT_ERR_ARG;
    u = psport_url_escape(cfg->username);
    p = psport_url_escape(cfg->password);
    if (!u || !p) { free(u); free(p); return PSPORT_ERR_MEM; }
    need = strlen(u) + strlen(p) + 32;
    q = (char *)malloc(need);
    if (!q) { free(u); free(p); return PSPORT_ERR_MEM; }
    snprintf(q, need, "username=%s&password=%s", u, p);
    {
        char portbuf[16];
        portbuf[0] = '\0';
        if (cfg->port > 0) snprintf(portbuf, sizeof(portbuf), ":%d", cfg->port);
        n = snprintf(out, cap, "%s://%s%s/xmltv.php?%s",
                     cfg->scheme, cfg->host, portbuf, q);
    }
    free(u); free(p); free(q);
    return (n < 0 || (size_t)n >= cap) ? PSPORT_ERR_ARG : PSPORT_OK;
}
