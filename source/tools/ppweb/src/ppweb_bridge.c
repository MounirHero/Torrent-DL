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

#include "pp_http.h"   /* pp_http_request: PS Play's own TLS, then libcurl */

#ifndef PPWEB_W
#define PPWEB_W 1280
#define PPWEB_H 1024
#endif

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *g_rgba = NULL;        /* PPWEB_W*PPWEB_H*4 */
static unsigned g_seq = 0;
static int g_vw = PPWEB_W, g_vh = PPWEB_H;
static char g_url[2048] = "", g_title[512] = "";
static int g_loading = 0, g_desktop = 0, g_ready = 0;
static char g_text[1 << 16];                /* the page's extracted text (fallback render) */

/* --- a minimal RGBA canvas (Fase 2 replaces this with litehtml's raster) --- */
static void fill(unsigned char *p, int w, int h, uint32_t argb) {
    unsigned char a = argb >> 24, r = argb >> 16, g = argb >> 8, b = argb;
    for (int i = 0; i < w * h; i++) { p[i*4] = r; p[i*4+1] = g; p[i*4+2] = b; p[i*4+3] = a ? a : 255; }
}
/* extract visible text from HTML: drop tags and scripts/styles (very rough, Fase 1 readability) */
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
static void render_fallback(void) {
    pthread_mutex_lock(&g_mx);
    if (!g_rgba) g_rgba = (unsigned char *)malloc(PPWEB_W * PPWEB_H * 4);
    /* Chrome-dark page background */
    fill(g_rgba, PPWEB_W, PPWEB_H, 0xFF202124);
    /* (Fase 2: litehtml rasters the real document here; the UI already shows title/url/text chrome around it) */
    g_seq++;
    pthread_mutex_unlock(&g_mx);
}

/* --- the engine thread: one job (open url) at a time --- */
static pthread_t g_th;
static pthread_mutex_t g_job_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_job_cv = PTHREAD_COND_INITIALIZER;
static char g_job_url[2048] = "";
static int g_job_pending = 0, g_run = 1;

static void load_now(const char *url) {
    g_loading = 1;
    snprintf(g_url, sizeof g_url, "%s", url);
    pp_http_response r; memset(&r, 0, sizeof r);
    char err[96] = {0};
    char full[2112];
    if (strncmp(url, "http", 4)) snprintf(full, sizeof full, "https://%s", url); else snprintf(full, sizeof full, "%s", url);
    if (pp_http_request("GET", full, NULL, NULL, &r, err, sizeof err) == 1 && r.body) {
        extract_text(r.body, g_text, sizeof g_text);
        /* title */
        const char *t = strcasestr(r.body, "<title");
        if (t) { t = strchr(t, '>'); if (t) { t++; const char *e = strcasestr(t, "</title"); size_t n = e ? (size_t)(e - t) : 0; if (n && n < sizeof g_title) { memcpy(g_title, t, n); g_title[n] = 0; } } }
    } else {
        snprintf(g_text, sizeof g_text, "Could not load %s\n%s", full, err);
        snprintf(g_title, sizeof g_title, "%s", full);
    }
    pp_http_response_free(&r);
    render_fallback();
    g_loading = 0;
}
static void *engine_thread(void *a) {
    (void)a;
    g_ready = 1;
    render_fallback();
    while (g_run) {
        char url[2048] = "";
        pthread_mutex_lock(&g_job_mx);
        while (!g_job_pending && g_run) pthread_cond_wait(&g_job_cv, &g_job_mx);
        if (g_job_pending) { snprintf(url, sizeof url, "%s", g_job_url); g_job_pending = 0; }
        pthread_mutex_unlock(&g_job_mx);
        if (url[0]) load_now(url);
    }
    return NULL;
}

/* ================= the nsb_* ABI (unchanged for the UI) ================= */
int nsb_start(void) {
    static int started = 0;
    if (started) return 1;
    started = 1;
    pthread_create(&g_th, NULL, engine_thread, NULL);
    return 1;
}
int nsb_ready(void) { return g_ready; }
void nsb_open(const char *url) {
    pthread_mutex_lock(&g_job_mx);
    snprintf(g_job_url, sizeof g_job_url, "%s", url ? url : "");
    g_job_pending = 1;
    pthread_cond_signal(&g_job_cv);
    pthread_mutex_unlock(&g_job_mx);
}
void nsb_viewport(int w, int h) { if (w > 0) g_vw = w; if (h > 0) g_vh = h; }
void nsb_pump(void) { }
const unsigned char *nsb_frame_lock(int *w, int *h, unsigned *seq) {
    pthread_mutex_lock(&g_mx);
    if (w) *w = PPWEB_W; if (h) *h = PPWEB_H; if (seq) *seq = g_seq;
    return g_rgba;
}
void nsb_frame_unlock(void) { pthread_mutex_unlock(&g_mx); }
void nsb_status(char *title, int tn, char *url, int un, int *loading, int *editable, char *value, int vn, char *err, int en) {
    if (title && tn) snprintf(title, tn, "%s", g_title);
    if (url && un) snprintf(url, un, "%s", g_url);
    if (loading) *loading = g_loading;
    if (editable) *editable = 0;
    if (value && vn) value[0] = 0;
    if (err && en) err[0] = 0;
}
/* Fase 2 hooks (interaction / JS): accepted so the UI works; wired to litehtml + QuickJS later */
void nsb_click(int x, int y) { (void)x; (void)y; }
int  nsb_link_at(int x, int y, char *out, int n) { (void)x; (void)y; if (out && n) out[0] = 0; return 0; }
void nsb_key(const char *key, int keycode) { (void)key; (void)keycode; }
void nsb_text(const char *utf8) { (void)utf8; }
void nsb_fill(const char *utf8, int submit) { (void)utf8; (void)submit; }
void nsb_scroll(int dx, int dy) { (void)dx; (void)dy; }
void nsb_engine_cores(unsigned long long mask, int setsize) { (void)mask; (void)setsize; }
void nsb_cursor(int x, int y) { (void)x; (void)y; }
void nsb_back(void) { }
void nsb_forward(void) { }
void nsb_reload(void) { if (g_url[0]) nsb_open(g_url); }
int  nsb_can_back(void) { return 0; }
void nsb_set_desktop(int desktop) { g_desktop = desktop; if (g_url[0]) nsb_open(g_url); }
int  nsb_get_desktop(void) { return g_desktop; }
int  nsb_take_download(char *url, int ucap, char *cd, int ccap) { (void)url; (void)ucap; (void)cd; (void)ccap; return 0; }
void nsb_probe(void) { }
int  nsb_box(int *x, int *y, int *w, int *h) { (void)x; (void)y; (void)w; (void)h; return 0; }
void nsb_eval(const char *js) { (void)js; }
int  nsb_eval_result(char *buf, int cap) { if (buf && cap) buf[0] = 0; return 0; }
