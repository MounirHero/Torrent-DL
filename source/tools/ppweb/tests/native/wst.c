#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
static volatile int g_run = 1;
static void wake_engine(void) {}
static int ck_get(const char *u, char *o, int c) { (void)u; o[0] = 0; return 0; }
static void pp_log_write(const char *a, const char *b, const char *f, ...) { (void)a; (void)b; printf("log: %s\n", f); }
void ppjs_ws_event(int id, int kind, const char *data, int len, int code) { printf("event id=%d kind=%d len=%d code=%d data=%.*s\n", id, kind, len, code, kind == 3 ? 0 : len, data ? data : ""); }
/* ---- b51: WebSocket - one thread per socket (libcurl 8.18, CONNECT_ONLY=2 + curl_ws_*): what comes in is queued
 * for the engine thread (ppjs_ws_event), what the page sends is queued for the socket's thread */
#include <curl/curl.h>
#ifndef PPHOST
#define PPHOST
#endif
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
int main(void) {
    host_ws_open(1, "ws://127.0.0.1:8765/", "", "https://t.test");
    for (int i = 0; i < 20; i++) { usleep(100000); ws_deliver(); if (i == 5) { host_ws_send(1, "ping from ppweb", 15, 0); unsigned char bin[4] = {1, 2, 3, 0}; host_ws_send(1, (const char *)bin, 4, 1); } if (i == 12) host_ws_close(1, 1000); }
    return 0;
}
