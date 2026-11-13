/* ptdld - Torrent & DL's web panel (port 7777), PIN, settings and search.
 *
 * The panel lives in the background ELF, not in the app: phones and PCs add and follow downloads even with the app
 * closed. Every /api/ call needs the PIN shown on the PS5 (cookie "ptdlpin", or ?pin= in the QR's link).
 *   GET  /                 the panel (web/index.html, embedded at build time)
 *   GET  /api/state        the queue (direct links and torrents), settings, free space
 *   POST /api/add          url=<link or magnet>       magnets -> /data/torrent, the rest -> /data/download
 *   POST /api/torrent      body = a .torrent file (X-Filename header)
 *   POST /api/cmd          verb=pause|resume|cancel|remove|clear&id=<n or t<slot>>
 *   POST /api/settings     max_dl, max_tr, cap (kB/s, 0 = none), prowlarr, prowlarr_key, jackett, jackett_key
 *   GET  /api/search       q=<text>   (your Prowlarr and Jackett)
 * The app uses the control port (7778) for the same things: PIN, NEWPIN, SETTINGS, SET, SEARCH, ADD2, ADD2P. */
#include "pp_dl_engine.h"
#include "pp_bt_download.h"
#include <arpa/inet.h>
#include <curl/curl.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#ifndef PPDL_DIR
#define PPDL_DIR "/data/ptdl/ptdld"
#endif
#define WEB_PORT 7777
#define DIR_DL "/data/download"
#define DIR_TR "/data/torrent"

void ppdl_log(const char *fmt, ...);
int pp_mkdir_p(const char *path);
extern const unsigned char g_ptdl_html[];
extern const unsigned long g_ptdl_html_len;

/* ------------------------------------------------------------------ settings and PIN */
typedef struct { int max_dl, max_tr, cap; char prowlarr[256], prowlarr_key[96], jackett[256], jackett_key[96]; } ptdl_cfg;
static ptdl_cfg g_cfg = {3, 3, 0, "", "", "", ""};
static char g_pin[8] = "";
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

static void cfg_save(void)
{
    FILE *f = fopen(PPDL_DIR "/settings.txt", "wb");
    if (!f) return;
    fprintf(f, "max_dl=%d\nmax_tr=%d\ncap=%d\nprowlarr=%s\nprowlarr_key=%s\njackett=%s\njackett_key=%s\n", g_cfg.max_dl, g_cfg.max_tr,
            g_cfg.cap, g_cfg.prowlarr, g_cfg.prowlarr_key, g_cfg.jackett, g_cfg.jackett_key);
    fclose(f);
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void cfg_apply(void)
{
    pp_dl_set_max_active(g_cfg.max_dl);
    pp_dl_set_speed_cap(g_cfg.cap);
}
static void cfg_set(const char *k, const char *v)
{
    if (!strcmp(k, "max_dl")) g_cfg.max_dl = clampi(atoi(v), 1, 5);
    else if (!strcmp(k, "max_tr")) g_cfg.max_tr = clampi(atoi(v), 1, 3);   /* the torrent engine has 3 slots */
    else if (!strcmp(k, "cap")) g_cfg.cap = clampi(atoi(v), 0, 1000000);
    else if (!strcmp(k, "prowlarr")) snprintf(g_cfg.prowlarr, sizeof g_cfg.prowlarr, "%s", v);
    else if (!strcmp(k, "prowlarr_key")) snprintf(g_cfg.prowlarr_key, sizeof g_cfg.prowlarr_key, "%s", v);
    else if (!strcmp(k, "jackett")) snprintf(g_cfg.jackett, sizeof g_cfg.jackett, "%s", v);
    else if (!strcmp(k, "jackett_key")) snprintf(g_cfg.jackett_key, sizeof g_cfg.jackett_key, "%s", v);
}
static void cfg_load(void)
{
    FILE *f = fopen(PPDL_DIR "/settings.txt", "rb");
    if (f)
    {
        char line[400];
        while (fgets(line, sizeof line, f))
        {
            line[strcspn(line, "\r\n")] = 0;
            char *eq = strchr(line, '=');
            if (eq) { *eq = 0; cfg_set(line, eq + 1); }
        }
        fclose(f);
    }
    cfg_apply();
}
static void pin_new(void)
{
    extern uint32_t arc4random(void);
    snprintf(g_pin, sizeof g_pin, "%04u", (unsigned)(arc4random() % 10000u));
    FILE *f = fopen(PPDL_DIR "/pin.txt", "wb");
    if (f) { fputs(g_pin, f); fclose(f); }
    ppdl_log("web panel: new PIN");
}
static void pin_load(void)
{
    FILE *f = fopen(PPDL_DIR "/pin.txt", "rb");
    if (f) { if (!fgets(g_pin, sizeof g_pin, f)) g_pin[0] = 0; fclose(f); g_pin[strcspn(g_pin, "\r\n")] = 0; }
    if (strlen(g_pin) != 4) pin_new();
}
const char *ptdl_pin(void) { return g_pin; }
void ptdl_pin_new(void) { pthread_mutex_lock(&g_mx); pin_new(); pthread_mutex_unlock(&g_mx); }

/* ------------------------------------------------------------------ small helpers */
typedef struct { char *p; size_t n, cap; } sbuf;
static void sb_put(sbuf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) { size_t c = b->cap ? b->cap * 2 : 4096; while (c < b->n + n + 1) c *= 2; char *q = realloc(b->p, c); if (!q) return; b->p = q; b->cap = c; }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void sb_puts(sbuf *b, const char *s) { sb_put(b, s, strlen(s)); }
static void sb_printf(sbuf *b, const char *fmt, ...)
{
    char tmp[2048]; va_list ap; va_start(ap, fmt); int n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n > 0) sb_put(b, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}
static void sb_json_str(sbuf *b, const char *s)
{
    sb_puts(b, "\"");
    for (; s && *s; ++s)
    {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { char e[3] = {'\\', (char)c, 0}; sb_puts(b, e); }
        else if (c < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); sb_puts(b, e); }
        else sb_put(b, (const char *)&c, 1);
    }
    sb_puts(b, "\"");
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
/* the value of key=... in a query string or a form body, decoded */
static int form_get(const char *q, const char *key, char *out, size_t cap)
{
    const size_t kl = strlen(key);
    for (const char *p = q; p && *p;)
    {
        const char *amp = strchr(p, '&'); const size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len > kl && p[kl] == '=' && !strncmp(p, key, kl))
        {
            size_t o = 0;
            for (size_t i = kl + 1; i < len && o + 1 < cap; ++i)
            {
                if (p[i] == '+') out[o++] = ' ';
                else if (p[i] == '%' && i + 2 < len && hexv(p[i + 1]) >= 0 && hexv(p[i + 2]) >= 0) { out[o++] = (char)(hexv(p[i + 1]) * 16 + hexv(p[i + 2])); i += 2; }
                else out[o++] = p[i];
            }
            out[o] = 0; return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    if (cap) out[0] = 0;
    return 0;
}
static void urlenc(const char *s, char *out, size_t cap)
{
    static const char *hx = "0123456789ABCDEF"; size_t o = 0;
    for (; *s && o + 4 < cap; ++s)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hx[c >> 4]; out[o++] = hx[c & 15]; }
    }
    out[o] = 0;
}
static const char *dl_state(int st)
{   /* pp_dl_engine's states, as words */
    static const char *k[] = {"queued", "active", "paused", "done", "error", "canceled"};
    return st >= 0 && st < 6 ? k[st] : "unknown";
}

/* ------------------------------------------------------------------ adding: >= 1000 = a torrent slot (1000 + slot) */
int ptdl_add(const char *url, const char *label)
{
    if (!url || !*url) return -1;
    mkdir(DIR_DL, 0777); mkdir(DIR_TR, 0777);
    if (!strncasecmp(url, "magnet:", 7))
    {
        const int sl = pp_bt_dl_start_magnet(url, DIR_TR);
        ppdl_log("web: magnet -> slot %d", sl);
        return sl < 0 ? -1 : 1000 + sl;
    }
    const int id = pp_dl_add_ex(url, DIR_DL, NULL, label && *label ? label : "", "PHONE", 1);
    ppdl_log("web: link -> id %d", id);
    return id;
}

/* ------------------------------------------------------------------ the queue as JSON */
static void state_json(sbuf *b)
{
    static pp_dl_info items[64];
    const int n = pp_dl_list(items, 64);
    struct statvfs vs; long long free_b = statvfs("/data", &vs) == 0 ? (long long)vs.f_bavail * (long long)(vs.f_frsize ? vs.f_frsize : vs.f_bsize) : -1;
    sb_printf(b, "{\"pin_ok\":1,\"free\":%lld,\"settings\":{\"max_dl\":%d,\"max_tr\":%d,\"cap\":%d,\"prowlarr\":", free_b, g_cfg.max_dl, g_cfg.max_tr, g_cfg.cap);
    sb_json_str(b, g_cfg.prowlarr); sb_puts(b, ",\"jackett\":"); sb_json_str(b, g_cfg.jackett);
    sb_printf(b, ",\"prowlarr_key\":%d,\"jackett_key\":%d},\"items\":[", g_cfg.prowlarr_key[0] != 0, g_cfg.jackett_key[0] != 0);
    int first = 1;
    for (int i = 0; i < n; ++i)
    {
        sb_printf(b, "%s{\"id\":\"%d\",\"kind\":\"dl\",\"state\":\"%s\",\"have\":%ld,\"total\":%ld,\"kbps\":%.0f,\"label\":", first ? "" : ",", items[i].id,
                  dl_state(items[i].state), items[i].have, items[i].total, (double)items[i].kbps);
        sb_json_str(b, items[i].label[0] ? items[i].label : items[i].url); sb_puts(b, ",\"dest\":"); sb_json_str(b, items[i].dest);
        sb_puts(b, ",\"src\":"); sb_json_str(b, items[i].source); sb_puts(b, ",\"err\":"); sb_json_str(b, items[i].err); sb_puts(b, "}");
        first = 0;
    }
    for (int sl = 0; sl < 3; ++sl)
    {
        pp_bt_dl_status st; memset(&st, 0, sizeof st);
        if (pp_bt_dl_slot_status(sl, &st) != 0 || st.status == 0) continue;
        const char *s = st.paused ? "paused" : st.status == 5 ? "error" : st.status == 4 ? "seeding" : "active";
        sb_printf(b, "%s{\"id\":\"t%d\",\"kind\":\"bt\",\"state\":\"%s\",\"progress\":%d,\"peers\":%d,\"pieces\":%d,\"pieces_total\":%d,\"label\":", first ? "" : ",",
                  sl, s, st.progress, st.peers_connected, st.pieces_done, st.pieces_total);
        sb_json_str(b, st.name[0] ? st.name : "torrent"); sb_puts(b, ",\"dest\":"); sb_json_str(b, DIR_TR);
        sb_puts(b, ",\"err\":"); sb_json_str(b, st.error_msg); sb_puts(b, "}");
        first = 0;
    }
    sb_puts(b, "]}");
}

/* ------------------------------------------------------------------ search: your Prowlarr and Jackett */
typedef struct { char title[256], link[2048], source[64]; long long size; int seeds, peers; } ptdl_hit;
static size_t curl_sink(char *p, size_t s, size_t n, void *u) { sb_put((sbuf *)u, p, s * n); return s * n; }
static int http_get(const char *url, sbuf *out)
{
    CURL *c = curl_easy_init();
    if (!c) return -1;
    curl_easy_setopt(c, CURLOPT_URL, url); curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_sink); curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 25L); curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "TorrentDL/1.0");
    const CURLcode rc = curl_easy_perform(c); long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code); curl_easy_cleanup(c);
    return rc == CURLE_OK ? (int)code : -1;
}
/* a minimal JSON reader for the two answers: walks the objects of the array that holds the results */
static const char *skip_str(const char *p) { for (++p; *p && *p != '"'; ++p) if (*p == '\\' && p[1]) ++p; return *p ? p + 1 : p; }
static const char *obj_end(const char *p)
{
    int d = 0;
    for (; *p; ++p)
    {
        if (*p == '"') { p = skip_str(p) - 1; continue; }
        if (*p == '{' || *p == '[') ++d;
        else if ((*p == '}' || *p == ']') && --d == 0) return p + 1;
    }
    return p;
}
static int obj_field(const char *o, const char *e, const char *key, char *out, size_t cap)
{   /* the value of "key" in the object [o, e): a string (unescaped) or a number, at the object's top level */
    const size_t kl = strlen(key);
    int d = 0;
    for (const char *p = o; p < e; ++p)
    {
        if (*p == '{' || *p == '[') { ++d; continue; }
        if (*p == '}' || *p == ']') { --d; continue; }
        if (*p != '"') continue;
        const char *q = skip_str(p);
        if (d == 1 && (size_t)(q - p - 2) == kl && !strncmp(p + 1, key, kl))
        {
            while (q < e && (*q == ' ' || *q == ':')) ++q;
            size_t n = 0;
            if (*q == '"')
            {
                for (++q; q < e && *q != '"' && n + 1 < cap; ++q)
                {
                    if (*q == '\\' && q[1]) { ++q; out[n++] = *q == 'n' ? ' ' : *q == '/' ? '/' : *q; if (*q == 'u') { q += 4; n--; out[n++] = '?'; } }
                    else out[n++] = *q;
                }
            }
            else while (q < e && n + 1 < cap && (*q == '-' || *q == '.' || (*q >= '0' && *q <= '9'))) out[n++] = *q++;
            out[n] = 0;
            return 1;
        }
        p = q - 1;
    }
    if (cap) out[0] = 0;
    return 0;
}
static int parse_hits(const char *json, const char *arr_key, const char *k_title, const char *k_size, const char *k_seed, const char *k_peer,
                      const char *k_magnet, const char *k_link, const char *k_src, const char *src_default, ptdl_hit *out, int max)
{
    const char *p = json;
    if (arr_key) { const char *k = strstr(json, arr_key); if (!k) return 0; p = strchr(k, '['); if (!p) return 0; }
    else { while (*p && *p != '[') ++p; if (!*p) return 0; }
    int n = 0; ++p;
    while (*p && n < max)
    {
        while (*p && *p != '{' && *p != ']') ++p;
        if (*p != '{') break;
        const char *e = obj_end(p);
        ptdl_hit *h = &out[n]; char num[32];
        obj_field(p, e, k_title, h->title, sizeof h->title);
        obj_field(p, e, k_size, num, sizeof num); h->size = atoll(num);
        obj_field(p, e, k_seed, num, sizeof num); h->seeds = atoi(num);
        obj_field(p, e, k_peer, num, sizeof num); h->peers = atoi(num);
        if (!obj_field(p, e, k_magnet, h->link, sizeof h->link) || !h->link[0]) obj_field(p, e, k_link, h->link, sizeof h->link);
        if (!obj_field(p, e, k_src, h->source, sizeof h->source) || !h->source[0]) snprintf(h->source, sizeof h->source, "%s", src_default);
        if (h->title[0] && h->link[0]) ++n;
        p = e;
    }
    return n;
}
static int cmp_seeds(const void *a, const void *b) { return ((const ptdl_hit *)b)->seeds - ((const ptdl_hit *)a)->seeds; }
int ptdl_search(const char *q, ptdl_hit *out, int max)
{
    char enc[512]; urlenc(q, enc, sizeof enc);
    int n = 0;
    ptdl_cfg c; pthread_mutex_lock(&g_mx); c = g_cfg; pthread_mutex_unlock(&g_mx);
    if (c.prowlarr[0])
    {
        char url[1024]; snprintf(url, sizeof url, "%s/api/v1/search?query=%s&type=search&apikey=%s", c.prowlarr, enc, c.prowlarr_key);
        sbuf b = {0}; const int code = http_get(url, &b);
        if (code == 200 && b.p) n += parse_hits(b.p, NULL, "title", "size", "seeders", "leechers", "magnetUrl", "downloadUrl", "indexer", "Prowlarr", out + n, max - n);
        ppdl_log("search prowlarr: HTTP %d, %d results", code, n);
        free(b.p);
    }
    if (c.jackett[0] && n < max)
    {
        char url[1024]; snprintf(url, sizeof url, "%s/api/v2.0/indexers/all/results?apikey=%s&Query=%s", c.jackett, c.jackett_key, enc);
        sbuf b = {0}; const int code = http_get(url, &b); const int before = n;
        if (code == 200 && b.p) n += parse_hits(b.p, "\"Results\"", "Title", "Size", "Seeders", "Peers", "MagnetUri", "Link", "Tracker", "Jackett", out + n, max - n);
        ppdl_log("search jackett: HTTP %d, %d results", code, n - before);
        free(b.p);
    }
    qsort(out, (size_t)n, sizeof *out, cmp_seeds);
    return n;
}

/* ------------------------------------------------------------------ torrents: no more active than the setting */
static void *torrent_guard(void *arg)
{
    (void)arg;
    for (;;)
    {
        sleep(3);
        int active = 0;
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st; memset(&st, 0, sizeof st);
            if (pp_bt_dl_slot_status(sl, &st) != 0 || st.status == 0 || st.paused || st.status >= 4) continue;
            if (++active > g_cfg.max_tr) { pp_bt_dl_slot_pause(sl, 1); ppdl_log("torrents: slot %d paused (max %d at once)", sl, g_cfg.max_tr); }
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ the HTTP server */
static void send_all(int fd, const char *p, size_t n) { while (n) { const ssize_t w = send(fd, p, n, MSG_NOSIGNAL); if (w <= 0) return; p += w; n -= (size_t)w; } }
static void respond(int fd, int code, const char *type, const char *body, size_t len, const char *extra)
{
    char h[512];
    const int hn = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n",
                            code, code == 200 ? "OK" : code == 401 ? "Unauthorized" : code == 404 ? "Not Found" : "Bad Request", type, (unsigned long)len, extra ? extra : "");
    send_all(fd, h, (size_t)hn);
    if (len) send_all(fd, body, len);
}
static void json_reply(int fd, const char *s) { respond(fd, 200, "application/json", s, strlen(s), NULL); }

typedef struct { int fd; } conn;
static void *serve(void *arg)
{
    const int fd = ((conn *)arg)->fd; free(arg);
    char *req = malloc(65536); if (!req) { close(fd); return NULL; }
    size_t n = 0; char *hend = NULL;
    while (n < 65535 && !hend) { const ssize_t r = recv(fd, req + n, 65535 - n, 0); if (r <= 0) break; n += (size_t)r; req[n] = 0; hend = strstr(req, "\r\n\r\n"); }
    if (!hend) { free(req); close(fd); return NULL; }
    *hend = 0; char *body0 = hend + 4; const size_t got_body = n - (size_t)(body0 - req);
    char method[8] = "", target[2048] = "";
    sscanf(req, "%7s %2047s", method, target);
    char *query = strchr(target, '?'); if (query) *query++ = 0; else query = "";
    long clen = 0; const char *cl = strcasestr(req, "\r\nContent-Length:"); if (cl) clen = atol(cl + 17);
    if (clen < 0 || clen > 8 * 1024 * 1024) clen = 0;
    char *body = malloc((size_t)clen + 1); size_t bn = got_body < (size_t)clen ? got_body : (size_t)clen;
    if (body) { memcpy(body, body0, bn); while ((long)bn < clen) { const ssize_t r = recv(fd, body + bn, (size_t)clen - bn, 0); if (r <= 0) break; bn += (size_t)r; } body[bn] = 0; }
    /* the PIN: the cookie, or ?pin= (the QR's link sets the cookie) */
    char pin[16] = ""; const char *ck = strcasestr(req, "\r\nCookie:");
    if (ck) { const char *pp = strstr(ck, "ptdlpin="); if (pp) { sscanf(pp + 8, "%15[0-9]", pin); } }
    char qpin[16] = ""; form_get(query, "pin", qpin, sizeof qpin);
    const int ok = (pin[0] && !strcmp(pin, g_pin)) || (qpin[0] && !strcmp(qpin, g_pin));
    char setck[96] = ""; if (qpin[0] && ok) snprintf(setck, sizeof setck, "Set-Cookie: ptdlpin=%s; Path=/; Max-Age=31536000\r\n", g_pin);
    if (!strcmp(target, "/") || !strcmp(target, "/index.html"))
        respond(fd, 200, "text/html; charset=utf-8", (const char *)g_ptdl_html, g_ptdl_html_len, setck);
    else if (strncmp(target, "/api/", 5) != 0) respond(fd, 404, "text/plain", "not found\n", 10, NULL);
    else if (!strcmp(target, "/api/login") && !strcmp(method, "POST"))
    {
        char p[16]; form_get(body ? body : "", "pin", p, sizeof p);
        if (!strcmp(p, g_pin)) { char h[96]; snprintf(h, sizeof h, "Set-Cookie: ptdlpin=%s; Path=/; Max-Age=31536000\r\n", g_pin); respond(fd, 200, "application/json", "{\"ok\":1}", 8, h); }
        else respond(fd, 401, "application/json", "{\"ok\":0}", 8, NULL);
    }
    else if (!ok) respond(fd, 401, "application/json", "{\"pin_ok\":0}", 12, NULL);
    else if (!strcmp(target, "/api/state"))
    { sbuf b = {0}; state_json(&b); respond(fd, 200, "application/json", b.p ? b.p : "{}", b.p ? b.n : 2, setck); free(b.p); }
    else if (!strcmp(target, "/api/add") && !strcmp(method, "POST"))
    {
        char url[4096], label[256]; form_get(body ? body : "", "url", url, sizeof url); form_get(body ? body : "", "label", label, sizeof label);
        const int id = ptdl_add(url, label);
        char r[64]; snprintf(r, sizeof r, "{\"ok\":%d,\"id\":%d}", id >= 0, id); json_reply(fd, r);
    }
    else if (!strcmp(target, "/api/torrent") && !strcmp(method, "POST") && body && bn > 0)
    {
        char name[200] = "upload.torrent"; const char *xf = strcasestr(req, "\r\nX-Filename:");
        if (xf) { sscanf(xf + 13, " %199[^\r\n]", name); for (char *c = name; *c; ++c) if (*c == '/' || *c == '\\') *c = '_'; }
        char path[400]; pp_mkdir_p(PPDL_DIR "/incoming"); snprintf(path, sizeof path, PPDL_DIR "/incoming/%s", name);
        FILE *f = fopen(path, "wb"); int sl = -1;
        if (f) { fwrite(body, 1, bn, f); fclose(f); mkdir(DIR_TR, 0777); sl = pp_bt_dl_start_torrent_file(path, DIR_TR); }
        ppdl_log("web: .torrent %s -> slot %d", name, sl);
        char r[64]; snprintf(r, sizeof r, "{\"ok\":%d,\"slot\":%d}", sl >= 0, sl); json_reply(fd, r);
    }
    else if (!strcmp(target, "/api/cmd") && !strcmp(method, "POST"))
    {
        char verb[16], id[16]; form_get(body ? body : "", "verb", verb, sizeof verb); form_get(body ? body : "", "id", id, sizeof id);
        if (id[0] == 't')
        {
            const int sl = atoi(id + 1);
            if (!strcmp(verb, "pause")) pp_bt_dl_slot_pause(sl, 1);
            else if (!strcmp(verb, "resume")) pp_bt_dl_slot_pause(sl, 0);
            else if (!strcmp(verb, "cancel") || !strcmp(verb, "remove")) pp_bt_dl_slot_stop(sl);
        }
        else if (!strcmp(verb, "pause")) pp_dl_pause(atoi(id));
        else if (!strcmp(verb, "resume")) pp_dl_resume(atoi(id));
        else if (!strcmp(verb, "cancel")) pp_dl_cancel(atoi(id));
        else if (!strcmp(verb, "remove")) pp_dl_remove(atoi(id));
        else if (!strcmp(verb, "clear")) pp_dl_clear_finished();
        json_reply(fd, "{\"ok\":1}");
    }
    else if (!strcmp(target, "/api/settings") && !strcmp(method, "POST"))
    {
        static const char *keys[] = {"max_dl", "max_tr", "cap", "prowlarr", "prowlarr_key", "jackett", "jackett_key"};
        pthread_mutex_lock(&g_mx);
        for (int i = 0; i < 7; ++i) { char v[300]; if (form_get(body ? body : "", keys[i], v, sizeof v)) cfg_set(keys[i], v); }
        cfg_save(); cfg_apply(); pthread_mutex_unlock(&g_mx);
        json_reply(fd, "{\"ok\":1}");
    }
    else if (!strcmp(target, "/api/search"))
    {
        char q[300]; form_get(query, "q", q, sizeof q);
        static ptdl_hit hits[80]; static pthread_mutex_t smx = PTHREAD_MUTEX_INITIALIZER;
        pthread_mutex_lock(&smx);
        const int nh = q[0] ? ptdl_search(q, hits, 80) : 0;
        sbuf b = {0}; sb_printf(&b, "{\"ok\":1,\"configured\":%d,\"results\":[", g_cfg.prowlarr[0] || g_cfg.jackett[0]);
        for (int i = 0; i < nh; ++i)
        {
            sb_printf(&b, "%s{\"size\":%lld,\"seeds\":%d,\"peers\":%d,\"title\":", i ? "," : "", hits[i].size, hits[i].seeds, hits[i].peers);
            sb_json_str(&b, hits[i].title); sb_puts(&b, ",\"link\":"); sb_json_str(&b, hits[i].link); sb_puts(&b, ",\"source\":"); sb_json_str(&b, hits[i].source); sb_puts(&b, "}");
        }
        sb_puts(&b, "]}");
        pthread_mutex_unlock(&smx);
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
    }
    else respond(fd, 404, "application/json", "{\"ok\":0}", 8, NULL);
    free(body); free(req); close(fd);
    return NULL;
}
static void *web_main(void *arg)
{
    (void)arg;
    const int ls = socket(AF_INET, SOCK_STREAM, 0); const int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(WEB_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 16) != 0) { ppdl_log("web panel: port %d not available (errno %d)", WEB_PORT, errno); return NULL; }
    ppdl_log("web panel on port %d", WEB_PORT);
    for (;;)
    {
        const int fd = accept(ls, NULL, NULL);
        if (fd < 0) { usleep(100000); continue; }
        conn *c = malloc(sizeof *c); if (!c) { close(fd); continue; }
        c->fd = fd; pthread_t t;
        if (pthread_create(&t, NULL, serve, c) == 0) pthread_detach(t); else { close(fd); free(c); }
    }
    return NULL;
}
void ptdl_web_start(void)
{
    pp_mkdir_p(PPDL_DIR); mkdir(DIR_DL, 0777); mkdir(DIR_TR, 0777);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    cfg_load(); pin_load();
    pthread_t t;
    if (pthread_create(&t, NULL, web_main, NULL) == 0) pthread_detach(t);
    if (pthread_create(&t, NULL, torrent_guard, NULL) == 0) pthread_detach(t);
}

/* ------------------------------------------------------------------ the control port's extra commands (for the app) */
int ptdl_control(int fd, const char *line, void (*reply)(int, const char *))
{
    char out[1024];
    if (!strcmp(line, "PIN")) { snprintf(out, sizeof out, "%s\n", g_pin); reply(fd, out); return 1; }
    if (!strcmp(line, "NEWPIN")) { ptdl_pin_new(); snprintf(out, sizeof out, "%s\n", g_pin); reply(fd, out); return 1; }
    if (!strcmp(line, "SETTINGS"))
    {
        snprintf(out, sizeof out, "%d\t%d\t%d\t%s\t%s\t%d\t%d\n", g_cfg.max_dl, g_cfg.max_tr, g_cfg.cap, g_cfg.prowlarr, g_cfg.jackett,
                 g_cfg.prowlarr_key[0] != 0, g_cfg.jackett_key[0] != 0);
        reply(fd, out); return 1;
    }
    if (!strncmp(line, "SET\t", 4))
    {   /* SET\t<key>\t<value> */
        char k[32] = "", v[300] = ""; sscanf(line + 4, "%31[^\t]\t%299[^\n]", k, v);
        pthread_mutex_lock(&g_mx); cfg_set(k, v); cfg_save(); cfg_apply(); pthread_mutex_unlock(&g_mx);
        reply(fd, "OK\n"); return 1;
    }
    if (!strncmp(line, "ADD2P\t", 6))
    {   /* added paused: "Later" in the app's search */
        const int id = ptdl_add(line + 6, "");
        if (id >= 1000) pp_bt_dl_slot_pause(id - 1000, 1); else if (id >= 0) pp_dl_pause(id);
        snprintf(out, sizeof out, id >= 0 ? "OK %d\n" : "ERR\n", id); reply(fd, out); return 1;
    }
    if (!strncmp(line, "ADD2\t", 5)) { const int id = ptdl_add(line + 5, ""); snprintf(out, sizeof out, id >= 0 ? "OK %d\n" : "ERR\n", id); reply(fd, out); return 1; }
    if (!strncmp(line, "SEARCH\t", 7))
    {   /* one line per result: size \t seeds \t peers \t source \t title \t link, then "." */
        static ptdl_hit hits[60];
        const int nh = ptdl_search(line + 7, hits, 60);
        for (int i = 0; i < nh; ++i)
        {
            for (char *c = hits[i].title; *c; ++c) if (*c == '\t' || *c == '\n') *c = ' ';
            char row[2600]; snprintf(row, sizeof row, "%lld\t%d\t%d\t%s\t%s\t%s\n", hits[i].size, hits[i].seeds, hits[i].peers, hits[i].source, hits[i].title, hits[i].link);
            reply(fd, row);
        }
        reply(fd, ".\n"); return 1;
    }
    return 0;
}
