/* ptdld_sources - Torrent & DL search providers.
 * Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Integrated free providers plus optional Torznab sources (Prowlarr, Jackett,
 * and any number of user-added ones). The logic mirrors the on-console engine
 * in src/ppcore/pp_torrent_search.c, but it talks over libcurl (the transport
 * the ptdld service already links) instead of the mbedTLS client, and it fills
 * the service's own ptdl_hit records. */
#include "ptdld_sources.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <curl/curl.h>
#include "cJSON.h"

/* ------------------------------------------------------------------ HTTP */

typedef struct { char *p; size_t n, cap; } hbuf;

static size_t hbuf_write(void *ptr, size_t sz, size_t nm, void *ud)
{
    hbuf *b = (hbuf *)ud;
    size_t add = sz * nm;
    if (b->n + add + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 8192;
        while (nc < b->n + add + 1) nc *= 2;
        char *np = (char *)realloc(b->p, nc);
        if (!np) return 0;
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->n, ptr, add);
    b->n += add; b->p[b->n] = 0;
    return nm;
}

/* GET url into a heap buffer (caller frees *out). Returns the HTTP status, 0 on error. */
static long http_body(const char *url, char **out)
{
    *out = NULL;
    CURL *c = curl_easy_init();
    if (!c) return 0;
    hbuf b = {0};
    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "Accept: application/json, application/rss+xml, text/html;q=0.8, */*;q=0.5");
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, hbuf_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (PlayStation 5; TorrentDL/1.0)");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { free(b.p); return 0; }
    *out = b.p;
    return code;
}

/* ---------------------------------------------------------------- helpers */

static void url_encode(const char *s, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; s && *s && o + 4 < cap; ++s) {
        unsigned char c = (unsigned char)*s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

/* Public trackers folded into every magnet we build from a bare info-hash. */
static const char *g_trackers[] = {
    "udp://tracker.opentrackr.org:1337/announce",
    "udp://open.demonii.com:1337/announce",
    "udp://tracker.torrent.eu.org:451/announce",
    "udp://exodus.desync.com:6969/announce",
    "udp://tracker.openbittorrent.com:6969/announce",
};

static void build_magnet(const char *btih, const char *name, char *out, size_t cap)
{
    char enc[512];
    url_encode(name ? name : "", enc, sizeof enc);
    int o = snprintf(out, cap, "magnet:?xt=urn:btih:%s", btih);
    if (o < 0) { out[0] = 0; return; }
    if (name && *name && (size_t)o + 4 < cap)
        o += snprintf(out + o, cap - (size_t)o, "&dn=%s", enc);
    for (size_t i = 0; i < sizeof(g_trackers) / sizeof(g_trackers[0]) && (size_t)o + 80 < cap; i++) {
        char te[160];
        url_encode(g_trackers[i], te, sizeof te);
        o += snprintf(out + o, cap - (size_t)o, "&tr=%s", te);
    }
}

/* Lower-case 40-hex info-hash out of a magnet link, for de-duplication. */
static int btih_of(const char *link, char *out41)
{
    const char *p = link ? strstr(link, "btih:") : NULL;
    if (!p) return 0;
    p += 5;
    int i = 0;
    for (; i < 40 && isxdigit((unsigned char)p[i]); i++)
        out41[i] = (char)tolower((unsigned char)p[i]);
    out41[i] = 0;
    return i == 40;
}

static long long human_to_bytes(const char *s)
{
    if (!s) return 0;
    double v = atof(s);
    const char *u = s;
    while (*u && (isdigit((unsigned char)*u) || *u == '.' || *u == ' ' || *u == ',')) u++;
    long long mul = 1;
    if      (!strncasecmp(u, "Ki", 2) || !strncasecmp(u, "KB", 2) || *u == 'K') mul = 1024LL;
    else if (!strncasecmp(u, "Mi", 2) || !strncasecmp(u, "MB", 2) || *u == 'M') mul = 1024LL * 1024;
    else if (!strncasecmp(u, "Gi", 2) || !strncasecmp(u, "GB", 2) || *u == 'G') mul = 1024LL * 1024 * 1024;
    else if (!strncasecmp(u, "Ti", 2) || !strncasecmp(u, "TB", 2) || *u == 'T') mul = 1024LL * 1024 * 1024 * 1024;
    return (long long)(v * (double)mul);
}

/* cJSON field readers that tolerate number-or-string encodings. */
static long long j_ll(const cJSON *o, const char *k)
{
    cJSON *v = cJSON_GetObjectItem((cJSON *)o, k);
    if (cJSON_IsNumber(v)) return (long long)v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring) return atoll(v->valuestring);
    return 0;
}
static int j_int(const cJSON *o, const char *k) { return (int)j_ll(o, k); }
static const char *j_str(const cJSON *o, const char *k)
{
    cJSON *v = cJSON_GetObjectItem((cJSON *)o, k);
    return (cJSON_IsString(v) && v->valuestring) ? v->valuestring : NULL;
}
static const char *first_str(cJSON *o, const char **keys, int n)
{
    for (int i = 0; i < n; i++) { const char *v = j_str(o, keys[i]); if (v && *v) return v; }
    return NULL;
}
static long long first_ll(cJSON *o, const char **keys, int n)
{
    for (int i = 0; i < n; i++) {
        cJSON *v = cJSON_GetObjectItem(o, keys[i]);
        if (v && (cJSON_IsNumber(v) || cJSON_IsString(v))) return j_ll(o, keys[i]);
    }
    return 0;
}

/* Copy the text between a and b (within [hay,end)) into out. Returns end of match. */
static const char *find_between(const char *hay, const char *end,
                                const char *a, const char *b, char *out, size_t cap)
{
    out[0] = 0;
    const char *p = strstr(hay, a);
    if (!p || p >= end) return NULL;
    p += strlen(a);
    const char *q = strstr(p, b);
    if (!q || q > end) return NULL;
    size_t n = (size_t)(q - p);
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return q;
}

/* ----------------------------------------------------------- accumulator */

typedef struct { ptdl_hit *a; int n, max; } acc;

static void acc_push(acc *c, const char *title, const char *link, const char *src,
                     long long size, int seeds, int peers)
{
    if (c->n >= c->max || !title || !link || !*link) return;
    char hash[41];
    if (btih_of(link, hash)) {
        for (int i = 0; i < c->n; i++) {
            char h2[41];
            if (btih_of(c->a[i].link, h2) && !strcmp(h2, hash)) {
                if (seeds > c->a[i].seeds) { c->a[i].seeds = seeds; c->a[i].peers = peers; }
                if (size > 0 && c->a[i].size == 0) c->a[i].size = size;
                return;                       /* already have this torrent */
            }
        }
    }
    ptdl_hit *h = &c->a[c->n];
    snprintf(h->title, sizeof h->title, "%s", title);
    snprintf(h->link, sizeof h->link, "%s", link);
    snprintf(h->source, sizeof h->source, "%s", src ? src : "");
    h->size = size < 0 ? 0 : size;
    h->seeds = seeds < 0 ? 0 : seeds;
    h->peers = peers < 0 ? 0 : peers;
    h->cloud[0] = 0;
    c->n++;
}

/* ------------------------------------------------------------- providers */

static void q_tcsv(const char *q, acc *c)
{
    char enc[256], url[512];
    url_encode(q, enc, sizeof enc);
    snprintf(url, sizeof url, "https://torrents-csv.com/service/search?q=%s&size=25", enc);
    char *body = NULL;
    if (http_body(url, &body) == 200 && body) {
        cJSON *root = cJSON_Parse(body);
        cJSON *arr = root ? cJSON_GetObjectItem(root, "torrents") : NULL;
        if (cJSON_IsArray(arr)) {
            cJSON *it;
            cJSON_ArrayForEach(it, arr) {
                const char *ih = j_str(it, "infohash");
                const char *nm = j_str(it, "name");
                if (!ih || !nm) continue;
                char mag[2048];
                build_magnet(ih, nm, mag, sizeof mag);
                acc_push(c, nm, mag, "Torrents-CSV", j_ll(it, "size_bytes"),
                         j_int(it, "seeders"), j_int(it, "leechers"));
            }
        }
        cJSON_Delete(root);
    }
    free(body);
}

static void q_tpb(const char *q, acc *c)
{
    char enc[256], url[512];
    url_encode(q, enc, sizeof enc);
    snprintf(url, sizeof url, "https://apibay.org/q.php?q=%s", enc);
    char *body = NULL;
    if (http_body(url, &body) == 200 && body) {
        cJSON *arr = cJSON_Parse(body);
        if (cJSON_IsArray(arr)) {
            cJSON *it;
            cJSON_ArrayForEach(it, arr) {
                const char *ih = j_str(it, "info_hash");
                const char *nm = j_str(it, "name");
                const char *id = j_str(it, "id");
                if (!ih || !nm) continue;
                if (id && !strcmp(id, "0")) continue;             /* apibay "no results" */
                if (!strcmp(nm, "No results returned")) continue;
                char mag[2048];
                build_magnet(ih, nm, mag, sizeof mag);
                acc_push(c, nm, mag, "The Pirate Bay", j_ll(it, "size"),
                         j_int(it, "seeders"), j_int(it, "leechers"));
            }
        }
        cJSON_Delete(arr);
    }
    free(body);
}

static void q_yts(const char *q, acc *c)
{
    static const char *hosts[] = { "https://yts.mx", "https://yts.gg", "https://yts.rs" };
    char enc[256], url[640];
    url_encode(q, enc, sizeof enc);
    for (size_t hi = 0; hi < sizeof(hosts) / sizeof(hosts[0]); hi++) {
        snprintf(url, sizeof url, "%s/api/v2/list_movies.json?query_term=%s&limit=20&sort_by=seeds",
                 hosts[hi], enc);
        char *body = NULL;
        int got = 0;
        if (http_body(url, &body) == 200 && body) {
            cJSON *root = cJSON_Parse(body);
            cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
            cJSON *movies = data ? cJSON_GetObjectItem(data, "movies") : NULL;
            if (cJSON_IsArray(movies)) {
                got = 1;
                cJSON *mv;
                cJSON_ArrayForEach(mv, movies) {
                    const char *title = j_str(mv, "title_long");
                    if (!title) title = j_str(mv, "title");
                    cJSON *tors = cJSON_GetObjectItem(mv, "torrents");
                    cJSON *t;
                    cJSON_ArrayForEach(t, tors) {
                        const char *hash = j_str(t, "hash");
                        if (!hash) continue;
                        const char *qual = j_str(t, "quality");
                        const char *typ = j_str(t, "type");
                        char name[320];
                        snprintf(name, sizeof name, "%s %s %s",
                                 title ? title : "", qual ? qual : "", typ ? typ : "");
                        char mag[2048];
                        build_magnet(hash, name, mag, sizeof mag);
                        acc_push(c, name, mag, "YTS", j_ll(t, "size_bytes"),
                                 j_int(t, "seeds"), j_int(t, "peers"));
                    }
                }
            }
            cJSON_Delete(root);
        }
        free(body);
        if (got) break;
    }
}

static void q_eztv(const char *q, acc *c)
{
    static const char *hosts[] = { "https://eztvx.to", "https://eztv.re", "https://eztv.wf" };
    char enc[256], url[640];
    url_encode(q, enc, sizeof enc);
    for (size_t hi = 0; hi < sizeof(hosts) / sizeof(hosts[0]); hi++) {
        snprintf(url, sizeof url, "%s/api/get-torrents?limit=30&keywords=%s", hosts[hi], enc);
        char *body = NULL;
        int got = 0;
        if (http_body(url, &body) == 200 && body) {
            cJSON *root = cJSON_Parse(body);
            cJSON *arr = root ? cJSON_GetObjectItem(root, "torrents") : NULL;
            if (cJSON_IsArray(arr)) {
                got = 1;
                cJSON *it;
                cJSON_ArrayForEach(it, arr) {
                    const char *title = j_str(it, "title");
                    const char *mag = j_str(it, "magnet_url");
                    if (!title || !mag) continue;
                    acc_push(c, title, mag, "EZTV", j_ll(it, "size_bytes"),
                             j_int(it, "seeds"), j_int(it, "peers"));
                }
            }
            cJSON_Delete(root);
        }
        free(body);
        if (got) break;
    }
}

/* NYAA has no JSON API; its RSS feed carries structured torznab-style fields. */
static void q_nyaa(const char *q, acc *c)
{
    static const char *hosts[] = { "https://nyaa.si", "https://nyaa.land" };
    char enc[256], url[640];
    url_encode(q, enc, sizeof enc);
    for (size_t hi = 0; hi < sizeof(hosts) / sizeof(hosts[0]); hi++) {
        snprintf(url, sizeof url, "%s/?page=rss&q=%s&s=seeders&o=desc", hosts[hi], enc);
        char *body = NULL;
        int got = 0;
        if (http_body(url, &body) == 200 && body) {
            const char *p = body;
            const char *item;
            while ((item = strstr(p, "<item>")) != NULL) {
                const char *end = strstr(item, "</item>");
                if (!end) break;
                char raw[320] = "", title[256] = "", ih[80] = "", sz[48] = "", se[16] = "0", le[16] = "0";
                if (find_between(item, end, "<title>", "</title>", raw, sizeof raw)) {
                    char *s = raw;
                    if (!strncmp(s, "<![CDATA[", 9)) { s += 9; char *e = strstr(s, "]]>"); if (e) *e = 0; }
                    snprintf(title, sizeof title, "%s", s);
                }
                find_between(item, end, "<nyaa:infoHash>", "</nyaa:infoHash>", ih, sizeof ih);
                find_between(item, end, "<nyaa:seeders>", "</nyaa:seeders>", se, sizeof se);
                find_between(item, end, "<nyaa:leechers>", "</nyaa:leechers>", le, sizeof le);
                find_between(item, end, "<nyaa:size>", "</nyaa:size>", sz, sizeof sz);
                if (ih[0]) {
                    char mag[2048];
                    build_magnet(ih, title, mag, sizeof mag);
                    acc_push(c, title[0] ? title : "(nyaa)", mag, "NYAA",
                             human_to_bytes(sz), atoi(se), atoi(le));
                    got = 1;
                }
                p = end + 7;
            }
        }
        free(body);
        if (got) break;
    }
}

/* ------------------------------------------------- Torznab (Prowlarr/Jackett/custom) */

static void parse_torznab(const char *body, const char *label, acc *c)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) return;
    cJSON *arr = cJSON_IsArray(root) ? root : cJSON_GetObjectItem(root, "Results");
    if (!cJSON_IsArray(arr)) arr = cJSON_GetObjectItem(root, "results");
    if (cJSON_IsArray(arr)) {
        static const char *tk[] = { "title", "Title" };
        static const char *mk[] = { "magnetUrl", "MagnetUri", "magnet", "Magnet" };
        static const char *dk[] = { "downloadUrl", "Link", "link", "guid" };
        static const char *hk[] = { "infoHash", "InfoHash" };
        static const char *sk[] = { "size", "Size" };
        static const char *ek[] = { "seeders", "Seeders" };
        static const char *pk[] = { "leechers", "Peers", "peers" };
        cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            const char *title = first_str(it, tk, 2);
            if (!title) continue;
            char built[2048];
            const char *link = first_str(it, mk, 4);
            if (!link) {
                const char *ih = first_str(it, hk, 2);
                if (ih) { build_magnet(ih, title, built, sizeof built); link = built; }
            }
            if (!link) link = first_str(it, dk, 4);
            if (!link) continue;
            acc_push(c, title, link, label, first_ll(it, sk, 2),
                     (int)first_ll(it, ek, 1), (int)first_ll(it, pk, 3));
        }
    }
    cJSON_Delete(root);
}

static void q_torznab(const char *base, const char *key, const char *label,
                      const char *q, acc *c, int jackett)
{
    char enc[256], url[1200], b[640];
    url_encode(q, enc, sizeof enc);
    snprintf(b, sizeof b, "%s", base);
    size_t L = strlen(b);
    while (L > 0 && b[L - 1] == '/') b[--L] = 0;
    if (jackett)
        snprintf(url, sizeof url, "%s/api/v2.0/indexers/all/results?apikey=%s&Query=%s",
                 b, key ? key : "", enc);
    else
        snprintf(url, sizeof url, "%s/api/v1/search?query=%s&type=search&apikey=%s",
                 b, enc, key ? key : "");
    char *body = NULL;
    if (http_body(url, &body) == 200 && body) parse_torznab(body, label, c);
    free(body);
}

/* A custom source is a Jackett/Torznab base, or a full URL template using
 * {q} (encoded query) and optionally {key}. The response is parsed as JSON. */
static void q_custom(const ptdl_custom *s, const char *q, acc *c)
{
    char enc[256];
    url_encode(q, enc, sizeof enc);
    if (strstr(s->url, "{q}")) {
        char url[1400];
        size_t o = 0;
        const char *p = s->url;
        while (*p && o + 1 < sizeof url) {
            if (!strncmp(p, "{q}", 3)) { o += (size_t)snprintf(url + o, sizeof url - o, "%s", enc); p += 3; }
            else if (!strncmp(p, "{key}", 5)) { o += (size_t)snprintf(url + o, sizeof url - o, "%s", s->key); p += 5; }
            else url[o++] = *p++;
        }
        url[o] = 0;
        char *body = NULL;
        if (http_body(url, &body) == 200 && body) parse_torznab(body, s->name, c);
        free(body);
    } else {
        q_torznab(s->url, s->key, s->name[0] ? s->name : "Custom", q, c, 1);
    }
}

/* -------------------------------------------------------------- dispatch */

static int cmp_seeds(const void *a, const void *b)
{
    const ptdl_hit *x = (const ptdl_hit *)a, *y = (const ptdl_hit *)b;
    return y->seeds - x->seeds;
}

int ptdl_sources_search(const char *query, const ptdl_srccfg *cfg, ptdl_hit *out, int max)
{
    if (!query || !*query || !cfg || !out || max <= 0) return 0;
    static int curl_ready = 0;
    if (!curl_ready) { curl_global_init(CURL_GLOBAL_DEFAULT); curl_ready = 1; }

    acc c = { out, 0, max };
    if (cfg->tcsv) q_tcsv(query, &c);
    if (cfg->tpb)  q_tpb(query, &c);
    if (cfg->yts)  q_yts(query, &c);
    if (cfg->eztv) q_eztv(query, &c);
    if (cfg->nyaa) q_nyaa(query, &c);
    if (cfg->prowlarr_on && cfg->prowlarr[0])
        q_torznab(cfg->prowlarr, cfg->prowlarr_key, "Prowlarr", query, &c, 0);
    if (cfg->jackett_on && cfg->jackett[0])
        q_torznab(cfg->jackett, cfg->jackett_key, "Jackett", query, &c, 1);
    for (int i = 0; i < cfg->custom_n && i < PTDL_CUSTOM_MAX; i++)
        if (cfg->custom[i].on && cfg->custom[i].url[0]) q_custom(&cfg->custom[i], query, &c);

    qsort(out, (size_t)c.n, sizeof(ptdl_hit), cmp_seeds);
    return c.n;
}
