/* Ricerca torrent multi-provider: torrents-csv + YTS film + EZTV serie +
 * TPB (apibay) + NYAA. API pp_ts_result invariata (no UI/header). */
#include "pp_torrent_search.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
/* v101.99: http via pp_http (TLS mbedtls + resolver che funziona nel
 * payload) al posto di avio — avio non segue i redirect e il suo DNS
 * fallisce spesso sulla console, risultato: zero risultati. */
#include "cJSON.h"
#include "pp_http.h"

#define PP_TS_BUF (1024 * 1024)
#define PP_TS_CAP_TCSV  25
#define PP_TS_CAP_YTS   20
#define PP_TS_CAP_EZTV  15
#define PP_TS_CAP_NYAA  20

/* v101.102: almeno una risposta HTTP valida durante l'ultima ricerca?
 * Serve alla UI per distinguere "nessun risultato" da "rete bloccata". */
static int s_any_http_ok = 0;
int pp_torrent_search_netfail(void) { return !s_any_http_ok; }

/* v101.102: torrents-csv.com per primo — indice generale con API JSON
 * pulita, non nella lista dei domini oscurati (testato raggiungibile).
 * YTS: yts.gg risponde 200 diretto; yts.lt/yts.bz fanno 301 -> yts.gg
 * (ora seguiti da pp_http_request). yts.mx e' morto ma resta in coda
 * come ultima spiaggia: il fallimento DNS costa poco. */
static const char *g_tcsv_bases[] = {
    "https://torrents-csv.com/service/search", NULL };
static const char *g_bases[] = {
    "https://yts.gg/api/v2/list_movies.json",
    "https://movies-api.accel.li/api/v2/list_movies.json",
    "https://yts.lt/api/v2/list_movies.json",
    "https://yts.bz/api/v2/list_movies.json",
    "https://yts.mx/api/v2/list_movies.json", NULL };
static const char *g_eztv_bases[] = {
    "https://eztvx.to/api/get-torrents",
    "https://eztv.re/api/get-torrents",
    "https://eztv.ag/api/get-torrents", NULL };
static const char *g_tpb_bases[] = {
    "https://apibay.org/q.php", NULL };
static const char *g_nyaa_bases[] = {
    "https://nyaa.si/", "https://nyaa.iss.ink/", NULL };
static const char *g_trackers[] = {
    "udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce",
    "udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce",
    "udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce", NULL };

static int http_get(const char *url, char *out, int cap)
{
    pp_http_response resp;
    char err[128] = {0};
    size_t n;
    out[0] = 0;
    memset(&resp, 0, sizeof(resp));
    if (pp_http_request("GET", url, "User-Agent: PSPlay/3.0\r\n", NULL,
                        &resp, err, sizeof(err)) != 1 || resp.status != 200 ||
        !resp.body) {
        extern void pp_log_write(const char*, const char*, const char*, ...);
        pp_log_write("torrent", "http_get", "FAIL %s (rc status=%d err=%s)",
                     url, resp.status, err);
        pp_http_response_free(&resp);
        return -1;
    }
    s_any_http_ok = 1;   /* v101.102: almeno un provider risponde */
    n = resp.body_len;
    if (n > (size_t)cap - 1) n = (size_t)cap - 1;
    memcpy(out, resp.body, n);
    out[n] = 0;
    pp_http_response_free(&resp);
    return (int)n;
}

static void url_encode(const char *in, char *out, int cap)
{
    static const char *hex = "0123456789ABCDEF"; int o = 0;
    for (; in && *in && o < cap - 4; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else if (c == ' ') out[o++] = '+';
        else { out[o++] = '%'; out[o++] = hex[(c >> 4) & 0xF]; out[o++] = hex[c & 0xF]; }
    }
    out[o] = 0;
}

static void build_magnet(const char *hash, const char *name, char *out, int cap)
{
    char enc[220]; int o, i;
    url_encode(name, enc, sizeof(enc));
    o = snprintf(out, (size_t)cap, "magnet:?xt=urn:btih:%s&dn=%s", hash, enc);
    for (i = 0; g_trackers[i] && o < cap - 70; i++)
        o += snprintf(out + o, (size_t)(cap - o), "&tr=%s", g_trackers[i]);
}

static int btih_of(const char *magnet, char *out40)
{
    const char *p = magnet ? strstr(magnet, "btih:") : NULL; int i;
    if (!p) return -1; p += 5;
    for (i = 0; i < 40; i++) {
        char c = p[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return -1;
        out40[i] = (c >= 'A' && c <= 'F') ? (char)(c + 32) : c;
    }
    out40[40] = 0; return 0;
}

static int result_dup(const pp_ts_result *have, int n, const char *magnet)
{
    char h[41], e[41]; int i;
    if (btih_of(magnet, h) != 0) return 0;
    for (i = 0; i < n; i++)
        if (btih_of(have[i].magnet, e) == 0 && strcmp(h, e) == 0) return 1;
    return 0;
}

static void fmt_size_bytes(double b, char *out, size_t cap)
{
    if (b >= 1099511627776.0) snprintf(out, cap, "%.2f TB", b / 1099511627776.0);
    else if (b >= 1073741824.0) snprintf(out, cap, "%.2f GB", b / 1073741824.0);
    else if (b >= 1048576.0) snprintf(out, cap, "%.1f MB", b / 1048576.0);
    else snprintf(out, cap, "%.0f KB", b / 1024.0);
}

/* v101.102: torrents-csv — {"torrents":[{"infohash","name","size_bytes",
 * "seeders","leechers",...}]}. Indice generale (film, serie, giochi). */
static int parse_tcsv(const char *json, pp_ts_result *out, int max_out)
{
    cJSON *root = cJSON_Parse(json); cJSON *tors, *t; int n = 0;
    if (!root) return -1;
    tors = cJSON_GetObjectItem(root, "torrents");
    if (!cJSON_IsArray(tors)) { cJSON_Delete(root); return 0; }
    cJSON_ArrayForEach(t, tors) {
        cJSON *hash = cJSON_GetObjectItem(t, "infohash");
        cJSON *name = cJSON_GetObjectItem(t, "name");
        cJSON *sz = cJSON_GetObjectItem(t, "size_bytes");
        cJSON *seed = cJSON_GetObjectItem(t, "seeders");
        cJSON *leech = cJSON_GetObjectItem(t, "leechers");
        if (n >= max_out) break;
        if (!hash || !cJSON_IsString(hash) || strlen(hash->valuestring) != 40) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%s",
            (name && cJSON_IsString(name)) ? name->valuestring : "?");
        if (sz && cJSON_IsNumber(sz))
            fmt_size_bytes(sz->valuedouble, out[n].size, sizeof(out[n].size));
        else snprintf(out[n].size, sizeof(out[n].size), "?");
        out[n].seeds = (seed && cJSON_IsNumber(seed)) ? (int)seed->valuedouble : 0;
        out[n].leech = (leech && cJSON_IsNumber(leech)) ? (int)leech->valuedouble : 0;
        build_magnet(hash->valuestring, out[n].name, out[n].magnet, (int)sizeof(out[n].magnet));
        n++;
    }
    cJSON_Delete(root); return n;
}

static int parse_movies(const char *json, pp_ts_result *out, int max_out)
{
    cJSON *root = cJSON_Parse(json); cJSON *data, *movies, *m; int n = 0;
    if (!root) return -1;
    data = cJSON_GetObjectItem(root, "data");
    movies = data ? cJSON_GetObjectItem(data, "movies") : NULL;
    if (!movies || !cJSON_IsArray(movies)) { cJSON_Delete(root); return 0; }
    cJSON_ArrayForEach(m, movies) {
        cJSON *title = cJSON_GetObjectItem(m, "title_long");
        cJSON *tors = cJSON_GetObjectItem(m, "torrents"); cJSON *t;
        if (!tors || !cJSON_IsArray(tors)) continue;
        cJSON_ArrayForEach(t, tors) {
            cJSON *hash = cJSON_GetObjectItem(t, "hash");
            cJSON *qual = cJSON_GetObjectItem(t, "quality");
            cJSON *seed = cJSON_GetObjectItem(t, "seeds");
            cJSON *peer = cJSON_GetObjectItem(t, "peers");
            cJSON *size = cJSON_GetObjectItem(t, "size");
            if (n >= max_out) break;
            if (!hash || !cJSON_IsString(hash) || strlen(hash->valuestring) < 40) continue;
            snprintf(out[n].name, sizeof(out[n].name), "%s  [%s]",
                (title && cJSON_IsString(title)) ? title->valuestring : "?",
                (qual && cJSON_IsString(qual)) ? qual->valuestring : "?");
            snprintf(out[n].size, sizeof(out[n].size), "%s",
                (size && cJSON_IsString(size)) ? size->valuestring : "?");
            out[n].seeds = (seed && cJSON_IsNumber(seed)) ? (int)seed->valuedouble : 0;
            out[n].leech = (peer && cJSON_IsNumber(peer)) ? (int)peer->valuedouble : 0;
            build_magnet(hash->valuestring, out[n].name, out[n].magnet, (int)sizeof(out[n].magnet));
            n++;
        }
        if (n >= max_out) break;
    }
    cJSON_Delete(root); return n;
}

static int parse_eztv(const char *json, pp_ts_result *out, int max_out)
{
    cJSON *root = cJSON_Parse(json); cJSON *torrents, *t; int n = 0;
    if (!root) return -1;
    torrents = cJSON_GetObjectItem(root, "torrents");
    if (!cJSON_IsArray(torrents)) { cJSON_Delete(root); return 0; }
    cJSON_ArrayForEach(t, torrents) {
        cJSON *title = cJSON_GetObjectItem(t, "title");
        cJSON *mag = cJSON_GetObjectItem(t, "magnet_url");
        cJSON *sz = cJSON_GetObjectItem(t, "size_bytes");
        cJSON *seed = cJSON_GetObjectItem(t, "seeds");
        if (n >= max_out) break;
        if (!mag || !cJSON_IsString(mag) || strncmp(mag->valuestring, "magnet:?", 8) != 0) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%s",
            (title && cJSON_IsString(title)) ? title->valuestring : "?");
        if (sz && cJSON_IsNumber(sz)) {
            double b = sz->valuedouble;
            if (b >= 1099511627776.0) snprintf(out[n].size, sizeof(out[n].size), "%.2f TB", b / 1099511627776.0);
            else if (b >= 1073741824.0) snprintf(out[n].size, sizeof(out[n].size), "%.2f GB", b / 1073741824.0);
            else if (b >= 1048576.0) snprintf(out[n].size, sizeof(out[n].size), "%.1f MB", b / 1048576.0);
            else snprintf(out[n].size, sizeof(out[n].size), "%.0f KB", b / 1024.0);
        } else snprintf(out[n].size, sizeof(out[n].size), "?");
        out[n].seeds = (seed && cJSON_IsNumber(seed)) ? (int)seed->valuedouble : 0;
        out[n].leech = 0;
        snprintf(out[n].magnet, sizeof(out[n].magnet), "%s", mag->valuestring);
        n++;
    }
    cJSON_Delete(root); return n;
}

static int parse_nyaa(const char *html, pp_ts_result *out, int max_out)
{
    int n = 0; const char *p = html;
    while (n < max_out && p) {
        const char *row = strstr(p, "<tr");
        const char *row_end, *mag, *mend, *c, *t;
        const char *title = NULL; char hash[41]; int counts[3], ndc = 0; size_t tl;
        if (!row) break;
        row_end = strstr(row, "</tr>"); if (!row_end) break;
        mag = strstr(row, "magnet:?xt=urn:btih:");
        if (mag && mag < row_end && btih_of(mag + 8, hash) == 0) {
            mend = strchr(mag, '"'); if (!mend || mend > row_end) mend = row_end;
            if ((size_t)(mend - mag) >= sizeof(out[n].magnet)) { p = row_end + 5; continue; }
            t = row;
            while ((t = strstr(t, "title=\"")) != NULL && t < mag) { title = t + 7; t += 7; }
            if (!title || title >= row_end) { p = row_end + 5; continue; }
            {
                const char *te = strchr(title, '"');
                if (!te || te > row_end) { p = row_end + 5; continue; }
                tl = (size_t)(te - title);
                if (tl == 0 || tl >= sizeof(out[n].name)) { p = row_end + 5; continue; }
                memcpy(out[n].name, title, tl); out[n].name[tl] = 0;
            }
            out[n].size[0] = 0; c = mag;
            while (ndc < 3 && (c = strstr(c, "<td")) != NULL && c < row_end) {
                const char *gt = strchr(c, '>');
                const char *ce, *ge, *q; int all_digit = 1;
                if (!gt || gt >= row_end) break;
                gt++; ce = strstr(gt, "</td>"); if (!ce || ce > row_end) break;
                while (gt < ce && (*gt == ' ' || *gt == '\t' || *gt == '\n')) gt++;
                ge = ce;
                while (ge > gt && (ge[-1] == ' ' || ge[-1] == '\t' || ge[-1] == '\n')) ge--;
                if (gt >= ge) { c = ce + 5; continue; }
                for (q = gt; q < ge; q++) if (*q < '0' || *q > '9') { all_digit = 0; break; }
                if (all_digit) counts[ndc++] = atoi(gt);
                else if (!out[n].size[0]) {
                    size_t sl = (size_t)(ge - gt);
                    if (sl >= sizeof(out[n].size)) sl = sizeof(out[n].size) - 1;
                    memcpy(out[n].size, gt, sl); out[n].size[sl] = 0;
                }
                c = ce + 5;
            }
            memcpy(out[n].magnet, mag, (size_t)(mend - mag));
            out[n].magnet[mend - mag] = 0;
            out[n].seeds = ndc > 0 ? counts[0] : 0;
            out[n].leech = ndc > 1 ? counts[1] : 0;
            n++;
        }
        p = row_end + 5;
    }
    return n;
}

static int parse_tpb(const char *json, pp_ts_result *out, int max_out)
{
    /* apibay: [{"id","name","info_hash","leechers","seeders","size",...}...]
     * Risposta "nessun risultato": [{"id":"0","name":"No results returned"...}] */
    cJSON *root = cJSON_Parse(json); cJSON *t; int n = 0;
    if (!root) return -1;
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return 0; }
    cJSON_ArrayForEach(t, root) {
        cJSON *id = cJSON_GetObjectItem(t, "id");
        cJSON *name = cJSON_GetObjectItem(t, "name");
        cJSON *hash = cJSON_GetObjectItem(t, "info_hash");
        cJSON *seed = cJSON_GetObjectItem(t, "seeders");
        cJSON *leech = cJSON_GetObjectItem(t, "leechers");
        cJSON *sz = cJSON_GetObjectItem(t, "size");
        if (n >= max_out) break;
        if (id && cJSON_IsString(id) && strcmp(id->valuestring, "0") == 0) break;
        if (!hash || !cJSON_IsString(hash) || strlen(hash->valuestring) != 40) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%s",
            (name && cJSON_IsString(name)) ? name->valuestring : "?");
        if (sz && cJSON_IsString(sz)) {
            double b = atof(sz->valuestring);
            if (b >= 1099511627776.0) snprintf(out[n].size, sizeof(out[n].size), "%.2f TB", b / 1099511627776.0);
            else if (b >= 1073741824.0) snprintf(out[n].size, sizeof(out[n].size), "%.2f GB", b / 1073741824.0);
            else if (b >= 1048576.0) snprintf(out[n].size, sizeof(out[n].size), "%.1f MB", b / 1048576.0);
            else snprintf(out[n].size, sizeof(out[n].size), "%.0f KB", b / 1024.0);
        } else snprintf(out[n].size, sizeof(out[n].size), "?");
        out[n].seeds = (seed && cJSON_IsString(seed)) ? atoi(seed->valuestring) : 0;
        out[n].leech = (leech && cJSON_IsString(leech)) ? atoi(leech->valuestring) : 0;
        build_magnet(hash->valuestring, out[n].name, out[n].magnet, (int)sizeof(out[n].magnet));
        n++;
    }
    cJSON_Delete(root); return n;
}

int pp_torrent_search(const char *query, pp_ts_result *out, int max_out)
{
    char enc[300], url[700]; char *buf; int i, n = 0;
    if (!query || !query[0] || !out || max_out <= 0) return 0;
    buf = malloc(PP_TS_BUF); if (!buf) return 0;
    url_encode(query, enc, sizeof(enc));
    s_any_http_ok = 0;
    /* v101.102: torrents-csv per primo (indice generale, non oscurato) */
    for (i = 0; g_tcsv_bases[i] && n < max_out; i++) {
        pp_ts_result tmp[PP_TS_CAP_TCSV]; int got, k;
        snprintf(url, sizeof(url), "%s?q=%s&size=%d", g_tcsv_bases[i], enc, PP_TS_CAP_TCSV);
        if (http_get(url, buf, PP_TS_BUF) <= 0) continue;
        got = parse_tcsv(buf, tmp, PP_TS_CAP_TCSV); if (got <= 0) continue;
        for (k = 0; k < got && n < max_out; k++)
            if (!result_dup(out, n, tmp[k].magnet)) out[n++] = tmp[k];
        break;
    }
    /* v9.25: general indexes first (TPB right after torrents-csv), then TV, films, anime */
    for (i = 0; g_tpb_bases[i] && n < max_out; i++) {
        pp_ts_result tmp[PP_TS_CAP_NYAA]; int got, k;
        snprintf(url, sizeof(url), "%s?q=%s", g_tpb_bases[i], enc);
        if (http_get(url, buf, PP_TS_BUF) <= 0) continue;
        got = parse_tpb(buf, tmp, PP_TS_CAP_NYAA); if (got <= 0) continue;
        for (k = 0; k < got && n < max_out; k++)
            if (!result_dup(out, n, tmp[k].magnet)) out[n++] = tmp[k];
        break;
    }
    for (i = 0; g_bases[i] && n < max_out; i++) {
        pp_ts_result tmp[PP_TS_CAP_YTS]; int got, k;
        snprintf(url, sizeof(url), "%s?query_term=%s&limit=%d&sort_by=seeds", g_bases[i], enc, PP_TS_CAP_YTS);
        if (http_get(url, buf, PP_TS_BUF) <= 0) continue;
        got = parse_movies(buf, tmp, PP_TS_CAP_YTS); if (got <= 0) continue;
        for (k = 0; k < got && n < max_out; k++)
            if (!result_dup(out, n, tmp[k].magnet)) out[n++] = tmp[k];
        break;
    }
    for (i = 0; g_eztv_bases[i] && n < max_out; i++) {
        pp_ts_result tmp[PP_TS_CAP_EZTV]; int got, k;
        snprintf(url, sizeof(url), "%s?limit=%d&keywords=%s", g_eztv_bases[i], PP_TS_CAP_EZTV * 2, enc);
        if (http_get(url, buf, PP_TS_BUF) <= 0) continue;
        got = parse_eztv(buf, tmp, PP_TS_CAP_EZTV); if (got <= 0) continue;
        for (k = 0; k < got && n < max_out; k++)
            if (!result_dup(out, n, tmp[k].magnet)) out[n++] = tmp[k];
        break;
    }
    for (i = 0; g_nyaa_bases[i] && n < max_out; i++) {
        pp_ts_result tmp[PP_TS_CAP_NYAA]; int got, k;
        snprintf(url, sizeof(url), "%s?q=%s&p=1&s=seeders&o=desc", g_nyaa_bases[i], enc);
        if (http_get(url, buf, PP_TS_BUF) <= 0) continue;
        got = parse_nyaa(buf, tmp, PP_TS_CAP_NYAA); if (got <= 0) continue;
        for (k = 0; k < got && n < max_out; k++)
            if (!result_dup(out, n, tmp[k].magnet)) out[n++] = tmp[k];
        break;
    }
    free(buf);
    /* v9.25: best-alive first, whatever the kind (stable insertion sort on seeders) */
    for (i = 1; i < n; i++) {
        pp_ts_result key = out[i]; int j = i - 1;
        while (j >= 0 && out[j].seeds < key.seeds) { out[j + 1] = out[j]; j--; }
        out[j + 1] = key;
    }
    /* v101.99: logcat torrent — quanti risultati per query */
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("torrent", __func__, "query='%.60s' results=%d netfail=%d", query, n, s_any_http_ok ? 0 : 1); }
    return n;
}
