/* ppweb — PS Play's browser engine bridge (replaces Northstar's ns_bridge.c).
 *
 * Fase 1: implements every nsb_* the UI calls, ABI-identical to psplay/ns_bridge.h, so the whole browser UI (tabs,
 * bookmarks, downloads, find, QR) keeps working while the engine behind it is rebuilt. The engine thread fetches the
 * page over HTTP(S) via PS Play's net layer (pp_http.h) and rasters a readable Chrome-dark fallback (title + url + the
 * page's extracted text) into the RGBA frame nsb_frame_lock returns. Full HTML/CSS layout and the QuickJS DOM are Fase 2
 * (litehtml + the DOM bridge); until then the browser opens and is navigable but does not lay out complex sites.
 *
 * The RGBA surface is what PS Play uploads as an OpenGL texture (no Vulkan: the app renders in OpenGL). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <math.h>
#include <ctype.h>
#include <strings.h>
#include <sys/stat.h>

#include "pp_http.h"   /* pp_http_request: PS Play's own TLS, then libcurl */

/* the litehtml container (ppweb_container.cpp) */
void ppweb_container_init(const char *font_path);
const char *ppapp_base(void);   /* app_paths.c: where the embedded assets are unpacked */
void ppweb_render(const char *html, const char *base_url, unsigned char *rgba, int w, int h, const char *master_css);
int  ppweb_doc_height(void);
int  ppweb_link_at(int x, int y, char *out, int cap);  /* the href under a point, or 0 */
int  ppweb_click(int x, int y, char *out, int cap);    /* click; returns an href if an anchor was hit */
int  ppweb_hover(int x, int y, char *out, int cap);    /* b48: the href under the point (no click) */
void ppweb_paint_scrolled(unsigned char *rgba, int w, int h, int scroll);
int  ppweb_next_image(char *url, int cap);
typedef int (*ppweb_fetch_fn)(const char *url, char **body, int *len);
void ppweb_set_fetch(ppweb_fetch_fn fn);
void ppweb_dom_set_fetch(ppweb_fetch_fn fn);
void ppweb_dom_set_location(const char *url);
int  ppweb_dom_tick(double now_ms);
int  ppweb_dom_has_timers(void);
void ppweb_relayout(unsigned char *rgba, int w, int h, int scroll);
int  ppweb_focus(char *value, int cap);
int  ppweb_fill(const char *text, int submit, char *nav, int cap, char *post_body, int pcap);
int  ppweb_take_dirty(void);
int  ppweb_key(const char *key);
int  ppweb_take_media(char *url, int cap);
typedef int (*ppweb_ck_get_fn)(const char *url, char *out, int cap);
typedef void (*ppweb_ck_set_fn)(const char *url, const char *cookie);
void ppweb_dom_set_cookie_fns(ppweb_ck_get_fn g, ppweb_ck_set_fn s);
void ppweb_feed_image(const char *url, const unsigned char *bytes, int len);
static int g_doc_h = 0;          /* full laid-out page height */
static int g_scroll = 0;         /* current scroll offset (px) */
static char *g_html = NULL;      /* the page source (any size; b47 opt: was a 1 MB buffer that cut big pages) */
static void set_html(const char *src, size_t n) { char *p = (char *)malloc(n + 1); if (!p) return; memcpy(p, src, n); p[n] = 0; free(g_html); g_html = p; }

#ifndef PPWEB_W
/* b51: the layout width / height follow the UI's viewport (the zoom: 1920 at 100%, 1536 at 125%, 1280 at 150%) -
   the page reflows like a browser's zoom; the frame buffer is allocated for the largest */
#define PPWEB_MAXW 1920
#define PPWEB_MAXH 1080
static int g_lw = 1280, g_lh = 1024;
static volatile int g_want_lw = 1280, g_want_lh = 1024;
#define PPWEB_W (g_lw)
#define PPWEB_H (g_lh)
#endif

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *g_rgba = NULL;        /* PPWEB_W*PPWEB_H*4 - the FRONT buffer the UI reads (guarded by g_mx) */
static unsigned char *g_back = NULL;        /* b51: the BACK buffer the engine draws into without holding g_mx */
static unsigned g_back_seq = 0;             /* bumped by the engine; published to g_seq at swap time */
static unsigned g_seq = 0;                  /* the published frame sequence the UI compares against */
/* publish the back buffer to the front under a brief lock (the long layout ran lock-free). g_eng_holds_mx lets the
 * engine thread call this while it already holds g_mx (ev_run's event loop) without re-locking (that would deadlock). */
static __thread int g_eng_holds_mx = 0;
static void publish_frame(void) {
    const int held = g_eng_holds_mx;
    if (!held) pthread_mutex_lock(&g_mx);
    unsigned char *t = g_rgba; g_rgba = g_back; g_back = t;   /* swap: the UI now reads what we just drew */
    g_seq = ++g_back_seq;
    if (!held) pthread_mutex_unlock(&g_mx);
}
static int g_vw = 1280, g_vh = 1024;
static char *g_local_html; static size_t g_local_len;   /* b52: nsb_show_html page (guarded by g_job_mx) */
/* b52: WebKit test mode - frames from the console's WebKit (wk_probe.c) shown at the display's full resolution, and the
   browser's input forwarded to it. Off = the normal engine. */
typedef struct nsb_ext_ops { void (*open)(const char *url); void (*click)(int x, int y); void (*move)(int x, int y);
                             void (*scroll)(int dx, int dy); void (*back)(void); void (*reload)(void); } nsb_ext_ops;
static const nsb_ext_ops *volatile g_ext;
static unsigned char *g_ext_px; static size_t g_ext_cap; static int g_ext_w, g_ext_h; static float g_ext_dpr = 1.0f; static unsigned g_ext_seq;
void nsb_ext_set(const nsb_ext_ops *ops) { pthread_mutex_lock(&g_mx); g_ext = ops; ++g_seq; ++g_ext_seq; pthread_mutex_unlock(&g_mx); }

/* b60: expose the current browser URL so WebKit can replay it on takeover */
/* b62: WebKit is started ONLY from the browser menu (Options > WebKit). b60 started it on the first nsb_open: the
   WebKit start-up is not finished (WKRunLoopInitializeMain hangs ~14 s, then the system kills PS Play), so every
   browser open killed the app. */
void nsb_webkit_ensure(void) { }
static int ext_on(void) { return g_ext != NULL && g_ext_px != NULL; }
/* argb = Cairo ARGB32 (bytes B,G,R,A) -> the RGBA the browser texture takes */
void nsb_ext_frame(const unsigned char *argb, int w, int h, float dpr) {
    const size_t need = (size_t)w * h * 4;
    pthread_mutex_lock(&g_mx);
    if (need > g_ext_cap) { unsigned char *n = (unsigned char *)realloc(g_ext_px, need); if (!n) { pthread_mutex_unlock(&g_mx); return; } g_ext_px = n; g_ext_cap = need; }
    const uint32_t *src = (const uint32_t *)argb; uint32_t *dst = (uint32_t *)g_ext_px;
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) { const uint32_t v = src[i]; dst[i] = 0xff000000u | (v & 0x0000ff00u) | ((v >> 16) & 0xffu) | ((v & 0xffu) << 16); }
    g_ext_w = w; g_ext_h = h; g_ext_dpr = dpr > 0.5f ? dpr : 1.0f; ++g_ext_seq;
    pthread_mutex_unlock(&g_mx);
}
void nsb_css_viewport(int *w, int *h) { if (w) *w = g_vw; if (h) *h = g_vh; }
float nsb_frame_dpr(void) { return ext_on() ? g_ext_dpr : 1.0f; }
static char g_url[2048] = "", g_title[512] = "";
void nsb_current_url(char *buf, int cap) { if (buf && cap > 0) { pthread_mutex_lock(&g_mx); snprintf(buf, (size_t)cap, "%s", g_url); pthread_mutex_unlock(&g_mx); } } /* b60 */
static int g_loading = 0, g_desktop = 0, g_ready = 0;
/* b86: set the address bar URL and loading state from the WebKit helper (called from wk_helper.c) */
void nsb_ext_set_url(const char *url, int loading) {
    pthread_mutex_lock(&g_mx);
    if (url && *url) snprintf(g_url, sizeof g_url, "%s", url);
    g_loading = loading;
    pthread_mutex_unlock(&g_mx);
}
/* (b47 opt: the old 64 KB text-fallback buffer is gone) */

/* --- a minimal RGBA canvas (Fase 2 replaces this with litehtml's raster) --- */
static void fill(unsigned char *p, int w, int h, uint32_t argb) {
    unsigned char a = argb >> 24, r = argb >> 16, g = argb >> 8, b = argb;
    for (int i = 0; i < w * h; i++) { p[i*4] = r; p[i*4+1] = g; p[i*4+2] = b; p[i*4+3] = a ? a : 255; }
}
/* extract visible text from HTML: drop tags and scripts/styles (very rough, Fase 1 readability) */
static void extract_text(const char *html, char *out, size_t cap) __attribute__((unused));
static void extract_text(const char *html, char *out, size_t cap) {
    size_t o = 0; int in_tag = 0, skip = 0;
    for (const char *p = html; *p && o + 2 < cap; p++) {
        if (!strncasecmp(p, "<script", 7) || !strncasecmp(p, "<style", 6)) skip = 1;
        if (skip) { if (*p == '>' && (!strncasecmp(p-8, "/script", 7) || !strncasecmp(p-7, "/style", 6))) skip = 0; continue; }
        if (*p == '<') { in_tag = 1; if (o && out[o-1] != ' ' && out[o-1] != '\n') out[o++] = '\n'; continue; }
        if (*p == '>') { in_tag = 0; continue; }
        if (in_tag) continue;
        if ((unsigned char)*p < 32 && *p != '\n') continue;
        out[o++] = *p;
    }
    out[o] = 0;
}
static void render_fallback(void) __attribute__((unused));
static void render_fallback(void) {
    if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
    fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124);   /* Chrome-dark page background */
    publish_frame();
}

/* --- the engine thread: one job (open url) at a time --- */
static pthread_t g_th;
static pthread_mutex_t g_job_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_job_cv = PTHREAD_COND_INITIALIZER;
static char g_job_url[2048] = "";
static int g_job_pending = 0, g_run = 1;

#include <time.h>
/* ---- Fase 5: a cookie jar (per host, in memory + /data/ps_play/browser/cookies.txt): Set-Cookie in, Cookie: out ---- */
#define PPWEB_MAXCK 512
struct ppck { char host[128]; char name[96]; char value[1024]; };
static struct ppck g_ck[PPWEB_MAXCK];
static int g_nck = 0, g_ck_loaded = 0;
static pthread_mutex_t g_ck_mx = PTHREAD_MUTEX_INITIALIZER;
static void host_of(const char *url, char *out, int cap) {
    const char *p = strstr(url, "://"); p = p ? p + 3 : url;
    int i = 0; while (p[i] && p[i] != '/' && p[i] != ':' && p[i] != '?' && i < cap - 1) { out[i] = (char)tolower((unsigned char)p[i]); i++; }
    out[i] = 0;
}
static int host_match(const char *host, const char *ckhost) {   /* exact, or a parent domain (".example.com") */
    size_t hl = strlen(host), cl = strlen(ckhost);
    if (!strcmp(host, ckhost)) return 1;
    if (cl && ckhost[0] == '.') { if (hl >= cl && !strcmp(host + hl - cl, ckhost)) return 1; if (!strcmp(host, ckhost + 1)) return 1; }
    return 0;
}
static void ck_save(void) {
    mkdir("/data/ps_play/browser", 0777);
    FILE *f = fopen("/data/ps_play/browser/cookies.txt", "wb");
    if (!f) return;
    for (int i = 0; i < g_nck; i++) fprintf(f, "%s\t%s\t%s\n", g_ck[i].host, g_ck[i].name, g_ck[i].value);
    fclose(f);
}
static void ck_load(void) {
    if (g_ck_loaded) return;
    g_ck_loaded = 1;
    FILE *f = fopen("/data/ps_play/browser/cookies.txt", "rb");
    if (!f) return;
    char ln[1400];
    while (g_nck < PPWEB_MAXCK && fgets(ln, sizeof ln, f)) {
        char *a = strchr(ln, '\t'); if (!a) continue; *a++ = 0;
        char *b = strchr(a, '\t'); if (!b) continue; *b++ = 0;
        b[strcspn(b, "\r\n")] = 0;
        snprintf(g_ck[g_nck].host, sizeof g_ck[0].host, "%s", ln); snprintf(g_ck[g_nck].name, sizeof g_ck[0].name, "%s", a); snprintf(g_ck[g_nck].value, sizeof g_ck[0].value, "%s", b);
        g_nck++;
    }
    fclose(f);
}
/* "name=value; Path=/; Domain=.x.com; ..." for this url */
static void ck_set(const char *url, const char *setc) {
    char host[128]; host_of(url, host, sizeof host);
    char nm[96] = "", val[1024] = "", dom[128] = "";
    const char *eq = strchr(setc, '='), *semi = strchr(setc, ';');
    if (!eq || (semi && eq > semi)) return;
    snprintf(nm, sizeof nm, "%.*s", (int)(eq - setc), setc);
    snprintf(val, sizeof val, "%.*s", semi ? (int)(semi - eq - 1) : (int)strlen(eq + 1), eq + 1);
    while (nm[0] == ' ') memmove(nm, nm + 1, strlen(nm));
    const char *d = semi ? strcasestr(semi, "domain=") : NULL;
    if (d) { d += 7; int i = 0; while (d[i] && d[i] != ';' && i < 126) { dom[i] = (char)tolower((unsigned char)d[i]); i++; } dom[i] = 0; if (dom[0] && dom[0] != '.') { memmove(dom + 1, dom, strlen(dom) + 1); dom[0] = '.'; } }
    const int expired = semi && (strcasestr(semi, "max-age=0") || strcasestr(semi, "expires=thu, 01 jan 1970"));
    pthread_mutex_lock(&g_ck_mx);
    ck_load();
    const char *h = dom[0] ? dom : host;
    int k = -1;
    for (int i = 0; i < g_nck; i++) if (!strcmp(g_ck[i].host, h) && !strcmp(g_ck[i].name, nm)) { k = i; break; }
    if (expired) { if (k >= 0) { g_ck[k] = g_ck[--g_nck]; ck_save(); } pthread_mutex_unlock(&g_ck_mx); return; }
    if (k < 0) { if (g_nck >= PPWEB_MAXCK) { pthread_mutex_unlock(&g_ck_mx); return; } k = g_nck++; }
    snprintf(g_ck[k].host, sizeof g_ck[0].host, "%s", h); snprintf(g_ck[k].name, sizeof g_ck[0].name, "%s", nm); snprintf(g_ck[k].value, sizeof g_ck[0].value, "%s", val);
    ck_save();
    pthread_mutex_unlock(&g_ck_mx);
}
static int ck_get(const char *url, char *out, int cap) {   /* "a=1; b=2" for this url */
    char host[128]; host_of(url, host, sizeof host);
    int o = 0;
    if (cap) out[0] = 0;
    pthread_mutex_lock(&g_ck_mx);
    ck_load();
    for (int i = 0; i < g_nck && o < cap - 4; i++)
        if (host_match(host, g_ck[i].host)) o += snprintf(out + o, cap - o, "%s%s=%s", o ? "; " : "", g_ck[i].name, g_ck[i].value);
    pthread_mutex_unlock(&g_ck_mx);
    return o;
}
static void ck_from_headers(const char *url, const char *hdrs, size_t n) {   /* every Set-Cookie of a response */
    if (!hdrs) return;
    const char *p = hdrs, *end = hdrs + n;
    while (p < end) {
        const char *nl = memchr(p, '\n', end - p); if (!nl) nl = end;
        if (nl - p > 11 && !strncasecmp(p, "set-cookie:", 11)) { char c[1400]; const char *v = p + 11; while (*v == ' ') v++; snprintf(c, sizeof c, "%.*s", (int)(nl - v), v); c[strcspn(c, "\r")] = 0; ck_set(url, c); }
        p = nl + 1;
    }
}
/* one request with the jar: Cookie: out, Set-Cookie: in, the final url after redirects in *final */
static int jar_request(const char *method, const char *url, const char *body, pp_http_response *r, char *err, int errsz, char *final, int fsz) {
    char ck[4096], hdr[4300] = "";
    if (ck_get(url, ck, sizeof ck) > 0) snprintf(hdr, sizeof hdr, "Cookie: %s\r\n", ck);
    if (body) strncat(hdr, "Content-Type: application/x-www-form-urlencoded\r\n", sizeof hdr - strlen(hdr) - 1);
    const int ok = pp_http_request_ex(method, url, hdr[0] ? hdr : NULL, body, r, err, (size_t)errsz, final, (size_t)fsz);
    if (ok == 1) ck_from_headers(final && final[0] ? final : url, r->headers, r->headers_len);
    return ok;
}
/* Fase 6: fetch() / XMLHttpRequest with a method, a body and headers; status and body back (body malloc'd) */
static int bridge_request(const char *method, const char *url, const char *body, const char *headers, int *status, char **out, int *len) {
    pp_http_response r; memset(&r, 0, sizeof r); char e[64] = {0}, fin[2048] = "";
    char ck[4096], hdr[8192] = "";
    if (ck_get(url, ck, sizeof ck) > 0) snprintf(hdr, sizeof hdr, "Cookie: %s\r\n", ck);
    if (headers && headers[0]) strncat(hdr, headers, sizeof hdr - strlen(hdr) - 1);
    *status = 0; *out = NULL; *len = 0;
    if (pp_http_request_ex(method && method[0] ? method : "GET", url, hdr[0] ? hdr : NULL, body && body[0] ? body : NULL, &r, e, sizeof e, fin, sizeof fin) == 1) {
        ck_from_headers(fin[0] ? fin : url, r.headers, r.headers_len);
        *status = r.status;
        if (r.body) { *out = (char *)malloc(r.body_len + 1); if (*out) { memcpy(*out, r.body, r.body_len); (*out)[r.body_len] = 0; *len = (int)r.body_len; } }
    }
    pp_http_response_free(&r);
    return *status > 0;
}
typedef int (*ppweb_req_fn)(const char *, const char *, const char *, const char *, int *, char **, int *);
void ppweb_dom_set_request(ppweb_req_fn fn);
/* ---- Fase 7: a disk cache for the static parts of pages (scripts, CSS, images, fonts) ----
 * /data/ps_play/browser/cache/<fnv64>.bin = "<expires unix>\n" + body. The lifetime is the response's
 * Cache-Control max-age (no-store / private / no-cache = not kept); a static file without one keeps a day. 150 MB at
 * most: past that the oldest files go, until it is under 120 MB. Pages themselves (HTML) are never cached. */
#include <dirent.h>
#include <unistd.h>
#define PPWEB_CACHE_DIR "/data/ps_play/browser/cache"
static pthread_mutex_t g_cache_mx = PTHREAD_MUTEX_INITIALIZER;
static int g_cache_writes = 0;
static void cache_path(const char *url, char *out, int cap) {
    unsigned long long h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    snprintf(out, cap, PPWEB_CACHE_DIR "/%016llx.bin", h);
}
static int cache_static_url(const char *url) {
    const char *q = strchr(url, '?');
    size_t n = q ? (size_t)(q - url) : strlen(url);
    static const char *ext[] = {".js", ".css", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg", ".woff", ".ttf", ".otf", ".ico", NULL};
    for (int i = 0; ext[i]; i++) { size_t e = strlen(ext[i]); if (n > e && !strncasecmp(url + n - e, ext[i], e)) return 1; }
    return 0;
}
static int cache_get(const char *url, char **body, int *len) {
    char path[300]; cache_path(url, path, sizeof path);
    pthread_mutex_lock(&g_cache_mx);
    FILE *f = fopen(path, "rb");
    int ok = 0;
    if (f) {
        char head[32] = "";
        if (fgets(head, sizeof head, f) && strtoll(head, NULL, 10) > (long long)time(NULL)) {
            long start = ftell(f); fseek(f, 0, SEEK_END); long n = ftell(f) - start; fseek(f, start, SEEK_SET);
            if (n > 0 && (*body = (char *)malloc((size_t)n + 1)) != NULL && fread(*body, 1, (size_t)n, f) == (size_t)n) { (*body)[n] = 0; *len = (int)n; ok = 1; }
            else if (*body) { free(*body); *body = NULL; }
        }
        fclose(f);
        if (!ok) unlink(path);   /* expired or broken */
    }
    pthread_mutex_unlock(&g_cache_mx);
    return ok;
}
static void cache_trim(void) {   /* the oldest files go until the folder is under 120 MB (called every 50 writes) */
    DIR *d = opendir(PPWEB_CACHE_DIR);
    if (!d) return;
    struct ent { char name[40]; long long t, sz; } *v = NULL; int n = 0, cap = 0; long long total = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[320]; snprintf(p, sizeof p, PPWEB_CACHE_DIR "/%s", e->d_name);
        struct stat st; if (stat(p, &st) != 0) continue;
        if (n == cap) { cap = cap ? cap * 2 : 256; struct ent *nv = (struct ent *)realloc(v, sizeof(*v) * cap); if (!nv) break; v = nv; }
        snprintf(v[n].name, sizeof v[n].name, "%s", e->d_name); v[n].t = st.st_mtime; v[n].sz = st.st_size; total += st.st_size; n++;
    }
    closedir(d);
    if (total > 150LL << 20) {
        for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (v[j].t < v[i].t) { struct ent t = v[i]; v[i] = v[j]; v[j] = t; }
        for (int i = 0; i < n && total > 120LL << 20; i++) { char p[320]; snprintf(p, sizeof p, PPWEB_CACHE_DIR "/%s", v[i].name); if (unlink(p) == 0) total -= v[i].sz; }
    }
    free(v);
}
static void cache_put(const char *url, const char *hdrs, size_t hlen, const char *body, size_t len) {
    long long ttl = -1;
    if (hdrs) {   /* Cache-Control */
        const char *cc = NULL;
        for (const char *p = hdrs; p && p < hdrs + hlen; ) { const char *nl = memchr(p, '\n', hdrs + hlen - p); if (!strncasecmp(p, "cache-control:", 14)) { cc = p + 14; break; } p = nl ? nl + 1 : NULL; }
        if (cc) {
            char v[256]; int i = 0; while (cc[i] && cc[i] != '\r' && cc[i] != '\n' && i < 255) { v[i] = (char)tolower((unsigned char)cc[i]); i++; } v[i] = 0;
            if (strstr(v, "no-store") || strstr(v, "no-cache") || strstr(v, "private")) return;
            const char *ma = strstr(v, "max-age="); if (ma) ttl = strtoll(ma + 8, NULL, 10);
        }
    }
    if (ttl < 0) ttl = cache_static_url(url) ? 86400 : 0;
    if (ttl <= 0 || len == 0 || len > (16u << 20)) return;
    char path[300]; cache_path(url, path, sizeof path);
    pthread_mutex_lock(&g_cache_mx);
    mkdir("/data/ps_play/browser", 0777); mkdir(PPWEB_CACHE_DIR, 0777);
    char tmp[320]; snprintf(tmp, sizeof tmp, "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        fprintf(f, "%lld\n", (long long)time(NULL) + ttl);
        const int ok = fwrite(body, 1, len, f) == len;
        if (fclose(f) == 0 && ok) rename(tmp, path); else unlink(tmp);
    }
    if (++g_cache_writes % 50 == 0) cache_trim();
    pthread_mutex_unlock(&g_cache_mx);
}
/* Fase 4: PS Play's http client as the engine's loader (scripts, @import, fetch()); body malloc'd */
static int bridge_fetch_net(const char *url, char **body, int *len);
static int pre_take(const char *url, char **body, int *len);   /* b47 opt: the per-page prefetch map (below) */
static int bridge_fetch(const char *url, char **body, int *len) {
    if (pre_take(url, body, len)) return 1;    /* b47 opt: prefetched in parallel for this page */
    return bridge_fetch_net(url, body, len);
}
static int bridge_fetch_net(const char *url, char **body, int *len) {
    if (cache_get(url, body, len)) return 1;   /* Fase 7: from the disk cache */
    pp_http_response r; memset(&r, 0, sizeof r); char e[64] = {0};
    int ok = 0;
    char fin[2048] = "";
    if (jar_request("GET", url, NULL, &r, e, sizeof e, fin, sizeof fin) == 1 && r.body && r.status >= 200 && r.status < 400) {
        if (r.status == 200) cache_put(url, r.headers, r.headers_len, r.body, r.body_len);   /* Fase 7 */
        *body = (char *)malloc(r.body_len + 1);
        if (*body) { memcpy(*body, r.body, r.body_len); (*body)[r.body_len] = 0; *len = (int)r.body_len; ok = 1; }
    }
    pp_http_response_free(&r);
    return ok;
}
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }
/* b52: the Gamepad API - the UI's controller state (standard mapping: 17 buttons 0..1, 4 axes -1..1), and when the
 * page last read it (a page polling navigator.getGamepads() is a game: the UI then gives it the whole controller) */
static pthread_mutex_t g_pad_mx = PTHREAD_MUTEX_INITIALIZER;
static float g_pad_b[17], g_pad_a[4];
static int g_pad_on = 0;
static double g_pad_polled = -1e9;
void nsb_gamepad(const float *buttons, const float *axes, int connected) {
    pthread_mutex_lock(&g_pad_mx);
    if (buttons) memcpy(g_pad_b, buttons, sizeof g_pad_b);
    if (axes) memcpy(g_pad_a, axes, sizeof g_pad_a);
    g_pad_on = connected;
    pthread_mutex_unlock(&g_pad_mx);
}
int nsb_game_mode(void) { return now_ms() - g_pad_polled < 3000.0 ? 1 : 0; }
int ppweb_gamepad_state(float *buttons, float *axes) {   /* the JS runtime (engine thread) */
    pthread_mutex_lock(&g_pad_mx);
    g_pad_polled = now_ms();
    memcpy(buttons, g_pad_b, sizeof g_pad_b); memcpy(axes, g_pad_a, sizeof g_pad_a);
    const int on = g_pad_on;
    pthread_mutex_unlock(&g_pad_mx);
    return on;
}
static int g_painted_scroll = -1;     /* Fase 4: the frame is repainted only when the scroll or the page changed */
static volatile int g_want_paint = 0;
static volatile int g_click_dirty = 0;
static int g_focus_edit = 0;          /* the clicked element is a text field */
static char g_focus_val[1024] = "";
/* ---- b47 opt: parallel fetches. Before layout every <link rel=stylesheet> and <script src> of the page is fetched 6 at
 * a time into a per-page memory map that bridge_fetch() answers from (litehtml and the DOM still ask in document
 * order, but get it at once); after layout the images go the same way. Before this each one was a sequential
 * HTTPS round trip. */
#define PPWEB_PAR 6
struct pre { char url[1024]; char *body; int len; int ok; int decode; void *img; };   /* b51: decode = a picture, decoded by the worker into img */
void *ppweb_image_prepare(const unsigned char *bytes, int len);
void ppweb_image_install(const char *url, void *prepared);
void ppweb_image_discard(void *prepared);
static struct pre *g_pre = NULL;   /* the current page's prefetched resources */
static int g_npre = 0;
static pthread_mutex_t g_pre_mx = PTHREAD_MUTEX_INITIALIZER;
struct par_job { struct pre *items; int n; volatile int next; pthread_mutex_t mx; };
static int bridge_fetch_net(const char *url, char **body, int *len);
static void *par_worker(void *a) {
    struct par_job *j = (struct par_job *)a;
    for (;;) {
        pthread_mutex_lock(&j->mx); const int i = j->next++; pthread_mutex_unlock(&j->mx);
        if (i >= j->n) break;
        j->items[i].ok = bridge_fetch_net(j->items[i].url, &j->items[i].body, &j->items[i].len);
        if (j->items[i].decode && j->items[i].ok && j->items[i].body && j->items[i].len > 0)   /* b51: decoded here, in parallel */
            j->items[i].img = ppweb_image_prepare((const unsigned char *)j->items[i].body, j->items[i].len);
    }
    return NULL;
}
static void par_fetch(struct pre *items, int n) {   /* fills items[].body / len / ok, PPWEB_PAR in flight */
    if (n <= 0) return;
    struct par_job j; j.items = items; j.n = n; j.next = 0; pthread_mutex_init(&j.mx, NULL);
    pthread_t th[PPWEB_PAR]; int nt = n < PPWEB_PAR ? n : PPWEB_PAR, started = 0;
    for (int t = 0; t < nt; t++) if (pthread_create(&th[t], NULL, par_worker, &j) == 0) started++;
    if (!started) par_worker(&j);
    for (int t = 0; t < started; t++) pthread_join(th[t], NULL);
    pthread_mutex_destroy(&j.mx);
}
static void pre_clear(void) {
    pthread_mutex_lock(&g_pre_mx);
    for (int i = 0; i < g_npre; i++) free(g_pre[i].body);
    free(g_pre); g_pre = NULL; g_npre = 0;
    pthread_mutex_unlock(&g_pre_mx);
}
static int pre_take(const char *url, char **body, int *len) {
    int ok = 0;
    pthread_mutex_lock(&g_pre_mx);
    for (int i = 0; i < g_npre; i++)
        if (g_pre[i].ok && g_pre[i].body && !strcmp(g_pre[i].url, url)) {
            *body = (char *)malloc((size_t)g_pre[i].len + 1);
            if (*body) { memcpy(*body, g_pre[i].body, (size_t)g_pre[i].len); (*body)[g_pre[i].len] = 0; *len = g_pre[i].len; ok = 1; }
            break;
        }
    pthread_mutex_unlock(&g_pre_mx);
    return ok;
}
/* a link of the page resolved against base (absolute, //host, /path, relative) */
static void resolve_url(const char *base, const char *ref, char *out, int cap) {
    if (!strncmp(ref, "http://", 7) || !strncmp(ref, "https://", 8)) { snprintf(out, cap, "%s", ref); return; }
    if (!strncmp(ref, "//", 2)) { const char *c = strchr(base, ':'); snprintf(out, cap, "%.*s:%s", c ? (int)(c - base) : 5, c ? base : "https", ref); return; }
    char b[2048]; snprintf(b, sizeof b, "%s", base);
    char *q = strchr(b, '?'); if (q) *q = 0;
    char *hs = strstr(b, "://");
    if (ref[0] == '/') { char *sl = hs ? strchr(hs + 3, '/') : NULL; if (sl) *sl = 0; snprintf(out, cap, "%s%s", b, ref); return; }
    char *last = strrchr(b, '/'); if (last && (!hs || last > hs + 2)) last[1] = 0; else strncat(b, "/", sizeof b - strlen(b) - 1);
    snprintf(out, cap, "%s%s", b, ref);
}
/* the value of attribute name inside the tag [p, gt) */
static int tag_attr(const char *p, const char *gt, const char *name, char *out, int cap) {
    const size_t nl = strlen(name);
    for (const char *a = p; a + nl < gt; a++) {
        if (strncasecmp(a, name, nl) || (a > p && a[-1] != ' ' && a[-1] != '\t' && a[-1] != '\n') ) continue;
        const char *e = a + nl; while (*e == ' ') e++;
        if (*e != '=') continue;
        e++; while (*e == ' ') e++;
        char qc = (*e == '"' || *e == '\'') ? *e++ : 0;
        int i = 0;
        while (e < gt && *e && i < cap - 1 && (qc ? *e != qc : (*e != ' ' && *e != '>'))) out[i++] = *e++;
        out[i] = 0;
        return i > 0;
    }
    return 0;
}
static void prefetch_page_resources(const char *html, const char *base) {
    pre_clear();
    int cap = 64, n = 0;
    struct pre *v = (struct pre *)calloc(cap, sizeof *v);
    if (!v) return;
    for (const char *p = html; (p = strchr(p, '<')) != NULL && n < cap; p++) {
        const int is_link = !strncasecmp(p, "<link", 5), is_script = !strncasecmp(p, "<script", 7);
        if (!is_link && !is_script) continue;
        const char *gt = strchr(p, '>'); if (!gt) break;
        char ref[1024], rel[64] = "";
        if (is_link) { if (!tag_attr(p, gt, "rel", rel, sizeof rel) || !strcasestr(rel, "stylesheet") || !tag_attr(p, gt, "href", ref, sizeof ref)) continue; }
        else if (!tag_attr(p, gt, "src", ref, sizeof ref)) continue;
        resolve_url(base, ref, v[n].url, sizeof v[n].url);
        int dup = 0; for (int i = 0; i < n; i++) if (!strcmp(v[i].url, v[n].url)) dup = 1;
        if (!dup) n++;
    }
    par_fetch(v, n);
    pthread_mutex_lock(&g_pre_mx); g_pre = v; g_npre = n; pthread_mutex_unlock(&g_pre_mx);
}
/* ======================= b51: ppweb v2 - the engine around the JS runtime =======================
 * A page: the HTML is fetched (with cookies, POST, redirects), handed to the JS runtime (linkedom DOM + the page's
 * scripts), and what the DOM looks like (a snapshot, every element tagged data-ppid) is laid out and painted by
 * litehtml. From then on the page lives in JS: timers, network answers, clicks and typing change the DOM; every change
 * marks it dirty and the engine lays the new snapshot out (at most ~12 times a second, at once after an input). */
struct ppjs_host {
    void (*nav)(const char *url, int how, const char *body);
    void (*req)(int id, const char *method, const char *url, const char *body, const char *headers);
    int (*load)(const char *url, char **body, int *len);
    int (*cookie_get)(const char *url, char *out, int cap);
    void (*cookie_set)(const char *url, const char *cookie);
    int (*store_get)(const char *origin, char **json);
    void (*store_set)(const char *origin, const char *json);
    void (*url_changed)(const char *url);
    void (*media)(const char *url);
    void (*log)(const char *line);
    void (*scroll_to)(int y);
    void (*ws_open)(int id, const char *url, const char *protocols, const char *origin);   /* b51 */
    void (*ws_send)(int id, const char *data, int len, int binary);
    void (*ws_close)(int id, int code);
    void (*req_bin)(int id, const char *method, const char *url, const char *body, int len, const char *headers);
    void (*nav_bin)(const char *url, const char *body, int len, const char *ctype);
    void (*clip_set)(const char *text);
    int (*clip_get)(char *out, int cap);
    void (*pw_save)(const char *origin, const char *user, const char *pass);
    int (*pw_get)(const char *origin, char *user, int ucap, char *pass, int pcap);
};
void ppjs_set_geometry(const char *geo, int page_h);
void ppjs_set_scroll(int y, int vw, int vh);
char *ppweb_geometry(void);
int  ppweb_focusables(int *xs, int *ys, int *ws, int *hs, int cap);
char *ppweb_frames(void);
int  ppjs_frame_open(const char *html, const char *url);   /* b51: iframes with their own JavaScript */
int  ppmedia_pump(void);           /* b51: <video> frames -> the page (engine thread) */
void ppweb_invalidate(void);       /* b51: the next paint is a whole one */
int  ppmedia_active(void);
void ppmedia_close_all(void);
int  ppmedia_audio_take(float *out, int max_frames);
int  ppjs_frame_dirty(int fid);
char *ppjs_frame_snapshot(int fid);
void ppjs_frame_click(int fid, int ppid);              /* b51: interactive iframes */
int  ppjs_frame_focus_info(int fid, char *out, int cap);
void ppjs_frame_type(int fid, const char *text, int submit);
void ppjs_frame_key(int fid, const char *k);
int  ppjs_frame_take_nav(int *fid, char *url, int ucap, char *post, int pcap);
void ppjs_frame_reload(int fid, const char *html, const char *url);
int  ppweb_frame_box(int ppid, int *x, int *y, int *w, int *h);
int  ppweb_frame_hit(int ppid, int x, int y);
void ppweb_frames_forget(void);
void ppweb_render_frame(int ppid, const char *html, const char *base_url, int w, int h);
int  ppjs_init(const char *runtime_path, const struct ppjs_host *host);
void ppjs_load(const char *html, const char *url);
char *ppjs_snapshot(void);
int  ppjs_dirty(void);
int  ppjs_canvas_dirty(void);   /* b52 */
int  ppjs_canvas_publish(void);
int  ppjs_has_timers(void);
int  ppjs_next_timer_ms(void);   /* b51 */
void ppjs_tick(void);
void ppjs_deliver(int id, int status, const char *body, int len, const char *headers, const char *final_url);
void ppjs_click(int ppid);
int  ppjs_focus_info(char *out, int cap);
void ppjs_type(const char *text, int submit);
void ppjs_key(const char *k);
int  ppjs_back(void);
int  ppjs_forward(void);
void ppjs_title(char *out, int cap);
void ppjs_eval(const char *code);
int  ppweb_hit(int x, int y);
extern void pp_log_write(const char *page, const char *fn, const char *fmt, ...);
static int g_js_ok = 0;
void pp_http_set_body_len(long n);
static char *g_post_bin = NULL; static long g_post_bin_len = 0; static char g_post_ctype[256] = "";   /* b51: a form with files */
static char g_post_body[8192];   /* a form POST waiting for load_now */
static char g_media_req[4096] = "";    /* a <video> / YouTube embed the page wants played (nsb_take_download) */
static char g_download_req[4096] = ""; /* an <a download> */
static char g_newtab_req[4096] = "";   /* b51: target=_blank / window.open -> the UI opens a tab */

/* ---- the history of pages (back / forward), each entry a url; same-document entries live in the JS runtime */
#define PPWEB_HIST 64
static char g_hist[PPWEB_HIST][1024];
static int g_hist_n = 0, g_hist_pos = -1;
static int g_nav_how = 0;   /* how the pending load came: 0 new entry, 1 replace, 2 reload, 5 back / forward */
static void hist_commit(const char *url) {
    if (g_nav_how == 5) return;   /* moving along the list: the position already changed */
    if (g_nav_how == 1 || g_nav_how == 2) { if (g_hist_pos < 0) g_hist_pos = 0, g_hist_n = 1; snprintf(g_hist[g_hist_pos], sizeof g_hist[0], "%s", url); return; }
    if (g_hist_pos >= 0 && !strcmp(g_hist[g_hist_pos], url)) return;
    if (g_hist_pos + 1 >= PPWEB_HIST) { memmove(g_hist[0], g_hist[1], sizeof g_hist[0] * (PPWEB_HIST - 1)); g_hist_pos--; }
    g_hist_pos++;
    snprintf(g_hist[g_hist_pos], sizeof g_hist[0], "%s", url);
    g_hist_n = g_hist_pos + 1;
}

/* ---- network requests of the page (fetch / XHR): worker threads, answers queued for the engine thread */
struct jsreq { int id; char *method, *url, *body, *headers; long blen; int status; char *rbody; int rlen; char *rhdr; char final[2048]; struct jsreq *next; };
static struct jsreq *g_done = NULL;           /* finished, waiting for ppjs_deliver (engine thread) */
static pthread_mutex_t g_req_mx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_req_running = 0;
static void wake_engine(void);
static void *req_worker(void *a) {
    struct jsreq *r = (struct jsreq *)a;
    while (g_req_running > 8) usleep(20 * 1000);   /* at most ~8 in flight */
    __sync_fetch_and_add(&g_req_running, 1);
    pp_http_response resp; memset(&resp, 0, sizeof resp);
    char e[96] = {0};
    char ck[4096], hdr[12288] = "";
    if (ck_get(r->url, ck, sizeof ck) > 0) snprintf(hdr, sizeof hdr, "Cookie: %s\r\n", ck);
    if (r->headers && r->headers[0]) strncat(hdr, r->headers, sizeof hdr - strlen(hdr) - 1);
    const int is_get = !strcmp(r->method, "GET") || !strcmp(r->method, "HEAD");
    if (is_get && cache_get(r->url, &r->rbody, &r->rlen)) { r->status = 200; snprintf(r->final, sizeof r->final, "%s", r->url); }
    else if ((pp_http_set_body_len(r->blen > 0 ? r->blen : -1), pp_http_request_ex(r->method, r->url, hdr[0] ? hdr : NULL, (r->body && (r->body[0] || r->blen > 0)) ? r->body : NULL, &resp, e, sizeof e, r->final, sizeof r->final)) == 1) {
        ck_from_headers(r->final[0] ? r->final : r->url, resp.headers, resp.headers_len);
        r->status = resp.status;
        r->rbody = resp.body; r->rlen = (int)resp.body_len; resp.body = NULL;
        r->rhdr = resp.headers; resp.headers = NULL;
        if (is_get && r->status == 200 && r->rbody) cache_put(r->url, r->rhdr, r->rhdr ? strlen(r->rhdr) : 0, r->rbody, (size_t)r->rlen);
    } else r->status = 0;
    pp_http_set_body_len(-1);
    pp_http_response_free(&resp);
    __sync_fetch_and_sub(&g_req_running, 1);
    pthread_mutex_lock(&g_req_mx); r->next = g_done; g_done = r; pthread_mutex_unlock(&g_req_mx);
    wake_engine();
    return NULL;
}
static char *dupz(const char *s) { s = s ? s : ""; size_t n = strlen(s); char *p = (char *)malloc(n + 1); if (p) memcpy(p, s, n + 1); return p; }
static void host_req(int id, const char *method, const char *url, const char *body, const char *headers) {
    struct jsreq *r = (struct jsreq *)calloc(1, sizeof *r);
    if (!r) return;
    r->id = id; r->method = dupz(method && method[0] ? method : "GET"); r->url = dupz(url); r->body = dupz(body); r->headers = dupz(headers);
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&at, 256 * 1024);
    if (pthread_create(&t, &at, req_worker, r) != 0) { r->status = 0; pthread_mutex_lock(&g_req_mx); r->next = g_done; g_done = r; pthread_mutex_unlock(&g_req_mx); }
    pthread_attr_destroy(&at);
}
static void host_req_bin(int id, const char *method, const char *url, const char *body, int len, const char *headers) {   /* b51 */
    struct jsreq *r = (struct jsreq *)calloc(1, sizeof *r);
    if (!r) return;
    r->id = id; r->method = dupz(method && method[0] ? method : "POST"); r->url = dupz(url); r->headers = dupz(headers);
    r->body = (char *)malloc((size_t)len + 1); if (r->body) { memcpy(r->body, body, (size_t)len); r->body[len] = 0; } r->blen = len;
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&at, 256 * 1024);
    if (pthread_create(&t, &at, req_worker, r) != 0) { r->status = 0; pthread_mutex_lock(&g_req_mx); r->next = g_done; g_done = r; pthread_mutex_unlock(&g_req_mx); }
    pthread_attr_destroy(&at);
}
static int deliver_done(void) {   /* engine thread: the finished requests into the page */
    pthread_mutex_lock(&g_req_mx); struct jsreq *l = g_done; g_done = NULL; pthread_mutex_unlock(&g_req_mx);
    int n = 0;
    struct jsreq *rev = NULL;   /* oldest first */
    while (l) { struct jsreq *nx = l->next; l->next = rev; rev = l; l = nx; }
    for (struct jsreq *r = rev; r;) {
        struct jsreq *nx = r->next;
        pthread_mutex_lock(&g_mx);
        ppjs_deliver(r->id, r->status, r->rbody, r->rlen, r->rhdr, r->final);
        pthread_mutex_unlock(&g_mx);
        free(r->method); free(r->url); free(r->body); free(r->headers); free(r->rbody); free(r->rhdr); free(r);
        r = nx; n++;
    }
    return n;
}

/* ---- localStorage, one file per origin */
static void store_path(const char *origin, char *out, int cap) { unsigned long long h = 1469598103934665603ULL; for (const unsigned char *p = (const unsigned char *)origin; *p; p++) { h ^= *p; h *= 1099511628211ULL; } snprintf(out, cap, "/data/ps_play/browser/storage/%016llx.json", h); }
static int host_store_get(const char *origin, char **json) {
    char p[160]; store_path(origin, p, sizeof p);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (8 << 20)) { fclose(f); return 0; }
    *json = (char *)malloc((size_t)n + 1);
    int ok = *json && fread(*json, 1, (size_t)n, f) == (size_t)n; if (ok) (*json)[n] = 0;
    fclose(f); return ok;
}
static void host_store_set(const char *origin, const char *json) {
    mkdir("/data/ps_play/browser", 0777); mkdir("/data/ps_play/browser/storage", 0777);
    char p[160], t[170]; store_path(origin, p, sizeof p); snprintf(t, sizeof t, "%s.part", p);
    FILE *f = fopen(t, "wb"); if (!f) return;
    const size_t n = strlen(json);
    const int ok = n < (8u << 20) && fwrite(json, 1, n, f) == n;
    if (fclose(f) == 0 && ok) rename(t, p); else unlink(t);
}

/* ---- the rest of the host */
static void host_nav(const char *url, int how, const char *body) {
    if (!url || !url[0]) return;
    if (how == 4) { snprintf(g_download_req, sizeof g_download_req, "%s", url); return; }   /* <a download>: the UI downloads it */
    if (how == 6) { snprintf(g_newtab_req, sizeof g_newtab_req, "%s", url); return; }       /* b51: a new tab (the UI) */
    if (how == 3) snprintf(g_post_body, sizeof g_post_body, "%s", body ? body : "");
    pthread_mutex_lock(&g_job_mx);
    snprintf(g_job_url, sizeof g_job_url, "%s", url);
    g_job_pending = 1;
    g_nav_how = how == 3 ? 0 : how;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
static int host_load(const char *url, char **body, int *len) { return bridge_fetch(url, body, len); }
static void host_nav_bin(const char *url, const char *body, int len, const char *ctype) {   /* b51: POST multipart, then load the answer */
    free(g_post_bin); g_post_bin = (char *)malloc((size_t)len + 1);
    if (!g_post_bin) return;
    memcpy(g_post_bin, body, (size_t)len); g_post_bin[len] = 0; g_post_bin_len = len;
    snprintf(g_post_ctype, sizeof g_post_ctype, "%s", ctype ? ctype : "");
    host_nav(url, 0, "");
}
static void host_url_changed(const char *url) {   /* pushState / replaceState / #hash */
    snprintf(g_url, sizeof g_url, "%s", url);
    if (g_hist_pos >= 0) snprintf(g_hist[g_hist_pos], sizeof g_hist[0], "%s", url);
}
static void host_media(const char *url) {
    const char *y = strstr(url, "youtube.com/embed/"); if (!y) y = strstr(url, "youtube-nocookie.com/embed/");
    if (y) { y = strstr(y, "/embed/") + 7; char id[16] = {0}; int i = 0; while (y[i] && i < 11 && y[i] != '?' && y[i] != '&' && y[i] != '/') { id[i] = y[i]; i++; } snprintf(g_media_req, sizeof g_media_req, "ppweb-youtube:%s", id); return; }
    snprintf(g_media_req, sizeof g_media_req, "%s", url);
}
static void host_log(const char *line) { pp_log_write("browser", "js", "%s", line); }
/* b51: the clipboard - what a page copies goes to PS Play too (a note, and the next empty field starts with it) */
static char g_clip[16384] = "";
static char g_copied_req[1100] = "";
static pthread_mutex_t g_clip_mx = PTHREAD_MUTEX_INITIALIZER;
static void host_clip_set(const char *t) {
    pthread_mutex_lock(&g_clip_mx);
    snprintf(g_clip, sizeof g_clip, "%s", t ? t : "");
    snprintf(g_copied_req, sizeof g_copied_req, "%.1000s", g_clip);
    pthread_mutex_unlock(&g_clip_mx);
}
static int host_clip_get(char *out, int cap) { pthread_mutex_lock(&g_clip_mx); snprintf(out, (size_t)cap, "%s", g_clip); pthread_mutex_unlock(&g_clip_mx); return (int)strlen(out); }
void nsb_clip_set(const char *t) { pthread_mutex_lock(&g_clip_mx); snprintf(g_clip, sizeof g_clip, "%s", t ? t : ""); pthread_mutex_unlock(&g_clip_mx); }   /* PS Play -> pages */
/* b51: saved logins - /data/ps_play/browser/logins.txt, one "origin\tuser\tpassword" (hex) per line, the newest wins */
#define PPWEB_LOGINS "/data/ps_play/browser/logins.txt"
static void hexenc(const char *s, char *o, int cap) { int n = 0; for (const unsigned char *p = (const unsigned char *)s; *p && n + 3 < cap; p++) n += snprintf(o + n, (size_t)(cap - n), "%02x", *p ^ 0x5A); o[n] = 0; }
static void hexdec(const char *s, char *o, int cap) { int n = 0; for (; s[0] && s[1] && n + 1 < cap; s += 2) { unsigned v = 0; sscanf(s, "%2x", &v); o[n++] = (char)(v ^ 0x5A); } o[n] = 0; }
static int g_pw_saved_note = 0;
static void host_pw_save(const char *origin, const char *user, const char *pass) {
    if (!origin || !pass || !pass[0]) return;
    mkdir("/data/ps_play/browser", 0777);
    char *keep = NULL; size_t kn = 0;
    FILE *f = fopen(PPWEB_LOGINS, "rb");
    if (f) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); if (n > 0 && n < (1 << 20)) { keep = (char *)malloc((size_t)n + 1); if (keep) { kn = fread(keep, 1, (size_t)n, f); keep[kn] = 0; } } fclose(f); }
    f = fopen(PPWEB_LOGINS ".part", "wb");
    if (!f) { free(keep); return; }
    if (keep) {   /* the other sites' lines */
        for (char *ln = keep; *ln;) { char *nl = strchr(ln, '\n'); if (nl) *nl = 0; size_t ol = strlen(origin);
            if (*ln && !(strncmp(ln, origin, ol) == 0 && ln[ol] == '\t')) fprintf(f, "%s\n", ln);
            if (!nl) break; ln = nl + 1; }
    }
    char hu[1100], hp[1100]; hexenc(user ? user : "", hu, sizeof hu); hexenc(pass, hp, sizeof hp);
    fprintf(f, "%s\t%s\t%s\n", origin, hu, hp);
    fclose(f); free(keep);
    rename(PPWEB_LOGINS ".part", PPWEB_LOGINS);
    g_pw_saved_note = 1;
}
static int host_pw_get(const char *origin, char *user, int ucap, char *pass, int pcap) {
    FILE *f = fopen(PPWEB_LOGINS, "rb");
    if (!f) return 0;
    char ln[2400]; int got = 0; const size_t ol = strlen(origin);
    while (fgets(ln, sizeof ln, f)) {
        if (strncmp(ln, origin, ol) || ln[ol] != '\t') continue;
        char *a = ln + ol + 1, *b = strchr(a, '\t'); if (!b) continue; *b++ = 0;
        char *e = strchr(b, '\n'); if (e) *e = 0;
        hexdec(a, user, ucap); hexdec(b, pass, pcap); got = 1;
    }
    fclose(f);
    return got;
}
void nsb_logins_clear(void) { unlink(PPWEB_LOGINS); }   /* the browser menu: forget saved logins */
static volatile int g_js_scroll = -1;   /* b51: a scroll the page asked for (scrollTo / scrollIntoView) */
static void host_scroll_to(int y) { g_js_scroll = y; }
static void geo_push(void) {   /* g_mx held: the layout's places to the JS runtime */
    if (!g_js_ok) return;
    char *g = ppweb_geometry();
    if (g) { ppjs_set_geometry(g, g_doc_h); free(g); }
}

/* ---- b51: WebSocket - one thread per socket (libcurl 8.18, CONNECT_ONLY=2 + curl_ws_*): what comes in is queued
 * for the engine thread (ppjs_ws_event), what the page sends is queued for the socket's thread */
#include <curl/curl.h>
#include <sys/select.h>
void ppjs_ws_event(int id, int kind, const char *data, int len, int code);   /* kind 1 open, 2 text, 3 binary, 4 close, 5 error */
struct wsmsg { int id, kind, code, len; char *data; struct wsmsg *next; };
struct wsock { int id; char url[2048]; char origin[512]; char proto[256]; volatile int closing; int close_code;
               struct wsmsg *out; pthread_mutex_t mx; struct wsock *next; };
static struct wsock *g_ws = NULL;
static pthread_mutex_t g_ws_mx = PTHREAD_MUTEX_INITIALIZER;
static struct wsmsg *g_ws_in = NULL;           /* for the engine thread, newest first */
static void ws_push_in(int id, int kind, const char *data, int len, int code) {
    struct wsmsg *m = (struct wsmsg *)calloc(1, sizeof *m);
    if (!m) return;
    m->id = id; m->kind = kind; m->code = code; m->len = len;
    if (len > 0 && data) { m->data = (char *)malloc((size_t)len + 1); if (m->data) { memcpy(m->data, data, (size_t)len); m->data[len] = 0; } }
    pthread_mutex_lock(&g_ws_mx); m->next = g_ws_in; g_ws_in = m; pthread_mutex_unlock(&g_ws_mx);
    wake_engine();
}
static void *ws_thread(void *a) {
    struct wsock *w = (struct wsock *)a;
    CURL *c = curl_easy_init();
    if (!c) { ws_push_in(w->id, 5, NULL, 0, 0); ws_push_in(w->id, 4, NULL, 0, 1006); return NULL; }
    struct curl_slist *hl = NULL;
    char h[4400], ck[4096];
    if (w->origin[0]) { snprintf(h, sizeof h, "Origin: %s", w->origin); hl = curl_slist_append(hl, h); }
    if (w->proto[0]) { snprintf(h, sizeof h, "Sec-WebSocket-Protocol: %s", w->proto); hl = curl_slist_append(hl, h); }
    { char hu[2048]; snprintf(hu, sizeof hu, "%s", w->url); if (!strncmp(hu, "ws", 2)) { memmove(hu + 4, hu + 2, strlen(hu + 2) + 1); memcpy(hu, "http", 4); }   /* the jar knows http(s) urls */
      if (ck_get(hu, ck, sizeof ck) > 0) { snprintf(h, sizeof h, "Cookie: %s", ck); hl = curl_slist_append(hl, h); } }
    curl_easy_setopt(c, CURLOPT_URL, w->url);
    curl_easy_setopt(c, CURLOPT_CONNECT_ONLY, 2L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/2");
    if (access("/app0/assets/browser/res/ca-bundle.pem", R_OK) == 0) curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
    else curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    CURLcode rc = curl_easy_perform(c);
    if (rc != CURLE_OK) {
        pp_log_write("browser", "ws", "%s: %s", w->url, curl_easy_strerror(rc));
        ws_push_in(w->id, 5, NULL, 0, 0); ws_push_in(w->id, 4, NULL, 0, 1006);
        curl_slist_free_all(hl); curl_easy_cleanup(c); return NULL;
    }
    ws_push_in(w->id, 1, NULL, 0, 0);
    curl_socket_t sock = CURL_SOCKET_BAD;
    curl_easy_getinfo(c, CURLINFO_ACTIVESOCKET, &sock);
    char *frame = NULL; size_t flen = 0, fcap = 0;   /* a message can come in several fragments */
    int code = 1000;
    while (!w->closing && g_run) {
        /* what the page sent */
        pthread_mutex_lock(&w->mx); struct wsmsg *o = w->out; w->out = NULL; pthread_mutex_unlock(&w->mx);
        struct wsmsg *rev = NULL; while (o) { struct wsmsg *nx = o->next; o->next = rev; rev = o; o = nx; }
        for (struct wsmsg *m = rev; m;) {
            size_t sent = 0;
            curl_ws_send(c, m->data ? m->data : "", (size_t)m->len, &sent, 0, m->kind == 3 ? CURLWS_BINARY : CURLWS_TEXT);
            struct wsmsg *nx = m->next; free(m->data); free(m); m = nx;
        }
        /* wait for data (50 ms) */
        if (sock != CURL_SOCKET_BAD) { fd_set rf; FD_ZERO(&rf); FD_SET(sock, &rf); struct timeval tv = {0, 50000}; select((int)sock + 1, &rf, NULL, NULL, &tv); }
        for (;;) {
            char buf[65536]; size_t got = 0; const struct curl_ws_frame *meta = NULL;
            rc = curl_ws_recv(c, buf, sizeof buf, &got, &meta);
            if (rc == CURLE_AGAIN) break;
            if (rc != CURLE_OK) { code = 1006; w->closing = 2; break; }
            if (!meta) break;
            if (meta->flags & CURLWS_CLOSE) { code = got >= 2 ? (((unsigned char)buf[0] << 8) | (unsigned char)buf[1]) : 1000; w->closing = 2; break; }
            if (meta->flags & CURLWS_PING) { size_t s2 = 0; curl_ws_send(c, buf, got, &s2, 0, CURLWS_PONG); continue; }
            if (flen + got + 1 > fcap) { fcap = (flen + got + 1) * 2; char *nf = (char *)realloc(frame, fcap); if (!nf) break; frame = nf; }
            memcpy(frame + flen, buf, got); flen += got;
            if (meta->bytesleft == 0 && !(meta->flags & CURLWS_CONT)) {   /* a whole message */
                ws_push_in(w->id, (meta->flags & CURLWS_BINARY) ? 3 : 2, frame, (int)flen, 0);
                flen = 0;
            }
        }
    }
    if (w->closing == 1) { size_t s2 = 0; unsigned char cb[2] = {(unsigned char)(w->close_code >> 8), (unsigned char)w->close_code}; curl_ws_send(c, cb, 2, &s2, 0, CURLWS_CLOSE); code = w->close_code; }
    free(frame);
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    ws_push_in(w->id, 4, NULL, 0, code);
    return NULL;
}
static struct wsock *ws_find(int id) { pthread_mutex_lock(&g_ws_mx); struct wsock *w = g_ws; while (w && w->id != id) w = w->next; pthread_mutex_unlock(&g_ws_mx); return w; }
static void host_ws_open(int id, const char *url, const char *protocols, const char *origin) {
    struct wsock *w = (struct wsock *)calloc(1, sizeof *w);
    if (!w) return;
    w->id = id; snprintf(w->url, sizeof w->url, "%s", url); snprintf(w->origin, sizeof w->origin, "%s", origin ? origin : ""); snprintf(w->proto, sizeof w->proto, "%s", protocols ? protocols : "");
    pthread_mutex_init(&w->mx, NULL);
    pthread_mutex_lock(&g_ws_mx); w->next = g_ws; g_ws = w; pthread_mutex_unlock(&g_ws_mx);   /* kept until the app ends (small) */
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); pthread_attr_setstacksize(&at, 256 * 1024);
    if (pthread_create(&t, &at, ws_thread, w) != 0) { ws_push_in(id, 5, NULL, 0, 0); ws_push_in(id, 4, NULL, 0, 1006); }
    pthread_attr_destroy(&at);
}
static void host_ws_send(int id, const char *data, int len, int binary) {
    struct wsock *w = ws_find(id);
    if (!w || w->closing) return;
    struct wsmsg *m = (struct wsmsg *)calloc(1, sizeof *m);
    if (!m) return;
    m->kind = binary ? 3 : 2; m->len = len;
    if (len > 0) { m->data = (char *)malloc((size_t)len); if (m->data) memcpy(m->data, data, (size_t)len); }
    pthread_mutex_lock(&w->mx); m->next = w->out; w->out = m; pthread_mutex_unlock(&w->mx);
}
static void host_ws_close(int id, int code) { struct wsock *w = ws_find(id); if (w && !w->closing) { w->close_code = code ? code : 1000; w->closing = 1; } }
static void ws_close_all(void) { pthread_mutex_lock(&g_ws_mx); for (struct wsock *w = g_ws; w; w = w->next) if (!w->closing) { w->close_code = 1001; w->closing = 1; } pthread_mutex_unlock(&g_ws_mx); }
static int ws_deliver(void) {   /* engine thread, g_mx held */
    pthread_mutex_lock(&g_ws_mx); struct wsmsg *l = g_ws_in; g_ws_in = NULL; pthread_mutex_unlock(&g_ws_mx);
    struct wsmsg *rev = NULL; while (l) { struct wsmsg *nx = l->next; l->next = rev; rev = l; l = nx; }
    int n = 0;
    for (struct wsmsg *m = rev; m;) { ppjs_ws_event(m->id, m->kind, m->data, m->len, m->code); struct wsmsg *nx = m->next; free(m->data); free(m); m = nx; n++; }
    return n;
}

static double g_last_layout = 0;
static double g_layout_gap = 80.0;   /* b51: the least time between two layouts - 1.5 x what the last one cost (80 ms at least) */
/* lay the current DOM out and paint it (engine thread; g_mx held by the caller) */
static double g_layout_t0 = 0;
static void layout_snapshot(int keep_scroll) {
    /* b51: draws into the BACK buffer with no lock held, so a slow layout (seconds on a heavy page) never blocks the UI
     * thread; publish_frame() swaps it in under a brief lock at the end. */
    g_layout_t0 = now_ms();
    char *snap = g_js_ok ? ppjs_snapshot() : NULL;
    if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
    fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124);
    ppweb_render(snap ? snap : (g_html ? g_html : ""), g_url, g_back, PPWEB_W, PPWEB_H, NULL);
    free(snap);
    g_doc_h = ppweb_doc_height();
    if (!keep_scroll) g_scroll = 0;
    else { int maxs = g_doc_h - g_vh; if (maxs < 0) maxs = 0; if (g_scroll > maxs) g_scroll = maxs; }
    if (g_scroll) { fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124); ppweb_relayout(g_back, PPWEB_W, PPWEB_H, g_scroll); }
    ppjs_title(g_title, sizeof g_title);
    geo_push();   /* b51 */
    g_painted_scroll = g_scroll;
    publish_frame();   /* swap back->front under g_mx (brief) */
    { const double t = now_ms(), cost = t - g_layout_t0; g_layout_gap = cost * 1.5 > 80.0 ? (cost * 1.5 > 2000.0 ? 2000.0 : cost * 1.5) : 80.0; g_last_layout = t; }
}
/* the pictures the layout asked for, 6 at a time, then the layout again (they have sizes now) */
static void fetch_images(void) {
    struct pre *im = (struct pre *)calloc(60, sizeof *im);
    int fetched = 0;
    if (!im) return;
    pthread_mutex_lock(&g_mx);
    while (fetched < 60 && ppweb_next_image(im[fetched].url, sizeof im[fetched].url)) { im[fetched].decode = 1; fetched++; }
    pthread_mutex_unlock(&g_mx);
    if (fetched) {
        par_fetch(im, fetched);   /* b51: fetched and decoded in parallel; the engine only installs them */
        for (int i = 0; i < fetched; i++) { ppweb_image_install(im[i].url, im[i].img); free(im[i].body); }
        if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
        fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124);
        ppweb_relayout(g_back, PPWEB_W, PPWEB_H, g_scroll);
        g_doc_h = ppweb_doc_height();
        geo_push();   /* b51: the pictures moved things */
        g_painted_scroll = g_scroll;
        publish_frame();
        g_seq++;
        pthread_mutex_unlock(&g_mx);
    }
    free(im);
}
/* b51: iframes - each frame's page fetched (6 at a time), rendered without scripts into its picture, its own pictures
   fetched, rendered again; at most 8 frames a page, once each (by url) */
static char g_frames_done[8][1024];
static int g_nframes_done = 0;
struct jsframe { int fid, ppid, w, h; char url[1024]; };
static struct jsframe g_jsframes[4];
static int g_njsframes = 0;
static double g_frames_t = 0;
static int g_focus_frame = 0;   /* b51: the frame (its id) that has the focus - typing and keys go to it */
static void frame_redraw(int i) {   /* b51: frame i drawn again into the back buffer, then published */
    char *snap = ppjs_frame_snapshot(g_jsframes[i].fid);
    if (snap) { ppweb_render_frame(g_jsframes[i].ppid, snap, g_jsframes[i].url, g_jsframes[i].w, g_jsframes[i].h); free(snap); }
    if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
    fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124); ppweb_relayout(g_back, PPWEB_W, PPWEB_H, g_scroll); g_painted_scroll = g_scroll;
    publish_frame();
}
static void render_frames(void) {
    pthread_mutex_lock(&g_mx);
    char *list = ppweb_frames();
    pthread_mutex_unlock(&g_mx);
    if (!list) return;
    struct pre items[8]; int ids[8], ws[8], hs[8], n = 0;
    memset(items, 0, sizeof items);
    for (char *line = list; *line && n < 8;) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        char src[1024] = ""; int id = 0, w = 0, h = 0;
        if (sscanf(line, "%d\t%1023[^\t]\t%d\t%d", &id, src, &w, &h) == 4) {
            int seen = 0;
            for (int i = 0; i < g_nframes_done; i++) if (!strcmp(g_frames_done[i], src)) seen = 1;
            if (!seen) { snprintf(items[n].url, sizeof items[n].url, "%s", src); ids[n] = id; ws[n] = w; hs[n] = h; n++; }
        }
        if (!nl) break;
        line = nl + 1;
    }
    free(list);
    if (!n) return;
    par_fetch(items, n);
    /* b51: the first 4 frames get their own JavaScript context (their scripts run, their DOM is what is drawn) */
    int fids[8] = {0};
    pthread_mutex_lock(&g_mx);
    for (int i = 0; i < n; i++)
        if (g_js_ok && items[i].ok && items[i].body && g_njsframes < 4) {
            fids[i] = ppjs_frame_open(items[i].body, items[i].url);
            if (fids[i]) { struct jsframe *jf = &g_jsframes[g_njsframes++]; jf->fid = fids[i]; jf->ppid = ids[i]; jf->w = ws[i]; jf->h = hs[i]; snprintf(jf->url, sizeof jf->url, "%s", items[i].url); }
        }
    pthread_mutex_unlock(&g_mx);
    for (int pass = 0; pass < 2; pass++) {
        pthread_mutex_lock(&g_mx);
        for (int i = 0; i < n; i++) {
            if (!items[i].ok || !items[i].body) continue;
            char *snap = fids[i] ? ppjs_frame_snapshot(fids[i]) : NULL;
            ppweb_render_frame(ids[i], snap ? snap : items[i].body, items[i].url, ws[i], hs[i]);
            free(snap);
        }
        pthread_mutex_unlock(&g_mx);
        if (pass == 0) fetch_images();   /* the frames' pictures (then drawn on the second pass) */
    }
    for (int i = 0; i < n; i++) { if (g_nframes_done < 8) snprintf(g_frames_done[g_nframes_done++], sizeof g_frames_done[0], "%s", items[i].url); free(items[i].body); }
    if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
    fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124);
    ppweb_relayout(g_back, PPWEB_W, PPWEB_H, g_scroll);
    g_painted_scroll = g_scroll;
    publish_frame();
}
static void load_now(const char *url) {
    g_loading = 1;
    snprintf(g_url, sizeof g_url, "%s", url);
    pp_http_response r; memset(&r, 0, sizeof r);
    char err[96] = {0};
    char full[2112];
    if (strncmp(url, "http", 4) && strncmp(url, "data:", 5) && strncmp(url, "about:", 6)) snprintf(full, sizeof full, "https://%s", url); else snprintf(full, sizeof full, "%s", url);
    char fin[2048] = "";
    const int is_post = g_post_body[0] != 0;
    char pb[8192]; snprintf(pb, sizeof pb, "%s", g_post_body); g_post_body[0] = 0;
    if (!strncmp(full, "about:pp-local", 14)) { /* b52: the app's own page (nsb_show_html) */
        pthread_mutex_lock(&g_job_mx);
        if (g_local_html) set_html(g_local_html, g_local_len); else { const char *b = "<html><body></body></html>"; set_html(b, strlen(b)); }
        pthread_mutex_unlock(&g_job_mx);
    }
    else if (!strncmp(full, "about:", 6)) { const char *b = "<html><body style=\"background:#202124\"></body></html>"; set_html(b, strlen(b)); }
    else if ((g_post_bin ? ({ char hh[4600], ck[4096]; hh[0] = 0;
                 if (ck_get(full, ck, sizeof ck) > 0) snprintf(hh, sizeof hh, "Cookie: %s\r\n", ck);
                 if (g_post_ctype[0]) { size_t L = strlen(hh); snprintf(hh + L, sizeof hh - L, "Content-Type: %s\r\n", g_post_ctype); }
                 pp_http_set_body_len(g_post_bin_len);
                 int rr = pp_http_request_ex("POST", full, hh, g_post_bin, &r, err, sizeof err, fin, sizeof fin);
                 pp_http_set_body_len(-1);
                 if (rr == 1) ck_from_headers(fin[0] ? fin : full, r.headers, r.headers_len);
                 free(g_post_bin); g_post_bin = NULL; g_post_bin_len = 0; rr; })
               : jar_request(is_post ? "POST" : "GET", full, is_post ? pb : NULL, &r, err, sizeof err, fin, sizeof fin)) == 1 && r.body) {
        if (fin[0]) snprintf(g_url, sizeof g_url, "%s", fin);   /* the base is where the redirects ended */
        else snprintf(g_url, sizeof g_url, "%s", full);
        set_html(r.body, r.body_len);
        pp_log_write("browser", "load", "%s -> HTTP %d, %zu bytes", g_url, r.status, r.body_len);
    } else {
        char eb[4600];
        snprintf(eb, sizeof eb, "<html><body style=\"background:#202124;color:#e8eaed;font-family:sans-serif;padding:40px\"><h2>Could not load</h2><p>%s</p><p>%s</p></body></html>", full, err);
        set_html(eb, strlen(eb));
        snprintf(g_url, sizeof g_url, "%s", full);
        pp_log_write("browser", "load", "%s failed: %s", full, err);
    }
    pp_http_response_free(&r);
    hist_commit(g_url);
    g_nav_how = 0;
    ws_close_all();   /* b51: the old page's sockets */
    ppmedia_close_all();   /* b51: and its videos */
    /* the page's own stylesheets and scripts in parallel, before the runtime and the layout ask for them */
    if (g_html) prefetch_page_resources(g_html, g_url);
    pthread_mutex_lock(&g_mx);
    g_focus_edit = 0; g_focus_val[0] = 0;
    const double t0 = now_ms();
    if (g_js_ok) ppjs_load(g_html ? g_html : "", g_url);   /* the DOM + every script of the page */
    const double t1 = now_ms();
    layout_snapshot(0);
    pp_log_write("browser", "load", "scripts %.0f ms, layout %.0f ms, page %d px", t1 - t0, now_ms() - t1, g_doc_h);
    pthread_mutex_unlock(&g_mx);
    fetch_images();
    g_nframes_done = 0;   /* b51: a new page: its frames */
    g_njsframes = 0;      /* (their contexts were closed by ppjs_load) */
    g_focus_frame = 0;
    pthread_mutex_lock(&g_mx); ppweb_frames_forget(); pthread_mutex_unlock(&g_mx);
    render_frames();
    g_loading = 0;
}
static int ev_run(void);   /* b48: below */
static void *engine_thread(void *a) {
    (void)a;
    {   /* Fase 6: the DejaVu faces shipped in assets/browser_fonts (regular, bold, oblique, serif, mono) */
        const char *base = ppapp_base();
        char dir[512];
        snprintf(dir, sizeof dir, "%s/browser_fonts", base && base[0] ? base : "/data/ps_play/appassets");
        ppweb_container_init(dir);
        { extern void ppcv_set_font_dir(const char *); ppcv_set_font_dir(dir); }   /* b51: canvas text */
        ppweb_set_fetch(bridge_fetch);
        static const struct ppjs_host host = {host_nav, host_req, host_load, ck_get, ck_set, host_store_get, host_store_set, host_url_changed, host_media, host_log, host_scroll_to, host_ws_open, host_ws_send, host_ws_close, host_req_bin, host_nav_bin, host_clip_set, host_clip_get, host_pw_save, host_pw_get};
        char rt[512];
        snprintf(rt, sizeof rt, "%s/ppweb/runtime.js", base && base[0] ? base : "/data/ps_play/appassets");
        const double t0 = now_ms();
        g_js_ok = ppjs_init(rt, &host);
        pp_log_write("browser", "engine", "ppweb v2: JS runtime %s (%s, %.0f ms)", g_js_ok ? "ready" : "NOT available - pages without scripts", rt, now_ms() - t0);
    }
    g_ready = 1;
    { const char *blank = "<html><body style=\"background:#202124\"></body></html>"; set_html(blank, strlen(blank)); }
    if (g_js_ok) ppjs_load(g_html, "about:blank");
    layout_snapshot(0);   /* b51: draws into the back buffer and publishes under a brief lock itself */
    while (g_run) {
        char url[2048] = "";
        pthread_mutex_lock(&g_job_mx);
        if (!g_job_pending && !g_want_paint && !g_done && !g_ws_in) {
            /* sleep until a job / an input / an answer, or 16 ms while the page has timers, else 250 ms */
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
            /* b51: until the next timer (a playing video: its frames, 16 ms); a pending layout: when it may run */
            long add = 250;
            if (g_js_ok) { const int nt = ppjs_next_timer_ms(); if (nt >= 0 && nt < add) add = nt < 4 ? 4 : nt; }
            if (ppmedia_active() && add > 16) add = 16;
            if (g_js_ok && ppjs_dirty()) { const long w = (long)(g_layout_gap - (now_ms() - g_last_layout)); if (w < add) add = w < 4 ? 4 : w; }
            ts.tv_nsec += add * 1000000L; if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&g_job_cv, &g_job_mx, &ts);
        }
        if (g_job_pending) { snprintf(url, sizeof url, "%s", g_job_url); g_job_pending = 0; }
        pthread_mutex_unlock(&g_job_mx);
        if (url[0]) { load_now(url); continue; }
        const int ev_dirty = ev_run();   /* the UI's clicks / keys / typing, here on the engine thread */
        if (g_job_pending) continue;     /* a click opened a link: load it first */
        deliver_done();                  /* fetch / XHR answers */
        if (g_job_pending) continue;
        /* b51: layout and paint use the back buffer and publish under a brief lock, so none of this holds g_mx while
         * it works - the UI thread never waits seconds for a heavy page to lay out. */
        if (g_want_lw != g_lw || g_want_lh != g_lh) {   /* the zoom changed: the page is laid out at the new width */
            g_lw = g_want_lw; g_lh = g_want_lh;
            if (g_js_ok) ppjs_set_scroll(g_scroll, g_lw, g_vh);
            layout_snapshot(1);
        }
        if (g_js_scroll >= 0) {          /* window.scrollTo / scrollIntoView */
            int y = g_js_scroll, maxs = g_doc_h - g_vh; g_js_scroll = -1;
            if (maxs < 0) maxs = 0;
            g_scroll = y > maxs ? maxs : y;
        }
        if (g_js_ok) { static int told = -1; if (told != g_scroll) { told = g_scroll; ppjs_set_scroll(g_scroll, PPWEB_W, g_vh); } }   /* scroll events, observers */
        if (g_js_ok) ws_deliver();       /* WebSocket messages */
        if (g_js_ok) ppjs_tick();        /* timers + promise jobs */
        const int dirty = g_js_ok && ppjs_dirty();
        const int urgent = ev_dirty || g_click_dirty;
        g_click_dirty = 0;
        int laid = 0;
        if (dirty && (urgent || now_ms() - g_last_layout > g_layout_gap)) { layout_snapshot(1); laid = 1; }   /* a DOM change: as often as the page's cost allows */
        else if (g_want_paint || g_painted_scroll != g_scroll) {
            if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
            ppweb_paint_scrolled(g_back, PPWEB_W, PPWEB_H, g_scroll); g_doc_h = ppweb_doc_height(); g_painted_scroll = g_scroll;
            publish_frame();
        }
        else if (g_js_ok && ppjs_canvas_dirty()) {
            /* b52: only canvas pictures changed (a game's frame): publish them and repaint from the current layout -
             * no DOM snapshot, no re-parse, no layout (the old path rebuilt the whole page for every frame) */
            if (ppjs_canvas_publish() > 0) {
                if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4);
                ppweb_invalidate(); ppweb_paint_scrolled(g_back, PPWEB_W, PPWEB_H, g_scroll); g_painted_scroll = g_scroll;
                publish_frame();
            }
        }
        g_want_paint = 0;
        if (laid) fetch_images();        /* new pictures the scripts added */
        if (ppmedia_pump()) {            /* b51: a video's new frame: the frame repainted (no layout) */
            pthread_mutex_lock(&g_mx);
            if (g_rgba) { ppweb_invalidate(); ppweb_paint_scrolled(g_rgba, PPWEB_W, PPWEB_H, g_scroll); g_painted_scroll = g_scroll; g_seq++; }
            pthread_mutex_unlock(&g_mx);
        }
        {   /* b51: a frame navigates (a link / form in it): the new page goes into the frame */
            int nfid = 0; char nurl[2048], npost[8192];
            pthread_mutex_lock(&g_mx);
            int got = g_js_ok ? ppjs_frame_take_nav(&nfid, nurl, sizeof nurl, npost, sizeof npost) : 0;
            pthread_mutex_unlock(&g_mx);
            if (got) {
                pp_http_response r; memset(&r, 0, sizeof r); char err[96] = "", fin[2048] = "";
                if (jar_request(npost[0] ? "POST" : "GET", nurl, npost[0] ? npost : NULL, &r, err, sizeof err, fin, sizeof fin) == 1 && r.body) {
                    for (int k = 0; k < g_njsframes; k++) if (g_jsframes[k].fid == nfid) {
                        snprintf(g_jsframes[k].url, sizeof g_jsframes[k].url, "%s", fin[0] ? fin : nurl);
                        ppjs_frame_reload(nfid, r.body, g_jsframes[k].url);
                        frame_redraw(k);
                    }
                }
                pp_http_response_free(&r);
            }
        }
        if (g_njsframes && now_ms() - g_frames_t > 500.0) {   /* b51: frames whose DOM changed */
            int redraw = 0;
            for (int i = 0; i < g_njsframes; i++)
                if (ppjs_frame_dirty(g_jsframes[i].fid)) {
                    char *snap = ppjs_frame_snapshot(g_jsframes[i].fid);
                    if (snap) { ppweb_render_frame(g_jsframes[i].ppid, snap, g_jsframes[i].url, g_jsframes[i].w, g_jsframes[i].h); free(snap); redraw = 1; }
                }
            if (redraw) { if (!g_back) g_back = (unsigned char *)malloc(PPWEB_MAXW * PPWEB_MAXH * 4); fill(g_back, PPWEB_W, PPWEB_H, 0xFF202124); ppweb_relayout(g_back, PPWEB_W, PPWEB_H, g_scroll); g_painted_scroll = g_scroll; publish_frame(); }
            g_frames_t = now_ms();
        }
    }
    return NULL;
}

/* ================= the nsb_* ABI (unchanged for the UI) ================= */
int nsb_start(void) {
    static int started = 0;
    if (started) return 1;
    started = 1;
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 8u << 20);   /* b51: deep JS / DOM recursion */
    if (pthread_create(&g_th, &at, engine_thread, NULL) != 0) pthread_create(&g_th, NULL, engine_thread, NULL);
    pthread_attr_destroy(&at);
    return 1;
}
int nsb_ready(void) { return g_ready; }
/* b52: a page generated by the app itself (the WebKit test report): queued like nsb_open, shown as about:pp-local */
void nsb_show_html(const char *html, unsigned long len) {
    char *c = (char *)malloc(len + 1);
    if (!c) return;
    memcpy(c, html, len); c[len] = 0;
    pthread_mutex_lock(&g_job_mx);
    free(g_local_html); g_local_html = c; g_local_len = len;
    snprintf(g_job_url, sizeof g_job_url, "about:pp-local");
    g_job_pending = 1;
    g_nav_how = 0;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
void nsb_open(const char *url) {
    if (ext_on() && g_ext->open) { g_ext->open(url); return; }   /* b52: WebKit test mode */
    pthread_mutex_lock(&g_job_mx);
    snprintf(g_job_url, sizeof g_job_url, "%s", url ? url : "");
    g_job_pending = 1;
    g_nav_how = 0;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
void nsb_viewport(int w, int h) {
    if (w > 0) g_vw = w; if (h > 0) g_vh = h;
    /* b51: the layout follows (applied by the engine thread, with a new layout) */
    const int lw = w < 640 ? 640 : w > PPWEB_MAXW ? PPWEB_MAXW : w, lh = h < 360 ? 360 : h > PPWEB_MAXH ? PPWEB_MAXH : h;
    if (lw != g_want_lw || lh != g_want_lh) { g_want_lw = lw; g_want_lh = lh; g_click_dirty = 1; wake_engine(); }
}
void nsb_pump(void) { }   /* Fase 4: the engine thread paints (only when something changed); the UI uploads the frame */
static void wake_engine(void) { pthread_mutex_lock(&g_job_mx); g_want_paint = 1; pthread_cond_signal(&g_job_cv); pthread_mutex_unlock(&g_job_mx); }
static __thread int g_ui_locked = 0;   /* b47 opt: this thread holds g_mx through nsb_frame_lock */
const unsigned char *nsb_frame_lock(int *w, int *h, unsigned *seq) {
    if (pthread_mutex_trylock(&g_mx) != 0) { g_ui_locked = 0; return NULL; }   /* the engine is painting: skip this frame */
    g_ui_locked = 1;
    if (ext_on()) { if (w) *w = g_ext_w; if (h) *h = g_ext_h; if (seq) *seq = 0x80000000u ^ g_ext_seq; return g_ext_px; } /* b52 */
    if (w) *w = PPWEB_W; if (h) *h = PPWEB_H; if (seq) *seq = g_seq;
    return g_rgba;
}
void nsb_frame_unlock(void) { if (g_ui_locked) { g_ui_locked = 0; pthread_mutex_unlock(&g_mx); } }
void nsb_status(char *title, int tn, char *url, int un, int *loading, int *editable, char *value, int vn, char *err, int en) {
    if (title && tn) snprintf(title, tn, "%s", g_title);
    if (url && un) snprintf(url, un, "%s", g_url);
    if (loading) *loading = g_loading;
    if (editable) *editable = g_focus_edit;
    if (value && vn) snprintf(value, vn, "%s", g_focus_edit ? g_focus_val : "");
    if (err && en) err[0] = 0;
}
/* Fase 2 hooks (interaction / JS): accepted so the UI works; wired to litehtml + QuickJS later */
/* ---- b48: clicks, keys and typing are QUEUED for the engine thread. The log of build 48 showed the UI frozen for
 * 0.9 - 1.7 s per click on big pages (update_page waited on g_mx while the engine laid the page out): now the UI only
 * posts the event and returns; the engine runs it between its own jobs. */
#define PPWEB_EVQ 32
struct ppev { int type; int x, y, submit; char text[1024]; };   /* type 1 click, 2 key, 3 fill */
static struct ppev g_evq[PPWEB_EVQ];
static int g_evq_n = 0;
static void ev_post(int type, int x, int y, const char *text, int submit) {
    pthread_mutex_lock(&g_job_mx);
    if (g_evq_n < PPWEB_EVQ) {
        struct ppev *e = &g_evq[g_evq_n++];
        e->type = type; e->x = x; e->y = y; e->submit = submit;
        snprintf(e->text, sizeof e->text, "%s", text ? text : "");
    }
    g_want_paint = 1;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
static void open_href(const char *href) {   /* a link of the page, resolved against the current url */
    if (!href[0] || href[0] == '#' || !strncasecmp(href, "javascript:", 11)) return;
    char full[2200];
    resolve_url(g_url, href, full, sizeof full);
    nsb_open(full);
}
/* the engine thread: run the queued events (returns 1 if the page must be laid out again)
   b51: every input goes to the JS runtime - the click to the element under the point (litehtml's hit test ->
   data-ppid), with the page's handlers and the default action (links, forms, checkboxes...) in runtime.js */
static int ev_run(void) {
    struct ppev q[PPWEB_EVQ];
    int n;
    pthread_mutex_lock(&g_job_mx);
    n = g_evq_n; memcpy(q, g_evq, sizeof(q[0]) * (size_t)n); g_evq_n = 0;
    pthread_mutex_unlock(&g_job_mx);
    int changed = 0;
    for (int i = 0; i < n && !g_job_pending; i++) {
        pthread_mutex_lock(&g_mx);
        g_eng_holds_mx = 1;   /* b51: frame_redraw -> publish_frame must not re-lock */
        if (q[i].type == 1) {
            const int id = ppweb_hit(q[i].x, q[i].y + g_scroll);
            int fidx = -1;
            for (int k = 0; k < g_njsframes; k++) if (g_jsframes[k].ppid == id) fidx = k;
            if (fidx >= 0) {   /* b51: inside an interactive iframe */
                int fx = 0, fy = 0, fw = 0, fh = 0;
                if (ppweb_frame_box(id, &fx, &fy, &fw, &fh)) {
                    const int lx = q[i].x - fx, ly = q[i].y + g_scroll - fy;
                    const int fid_el = ppweb_frame_hit(id, lx, ly);
                    if (fid_el > 0) ppjs_frame_click(g_jsframes[fidx].fid, fid_el);
                    char fi2[1400];
                    g_focus_frame = ppjs_frame_focus_info(g_jsframes[fidx].fid, fi2, sizeof fi2) ? g_jsframes[fidx].fid : 0;
                    g_focus_edit = g_focus_frame != 0;
                    if (g_focus_edit) { const char *v = strstr(fi2, "\"value\":\""); g_focus_val[0] = 0; if (v) { v += 9; int o = 0; while (*v && *v != '"' && o < (int)sizeof g_focus_val - 1) { if (*v == '\\' && v[1]) v++; g_focus_val[o++] = *v++; } g_focus_val[o] = 0; } }
                    frame_redraw(fidx);
                }
                g_eng_holds_mx = 0;
                pthread_mutex_unlock(&g_mx);
                continue;
            }
            g_focus_frame = 0;
            if (g_js_ok && id > 0) ppjs_click(id);
            else if (!g_js_ok) { char href[2048] = ""; if (ppweb_click(q[i].x, q[i].y + g_scroll, href, sizeof href) && href[0]) { g_eng_holds_mx = 0; pthread_mutex_unlock(&g_mx); open_href(href); return 0; } }
            char fi[1400];
            g_focus_edit = g_js_ok ? ppjs_focus_info(fi, sizeof fi) : 0;
            if (g_focus_edit) {   /* {"editable":true,"value":"..."} - the value for the keyboard */
                const char *v = strstr(fi, "\"value\":\"");
                g_focus_val[0] = 0;
                if (v) { v += 9; int o = 0; while (*v && *v != '"' && o < (int)sizeof g_focus_val - 1) { if (*v == '\\' && v[1]) v++; g_focus_val[o++] = *v++; } g_focus_val[o] = 0; }
            }
        } else if (q[i].type == 2) {
            if (g_focus_frame) { ppjs_frame_key(g_focus_frame, q[i].text); for (int k = 0; k < g_njsframes; k++) if (g_jsframes[k].fid == g_focus_frame) frame_redraw(k); }
            else if (g_js_ok) ppjs_key(q[i].text);
        }
        else if (q[i].type == 3) {
            if (g_focus_frame) { ppjs_frame_type(g_focus_frame, q[i].text, q[i].submit); for (int k = 0; k < g_njsframes; k++) if (g_jsframes[k].fid == g_focus_frame) frame_redraw(k); }
            else if (g_js_ok) ppjs_type(q[i].text, q[i].submit);
            snprintf(g_focus_val, sizeof g_focus_val, "%s", q[i].text);
        }
        changed |= g_js_ok && ppjs_dirty();
        pthread_mutex_unlock(&g_mx);
    }
    return changed;
}
void nsb_click(int x, int y) { if (ext_on() && g_ext->click) { g_ext->click(x, y); return; } ev_post(1, x, y, NULL, 0); }
/* b48: hover - only a hit test, never a click (it ran the page's click handlers on every pointer move before), and never
   waits: while the engine works the last answer stays */
static char g_hover_href[2048] = "";
int  nsb_link_at(int x, int y, char *out, int n) {
    if (pthread_mutex_trylock(&g_mx) == 0) { ppweb_hover(x, y + g_scroll, g_hover_href, sizeof g_hover_href); pthread_mutex_unlock(&g_mx); }
    if (out && n) snprintf(out, n, "%s", g_hover_href);
    return g_hover_href[0] != 0;
}
void nsb_key(const char *key, int keycode) { (void)keycode; ev_post(2, 0, 0, key, 0); }   /* Fase 6: keydown / keyup */
void nsb_text(const char *utf8) { (void)utf8; }
void nsb_fill(const char *utf8, int submit) { snprintf(g_focus_val, sizeof g_focus_val, "%s", utf8 ? utf8 : ""); ev_post(3, 0, 0, utf8, submit); }
void nsb_scroll(int dx, int dy) {
    if (ext_on() && g_ext->scroll) { g_ext->scroll(dx, dy); return; }   /* b52 */
    (void)dx;
    g_scroll += dy;
    if (g_scroll < 0) g_scroll = 0;
    int maxs = g_doc_h - g_vh; if (maxs < 0) maxs = 0;
    if (g_scroll > maxs) g_scroll = maxs;
    if (g_scroll != g_painted_scroll) wake_engine();
}
void nsb_engine_cores(unsigned long long mask, int setsize) { (void)mask; (void)setsize; }
void nsb_cursor(int x, int y) { if (ext_on() && g_ext->move) g_ext->move(x, y); }   /* b52: pointer to WebKit */
/* b51: back / forward - first inside the page (pushState), then the list of pages */
static void hist_go(int d) {
    const int p = g_hist_pos + d;
    if (p < 0 || p >= g_hist_n) return;
    g_hist_pos = p;
    pthread_mutex_lock(&g_job_mx);
    snprintf(g_job_url, sizeof g_job_url, "%s", g_hist[p]);
    g_job_pending = 1; g_nav_how = 5;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
void nsb_back(void) {
    if (ext_on() && g_ext->back) { g_ext->back(); return; }   /* b52 */
    int done = 0;
    pthread_mutex_lock(&g_mx); if (g_js_ok) done = ppjs_back(); pthread_mutex_unlock(&g_mx);
    if (done) { g_click_dirty = 1; wake_engine(); return; }
    hist_go(-1);
}
void nsb_forward(void) {
    int done = 0;
    pthread_mutex_lock(&g_mx); if (g_js_ok) done = ppjs_forward(); pthread_mutex_unlock(&g_mx);
    if (done) { g_click_dirty = 1; wake_engine(); return; }
    hist_go(1);
}
void nsb_reload(void) { if (ext_on() && g_ext->reload) { g_ext->reload(); return; } if (g_url[0]) host_nav(g_url, 2, ""); }
int  nsb_can_back(void) { return g_hist_pos > 0; }
void nsb_set_desktop(int desktop) { g_desktop = desktop; if (g_url[0]) nsb_open(g_url); }
int  nsb_get_desktop(void) { return g_desktop; }
/* Fase 8: what the page wants played (a <video> / <audio> clicked or play()ed, a YouTube embed) goes out the same way a
   download does; the UI's media check opens it in the player ("inline" disposition, its file name) */
int  nsb_take_download(char *url, int ucap, char *cd, int ccap) {
    char m[4096];
    pthread_mutex_lock(&g_mx);
    int got = ppweb_take_media(m, sizeof m);
    if (!got && g_media_req[0]) { snprintf(m, sizeof m, "%s", g_media_req); g_media_req[0] = 0; got = 1; }   /* b51: play() / a click in the JS runtime */
    if (!got && g_copied_req[0]) {   /* b51: the page copied text: the UI's note + its next empty field */
        pthread_mutex_lock(&g_clip_mx); snprintf(url, ucap, "ppweb-copied:%s", g_copied_req); g_copied_req[0] = 0; pthread_mutex_unlock(&g_clip_mx);
        if (ccap) cd[0] = 0;
        pthread_mutex_unlock(&g_mx);
        return 1;
    }
    if (!got && g_pw_saved_note) { g_pw_saved_note = 0; snprintf(url, ucap, "ppweb-note:login"); if (ccap) cd[0] = 0; pthread_mutex_unlock(&g_mx); return 1; }
    if (!got && g_newtab_req[0]) {   /* b51: a new tab */
        snprintf(url, ucap, "ppweb-newtab:%s", g_newtab_req); g_newtab_req[0] = 0;
        if (ccap) cd[0] = 0;
        pthread_mutex_unlock(&g_mx);
        return 1;
    }
    if (!got && g_download_req[0]) {   /* b51: <a download> */
        snprintf(url, ucap, "%s", g_download_req); g_download_req[0] = 0;
        snprintf(cd, ccap, "attachment");
        pthread_mutex_unlock(&g_mx);
        return 1;
    }
    pthread_mutex_unlock(&g_mx);
    if (!got) return 0;
    if (!strncmp(m, "ppweb-youtube:", 14)) snprintf(url, ucap, "%s", m);
    else snprintf(url, ucap, "ppweb-media:%s", m);   /* from a <video> / <audio>: always the player, whatever its extension */
    const char *q = strchr(m, '?'); size_t n = q ? (size_t)(q - m) : strlen(m);
    const char *sl = m + n; while (sl > m && sl[-1] != '/') sl--;
    snprintf(cd, ccap, "inline; filename=\"%.*s\"", (int)(m + n - sl), sl);
    return 1;
}
void nsb_probe(void) { }
int  nsb_box(int *x, int *y, int *w, int *h) { (void)x; (void)y; (void)w; (void)h; return 0; }
static char g_eval_q[8192] = "";
void nsb_eval(const char *js) { pthread_mutex_lock(&g_mx); if (g_js_ok && js) ppjs_eval(js); pthread_mutex_unlock(&g_mx); g_click_dirty = 1; wake_engine(); (void)g_eval_q; }
int  nsb_eval_result(char *buf, int cap) { if (buf && cap) buf[0] = 0; return 0; }

/* ---- b51: moving with the pad's arrows between links, buttons and fields (spatial navigation) ----
 * dir 0 up, 1 right, 2 down, 3 left. The nearest element in that direction (distance along it + twice the sideways
 * offset), within about a screen; the page scrolls to show it. Returns 1 with its box in the frame (viewport
 * coordinates); 0 = nothing there (the UI scrolls instead). */
static int g_nav_x = -1, g_nav_y = 0, g_nav_w = 0, g_nav_h = 0;   /* the current one, page coordinates */
int nsb_focus_move(int dir, int *ox, int *oy, int *ow, int *oh) {
    enum { CAP = 4096 };
    static int xs[CAP], ys[CAP], ws[CAP], hs[CAP];
    pthread_mutex_lock(&g_mx);
    const int n = ppweb_focusables(xs, ys, ws, hs, CAP);
    const int vy0 = g_scroll, vy1 = g_scroll + g_vh;
    int cur_ok = g_nav_x >= 0 && g_nav_y + g_nav_h > vy0 - 40 && g_nav_y < vy1 + 40;   /* still on screen? */
    double cx, cy;
    if (cur_ok) { cx = g_nav_x + g_nav_w / 2.0; cy = g_nav_y + g_nav_h / 2.0; }
    else { cx = dir == 3 ? PPWEB_W : dir == 1 ? 0 : PPWEB_W / 2.0; cy = dir == 0 ? vy1 : vy0; }   /* from the edge it enters */
    int best = -1; double bs = 1e18;
    for (int i = 0; i < n; i++) {
        if (cur_ok && xs[i] == g_nav_x && ys[i] == g_nav_y && ws[i] == g_nav_w && hs[i] == g_nav_h) continue;
        const double ex = xs[i] + ws[i] / 2.0, ey = ys[i] + hs[i] / 2.0;
        double along, side;
        if (dir == 0) { along = cy - ey; side = fabs(ex - cx); if (!cur_ok && (ys[i] + hs[i] < vy0 || ys[i] > vy1)) continue; }
        else if (dir == 2) { along = ey - cy; side = fabs(ex - cx); if (!cur_ok && (ys[i] + hs[i] < vy0 || ys[i] > vy1)) continue; }
        else if (dir == 1) { along = ex - cx; side = fabs(ey - cy); if (ys[i] + hs[i] < vy0 || ys[i] > vy1) continue; }
        else { along = cx - ex; side = fabs(ey - cy); if (ys[i] + hs[i] < vy0 || ys[i] > vy1) continue; }
        if (cur_ok && along <= 2) continue;              /* behind or level */
        if (!cur_ok && along < -2) continue;
        if (along > g_vh * 1.5) continue;                /* too far: scroll first */
        const double score = along + side * 2.0;
        if (score < bs) { bs = score; best = i; }
    }
    if (best < 0) { pthread_mutex_unlock(&g_mx); return 0; }
    g_nav_x = xs[best]; g_nav_y = ys[best]; g_nav_w = ws[best]; g_nav_h = hs[best];
    /* bring it on screen */
    int ns = g_scroll;
    if (g_nav_y < g_scroll + 20) ns = g_nav_y - 40;
    else if (g_nav_y + g_nav_h > g_scroll + g_vh - 20) ns = g_nav_y + g_nav_h - g_vh + 60;
    if (ns < 0) ns = 0;
    { int maxs = g_doc_h - g_vh; if (maxs < 0) maxs = 0; if (ns > maxs) ns = maxs; }
    g_scroll = ns;
    *ox = g_nav_x; *oy = g_nav_y - g_scroll; *ow = g_nav_w; *oh = g_nav_h;
    pthread_mutex_unlock(&g_mx);
    wake_engine();
    return 1;
}
void nsb_focus_reset(void) { g_nav_x = -1; }   /* the pointer moved / a new page: start from the screen again */

/* b51: the page's sound (videos playing in it): 48 kHz stereo float for PS Play's mixer */
int  ppwa_active(void);                    /* b52: ppweb_webaudio.cpp */
void ppwa_mix(float *out, int frames);
/* the page's sound: <video> / <audio> and (b52) the Web Audio voices, added together */
int nsb_audio_take(float *out, int max_frames) {
    int n = ppmedia_audio_take(out, max_frames);
    if (ppwa_active()) {
        if (n < max_frames) { memset(out + n * 2, 0, (size_t)(max_frames - n) * 2 * sizeof(float)); n = max_frames; }
        ppwa_mix(out, n);
    }
    return n;
}
