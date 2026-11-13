/* Web History externs */
extern char g_web_history[15][512];
extern int g_web_history_count;
extern void web_history_add(const char *url);
extern void web_history_load(void);
extern void web_history_save(void);
#define WEB_HISTORY_MAX 15

#include "pp_version.h"
#include "webui_panel3.h"   /* v1.005 b38: WEBUI3_PANEL, the new control panel at /panel */
#include "webui_panel4.h"   /* b100: WEBUI4_PANEL, the control panel (concept C) at / and /panel; panel3 at /panel3 */
#include "pp_sysbrowser.h"
#include "pp_iptv.h"
#include <stdint.h>

#include "pp_webui.h"
#include "pp_bt_download.h"
#include "pp_torrent_search.h"
#include "pp_logo_data.h"
#include "qr_lib.h"
#include "pp_pegasus_catalog.h"
#include "webui_v2.h"
#include "pp_epg.h" /* v8.80: TV guide for the web panel */ /* v8.78: the new web panel (webui/) */
#include "webui_index.h"
#include "pp_smb.h" /* v8.49 */
#include "pp_nfs.h" /* v8.52 */
#include "pp_sftp.h" /* v8.53 */
#include "webui_sw.h" /* v8.46 */
#include "webui_style.h"
#include "webui_appjs.h"
#include "pp_dl_engine.h"
#include "pp_sponsorblock.h"
#include "pp_cfproxy.h"
#include "pp_log.h"

/* Invio payload verso l'elfldr locale (porta 9021) e colore accento app */
extern int pp_payload_send(const char *ip, int port, const char *elf_path);
extern uint32_t pp_theme_accent_color(void);

#include <arpa/inet.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
const char *ppapp_base(void); /* v10.03 */
const char *ppdata_root(void); /* v1.005: real data root for the PIN file */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
/* strcasestr in <strings.h> su BSD/PS5 */
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define PP_WEBUI_QUEUE 16
#define PP_WEBUI_REQ   (8 * 1024 * 1024)   /* 1MB — upload file senza limiti */

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static int g_listen = -1;
static int g_run;
static int g_started;
static char g_url[96];

static pp_webui_cmd g_queue[PP_WEBUI_QUEUE];
static int g_qhead, g_qtail;

static char g_title[256] = "IDLE";
static int g_playing;
static double g_pos, g_dur;

/* ------------------------------------------------------------------ */

static int find_local_ip(char *out, size_t outsz)
{
    struct ifaddrs *ifs = NULL;
    struct ifaddrs *ifa;
    int found = -1;

    if (getifaddrs(&ifs) != 0 || !ifs)
        return -1;
    for (ifa = ifs; ifa; ifa = ifa->ifa_next) {
        struct in_addr a;
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK))
            continue;
        a = ((struct sockaddr_in *)ifa->ifa_addr)->sin_addr;
        if (!inet_ntop(AF_INET, &a, out, (socklen_t)outsz))
            continue;
        found = 0;
        break;
    }
    freeifaddrs(ifs);
    return found;
}

int pp_webui_local_ip(char *out, size_t outsz)
{
    return find_local_ip(out, outsz);
}

extern char pp_webui_ip[32];

/* v101.104: re-resolve dell'IP console e aggiornamento di g_url/pp_webui_ip.
 * Al boot la rete spesso non e' ancora su -> g_url restava "http://0.0.0.0:2124"
 * per tutta la sessione e i QR deep-link puntavano a 0.0.0.0. */
void pp_webui_refresh_ip(void)
{
    char ip[64] = {0};
    if (find_local_ip(ip, sizeof(ip)) != 0 || !ip[0])
        return;
    pthread_mutex_lock(&g_mtx);
    if (!g_url[0] || !strncmp(g_url, "http://0.0.0.0", 14))
        snprintf(g_url, sizeof(g_url), "http://%s:%d", ip, PP_WEBUI_PORT);
    pthread_mutex_unlock(&g_mtx);
    snprintf(pp_webui_ip, sizeof(pp_webui_ip), "%s", ip);
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *in, char *out, int cap)
{
    int o = 0;

    for (; in && *in && o < cap - 1; in++) {
        if (*in == '+') {
            out[o++] = ' ';
        } else if (*in == '%' && hexval(in[1]) >= 0 && hexval(in[2]) >= 0) {
            out[o++] = (char)(hexval(in[1]) * 16 + hexval(in[2]));
            in += 2;
        } else {
            out[o++] = *in;
        }
    }
    out[o] = 0;
}

/* Estrae il parametro name= dalla query, gia' decodificato. */
static int query_param(const char *query, const char *name, char *out, int cap)
{
    char key[64];
    const char *p;
    int klen;

    out[0] = 0;
    if (!query)
        return 0;
    klen = snprintf(key, sizeof(key), "%s=", name);

    p = query;
    while (p && *p) {
        if (strncmp(p, key, (size_t)klen) == 0) {
            const char *v = p + klen;
            const char *e = strchr(v, '&');
            int n = e ? (int)(e - v) : (int)strlen(v);
            if (n >= 65536) n = 65535;
            char *raw = (char *)malloc(n + 1);
            if (!raw) return 0;
            memcpy(raw, v, (size_t)n);
            raw[n] = 0;
            url_decode(raw, out, cap);
            free(raw);
            return 1;
        }
        p = strchr(p, '&');
        if (p)
            p++;
    }
    return 0;
}

static void queue_push(int type, const char *arg)
{
    int next;

    pthread_mutex_lock(&g_mtx);
    next = (g_qtail + 1) % PP_WEBUI_QUEUE;
    if (next != g_qhead) {              /* coda piena: si scarta, mai bloccare */
        g_queue[g_qtail].type = type;
        snprintf(g_queue[g_qtail].arg, sizeof(g_queue[g_qtail].arg), "%s",
                 arg ? arg : "");
        g_qtail = next;
    }
    pthread_mutex_unlock(&g_mtx);
}

/* v101.97: entry point pubblico per il server secondario (browser-remote):
 * i suoi comandi finiscono nella STESSA coda ritirata dal main loop. */
void pp_webui_push_cmd(int type, const char *arg)
{
    queue_push(type, arg);
}

int pp_webui_poll(pp_webui_cmd *out)
{
    int got = 0;

    if (!out)
        return 0;
    pthread_mutex_lock(&g_mtx);
    if (g_qhead != g_qtail) {
        memcpy(out, &g_queue[g_qhead], sizeof(*out));
        g_qhead = (g_qhead + 1) % PP_WEBUI_QUEUE;
        got = 1;
    }
    pthread_mutex_unlock(&g_mtx);
    return got;
}

/* v101.97: lettura stato per il /status del server secondario. */
void pp_webui_get_status(char *title, size_t tsz, int *playing,
                         double *position, double *duration)
{
    pthread_mutex_lock(&g_mtx);
    if (title && tsz) snprintf(title, tsz, "%s", g_title);
    if (playing)  *playing  = g_playing;
    if (position) *position = g_pos;
    if (duration) *duration = g_dur;
    pthread_mutex_unlock(&g_mtx);
}

void pp_webui_set_status(const char *title, int playing,
                         double position, double duration)
{
    pthread_mutex_lock(&g_mtx);
    if (title && title[0])
        snprintf(g_title, sizeof(g_title), "%s", title);
    g_playing = playing;
    g_pos = position;
    g_dur = duration;
    pthread_mutex_unlock(&g_mtx);
}

/* ------------------------------------------------------------------ */
/* risposte                                                            */
/* ------------------------------------------------------------------ */

static void send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;

    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        sent += (size_t)n;
    }
}


/* v8.03: scrive/sostituisce k=v in un file chiave=valore (services.cfg) */
static int svc_cfg_set(const char *path, const char *k, const char *v)
{
    FILE *in = fopen(path, "r");
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *out = fopen(tmp, "w");
    if (!out) { if (in) fclose(in); return -1; }
    const size_t kl = strlen(k);
    int done = 0;
    char line[1024];
    if (in) {
        while (fgets(line, sizeof(line), in)) {
            if (strncmp(line, k, kl) == 0 && line[kl] == '=') {
                if (v[0]) fprintf(out, "%s=%s\n", k, v);
                done = 1;
            } else
                fputs(line, out);
        }
        fclose(in);
    }
    if (!done && v[0]) fprintf(out, "%s=%s\n", k, v);
    fclose(out);
    return rename(tmp, path);
}


/* ---- v8.14: phone companion state (written by the app, read by /phone) ---- */
static pthread_mutex_t g_phone_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_phone_text[1024];
static int g_phone_text_new = 0;
static char g_now_title[256], g_now_url[1024];
static int g_now_pos = 0, g_now_dur = 0, g_now_playing = 0;
#define PHONE_EV 16
static char g_ev[PHONE_EV][200];
static int g_ev_seq = 0;
void pp_webui_set_now(const char *title, const char *url, int pos, int dur, int playing)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_now_title, sizeof(g_now_title), "%s", title ? title : "");
    snprintf(g_now_url, sizeof(g_now_url), "%s", url ? url : "");
    g_now_pos = pos; g_now_dur = dur; g_now_playing = playing;
    pthread_mutex_unlock(&g_phone_mx);
}
static char g_clip[1200]; /* v8.24: console -> phone clipboard */
void pp_webui_set_clip(const char *text)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_clip, sizeof(g_clip), "%s", text ? text : "");
    pthread_mutex_unlock(&g_phone_mx);
}
void pp_webui_push_event(const char *text)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_ev[g_ev_seq % PHONE_EV], sizeof(g_ev[0]), "%s", text ? text : "");
    ++g_ev_seq;
    pthread_mutex_unlock(&g_phone_mx);
}
/* ---- v10.02: the sign-in form active on the console, filled from the phone / PC (/signin) ---- */
static char g_form_json[4096] = "{\"active\":false}";
static char g_form_vals[4096];
static int g_form_new = 0;
void pp_webui_set_form(const char *json)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_form_json, sizeof g_form_json, "%s", json && json[0] ? json : "{\"active\":false}");
    pthread_mutex_unlock(&g_phone_mx);
}
/* the submitted values, separated by 0x1F; 1 if a new submission was taken */
/* v10.03: the phone verification (/verify) */
static char g_verify_url[2048], g_verify_label[512], g_verify_link[2048];
static int g_verify_new;
void pp_webui_set_verify(const char *url, const char *label)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_verify_url, sizeof g_verify_url, "%s", url ? url : "");
    snprintf(g_verify_label, sizeof g_verify_label, "%s", label ? label : "");
    g_verify_new = 0;
    pthread_mutex_unlock(&g_phone_mx);
}
int pp_webui_take_verify(char *out, int cap)
{
    int got = 0;
    pthread_mutex_lock(&g_phone_mx);
    if (g_verify_new) { snprintf(out, (size_t)cap, "%s", g_verify_link); g_verify_new = 0; got = 1; }
    pthread_mutex_unlock(&g_phone_mx);
    return got;
}
int pp_webui_take_form(char *out, int cap)
{
    int got = 0;
    pthread_mutex_lock(&g_phone_mx);
    if (g_form_new && out && cap > 0) { snprintf(out, (size_t)cap, "%s", g_form_vals); g_form_new = 0; got = 1; }
    pthread_mutex_unlock(&g_phone_mx);
    return got;
}
int pp_webui_take_text(char *out, int cap)
{
    int got = 0;
    pthread_mutex_lock(&g_phone_mx);
    if (g_phone_text_new && out && cap > 0) { snprintf(out, (size_t)cap, "%s", g_phone_text); g_phone_text_new = 0; got = 1; }
    pthread_mutex_unlock(&g_phone_mx);
    return got;
}
static void json_esc(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 7 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

/* ---- v8.18: media server page ---- */
static int media_is_av(const char *n) /* 1 video, 2 music, 0 other */
{
    const char *d = strrchr(n, '.');
    if (!d) return 0;
    static const char *const vid[] = {".mp4", ".m4v", ".mkv", ".mov", ".avi", ".webm", ".ts", ".m2ts", NULL};
    static const char *const aud[] = {".mp3", ".flac", ".m4a", ".aac", ".ogg", ".opus", ".wav", NULL};
    for (int i = 0; vid[i]; i++) if (!strcasecmp(d, vid[i])) return 1;
    for (int i = 0; aud[i]; i++) if (!strcasecmp(d, aud[i])) return 2;
    return 0;
}
static void media_scan(const char *dir, int depth, char **out, size_t *len, size_t *cap, int *count)
{
    if (depth > 3 || *count >= 600) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && *count < 600) {
        if (e->d_name[0] == '.') continue;
        if (!strcmp(e->d_name, "cache") || !strcmp(e->d_name, "logs") || !strcmp(e->d_name, "covers")) continue;
        char p[700];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { media_scan(p, depth + 1, out, len, cap, count); continue; }
        const int kind = media_is_av(e->d_name);
        if (!kind) continue;
        char enc[2100], row[3600], nm[600];
        size_t o = 0;
        for (const char *c = p; *c && o + 4 < sizeof(enc); c++) {
            if (isalnum((unsigned char)*c) || strchr("/-_.", *c)) enc[o++] = *c;
            else o += (size_t)snprintf(enc + o, sizeof(enc) - o, "%%%02X", (unsigned char)*c);
        }
        enc[o] = 0;
        o = 0;
        for (const char *c = e->d_name; *c && o + 6 < sizeof(nm); c++) {
            if (*c == '<') { memcpy(nm + o, "&lt;", 4); o += 4; }
            else if (*c == '&') { memcpy(nm + o, "&amp;", 5); o += 5; }
            else nm[o++] = *c;
        }
        nm[o] = 0;
        snprintf(row, sizeof(row),
                 "<div class='r'><span class='i'>%s</span><div><b>%s</b><small>%.1f MB</small>"
                 "<a href='/api/fs/get?inline=1&amp;path=%s'>Play</a>"
                 "<a href='vlc://' onclick=\"this.href='vlc://'+location.host+'/api/fs/get?inline=1&path=%s'\">VLC</a></div></div>",
                 kind == 2 ? "&#9835;" : "&#9654;", nm, st.st_size / 1048576.0, enc, enc);
        size_t rl = strlen(row);
        if (*len + rl + 1 > *cap) {
            size_t nc = (*cap + rl) * 2;
            char *nb = (char *)realloc(*out, nc);
            if (!nb) break;
            *out = nb; *cap = nc;
        }
        memcpy(*out + *len, row, rl + 1);
        *len += rl;
        (*count)++;
    }
    closedir(d);
}

static void reply(int fd, const char *status, const char *ctype,
                  const char *body)
{
    char head[384];
    size_t blen = body ? strlen(body) : 0;

    snprintf(head, sizeof(head),
             "HTTP/1.1 %s\r\n"
             "Content-Type: %s\r\n"
             "Content-Length: %zu\r\n"
             "Access-Control-Allow-Origin: *\r\n"
             "Cache-Control: no-store\r\n"
             "Connection: close\r\n\r\n",
             status, ctype, blen);
    send_all(fd, head, strlen(head));
    if (blen)
        send_all(fd, body, blen);
}

#define PS_PLAY_DATA "/data/ps_play"
#define PS_PLAY_ROOT PS_PLAY_DATA
#define PS_PLAY_IPTV PS_PLAY_DATA "/iptv"
#define PS_PLAY_CFG  PS_PLAY_ROOT "/config"
#define PS_PLAY_PAY  PS_PLAY_ROOT "/payloads"
#define PS_PLAY_ROMS PS_PLAY_ROOT "/roms"
#define PS_PLAY_DB   PS_PLAY_ROOT "/db"

static __thread char *g_body_start = NULL; /* v7.25: per thread (connessioni parallele) */
char pp_webui_ip[32] = {0};
volatile int g_webui_want_bckscan = 0;   /* v1.005 b38: /api/status found no bckscan - the app starts it */
volatile uint32_t g_webui_pad_bits = 0;
volatile uint8_t g_webui_pad_lx = 0x80, g_webui_pad_ly = 0x80, g_webui_pad_rx = 0x80, g_webui_pad_ry = 0x80;

static void save_text_to_file(const char *path, const char *content)
{
    char dir[512];
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = 0;
    char *last_slash = strrchr(dir, '/');
    if (last_slash) {
        *last_slash = 0;
        mkdir(dir, 0777);
    }
    /* v101.97: scrittura atomica (.tmp + rename) — un crash o un reset a
     * meta' scrittura non corrompe piu' le configurazioni */
    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        size_t left = strlen(content);
        const char *wp = content;
        while (left) {
            ssize_t w = write(fd, wp, left);
            if (w <= 0) break;
            wp += w; left -= (size_t)w;
        }
        close(fd);
        if (!left) rename(tmp, path);
        else unlink(tmp);
    }
}

/* Cerca un header HTTP in modo case-insensitive e ne restituisce il valore.
 * req e' il buffer grezzo; out deve essere NULL per "not found". */
static const char *find_header(const char *req, const char *name, char *out, int cap)
{
    size_t nl = strlen(name);
    const char *p = req;
    while (p && *p) {
        const char *eol = strstr(p, "\r\n");
        if (!eol) break;
        if ((size_t)(eol - p) > nl && p[nl] == ':' &&
            strncasecmp(p, name, nl) == 0) {
            const char *v = p + nl + 1;
            while (*v == ' ') v++;
            int vlen = (int)(eol - v);
            if (vlen >= cap) vlen = cap - 1;
            if (vlen > 0) memcpy(out, v, vlen);
            out[vlen < 0 ? 0 : vlen] = 0;
            return out;
        }
        p = eol + 2;
    }
    return NULL;
}


static int wui_write_all(int fd, const void *buf, size_t len);

static void wui_sanitize_name(char *fn); /* v8.97: defined below */
static void wui_filename_decode(const char *req, char *fn, int cap);
static void handle_upload_chunk(int fd, char *req, ssize_t n, const char *dest_dir)
{
    char cl_buf[32] = {0}, fn_buf[256] = {0}, idx_buf[32] = {0}, total_buf[32] = {0};
    
    const char *have_len = find_header(req, "content-length", cl_buf, sizeof(cl_buf));
    int content_len = have_len ? atoi(cl_buf) : 0;
    if (content_len < 0 || content_len > 4 * 1024 * 1024) {
        reply(fd, "400 Bad Request", "text/plain", "chunk too large (max 4MB)\n");
        return;
    }
    
    if (!find_header(req, "x-filename", fn_buf, sizeof(fn_buf)) &&
        !find_header(req, "X-Filename", fn_buf, sizeof(fn_buf))) {
        reply(fd, "400 Bad Request", "text/plain", "missing X-Filename\n");
        return;
    }
    
    if (!find_header(req, "x-chunk-index", idx_buf, sizeof(idx_buf)) &&
        !find_header(req, "X-Chunk-Index", idx_buf, sizeof(idx_buf))) {
        reply(fd, "400 Bad Request", "text/plain", "missing X-Chunk-Index\n");
        return;
    }
    
    if (!find_header(req, "x-total-chunks", total_buf, sizeof(total_buf)) &&
        !find_header(req, "X-Total-Chunks", total_buf, sizeof(total_buf))) {
        reply(fd, "400 Bad Request", "text/plain", "missing X-Total-Chunks\n");
        return;
    }
    
    wui_filename_decode(req, fn_buf, sizeof(fn_buf)); /* v8.97 */
    wui_sanitize_name(fn_buf);
    char filename[256];
    snprintf(filename, sizeof(filename), "%s", fn_buf);
    
    char fullpath[512];
    if (strcmp(dest_dir, "roms") == 0) {
        /* v100.39: cartella unificata — niente subfolder per-estensione */
        snprintf(fullpath, sizeof(fullpath), "/data/ps_play/roms/%s", filename);
        mkdir("/data/ps_play/roms", 0777);
    } else {
        snprintf(fullpath, sizeof(fullpath), PS_PLAY_PAY "/%s", filename);
    }
    
    char dir[512];
    strncpy(dir, fullpath, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = 0;
    char *last_slash = strrchr(dir, '/');
    if (last_slash) {
        *last_slash = 0;
        mkdir(dir, 0777);
    }
    
    int outfd = open(fullpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (outfd < 0) {
        reply(fd, "500 Error", "text/plain", "cannot create file\n");
        return;
    }
    
    /* FIX: g_body_start (l'header e' \0-terminato: strstr non funzionava) */
    char *body = g_body_start;
    int body_in_req = (int)(n - (body - req));
    if (body_in_req < 0) body_in_req = 0;
    if (body_in_req > content_len) body_in_req = content_len;
    if (body_in_req > 0)
        wui_write_all(outfd, body, (size_t)body_in_req);

    int remaining = content_len - body_in_req;
    char small_buf[4096];
    while (remaining > 0) {
        int to_read = remaining < (int)sizeof(small_buf) ? remaining : (int)sizeof(small_buf);
        ssize_t r;
        do { r = recv(fd, small_buf, (size_t)to_read, 0); } while (r < 0 && errno == EINTR);
        if (r <= 0) break;
        wui_write_all(outfd, small_buf, (size_t)r);
        remaining -= (int)r;
    }
    close(outfd);
    
    int chunk_idx = atoi(idx_buf);
    int total_chunks = atoi(total_buf);
    char resp[128];
    if (chunk_idx == total_chunks - 1) {
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"done\":true}\n");
    } else {
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"chunk\":%d}\n", chunk_idx);
    }
    reply(fd, "200 OK", "application/json", resp);
}

/* ==========================================================================
 * Upload streaming (W2)
 * Nessun Content-Length obbligatorio: chunked / Content-Length / fino a EOF.
 * Nessun limite artificiale di dimensione. Nome file libero (sanitizzato
 * solo contro path traversal). Multipart/form-data gestito in streaming.
 * ========================================================================== */
static int wui_write_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    while (len) {
        ssize_t w = write(fd, p, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        p += w; len -= (size_t)w;
    }
    return 0;
}

static void wui_sanitize_name(char *fn) /* v8.97: keeps the original name - only what a name cannot hold changes */
{
    for (char *p = fn; *p; p++)
        if (*p == '/' || *p == '\\' || (unsigned char)*p < 0x20)
            *p = '_';
    while (fn[0] == ' ')
        memmove(fn, fn + 1, strlen(fn));
    if (!fn[0] || !strcmp(fn, ".") || !strcmp(fn, ".."))
        snprintf(fn, 256, "upload-%lld.bin", (long long)time(NULL));
}
/* v8.97: USB drives (exFAT/FAT) cannot hold these characters */
static void wui_fat_name(char *fn)
{
    for (char *p = fn; *p; p++)
        if (strchr(":*?\"<>|", *p)) *p = '_';
}
/* v8.97: the panel sends X-Filename percent-encoded (any language, any symbol) with X-Filename-Encoding: uri */
static void wui_filename_decode(const char *req, char *fn, int cap)
{
    char enc[16] = {0};
    if (find_header(req, "x-filename-encoding", enc, sizeof(enc)) && !strncasecmp(enc, "uri", 3))
    {
        char raw[512];
        snprintf(raw, sizeof raw, "%s", fn);
        url_decode(raw, fn, cap);
    }
}
/* v8.97: only a ".." path component is refused (a ".." inside a name is fine) */
static int wui_has_dotdot(const char *p)
{
    for (const char *s = p; *s;)
    {
        const char *e = strchr(s, '/');
        const size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l == 2 && s[0] == '.' && s[1] == '.') return 1;
        if (!e) break;
        s = e + 1;
    }
    return 0;
}
/* v8.97: "dir/base (2).ext" - the first free name */
static void wui_unique(const char *dir, const char *name, char *out, size_t cap)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    for (int k = 2; k < 1000; k++)
    {
        snprintf(out, cap, "%s/%.*s (%d)%s", dir, (int)(dot - name), name, k, dot);
        if (access(out, F_OK) != 0) return;
    }
}

typedef struct {
    int fd;
    const char *buf;   /* dati gia' ricevuti con l'header (in req) */
    ssize_t len;       /* byte rimasti in buf */
    char tmp[65536];   /* refill dal socket */
    ssize_t tlen, tpos;
    int eof;
} wui_src;

/* Legge fino a 'want' byte; restituisce quanti letti (0 = EOF) e *out. */
static ssize_t wui_read(wui_src *s, char **out, size_t want)
{
    if (s->len > 0) {
        ssize_t g = (ssize_t)want < s->len ? (ssize_t)want : s->len;
        *out = (char *)s->buf;
        s->buf += g;
        s->len -= g;
        return g;
    }
    if (s->eof) return 0;
    ssize_t n;
    size_t ask = want < sizeof(s->tmp) ? want : sizeof(s->tmp);
    do { n = recv(s->fd, s->tmp, ask, 0); } while (n < 0 && errno == EINTR);
    if (n <= 0) { s->eof = 1; return 0; }
    *out = s->tmp;
    return n;
}

static int wui_getc(wui_src *s, char *out)
{
    if (s->len > 0) { *out = *s->buf++; s->len--; return 1; }
    if (s->tpos < s->tlen) { *out = s->tmp[s->tpos++]; return 1; }
    if (s->eof) return 0;
    ssize_t n;
    do { n = recv(s->fd, s->tmp, sizeof(s->tmp), 0); } while (n < 0 && errno == EINTR);
    if (n <= 0) { s->eof = 1; return 0; }
    s->tlen = n; s->tpos = 0;
    return wui_getc(s, out);
}

/* Copia N byte (N<0 = fino a EOF) dalla sorgente al file. */
static long wui_copy_exact(int outfd, wui_src *s, long nbytes)
{
    long total = 0;
    char *blk;
    for (;;) {
        size_t want = 65536;
        if (nbytes >= 0 && (long)want > nbytes - total)
            want = (size_t)(nbytes - total);
        if (nbytes >= 0 && total >= nbytes) break;
        ssize_t got = wui_read(s, &blk, want);
        if (got <= 0) break;
        if (wui_write_all(outfd, blk, (size_t)got) != 0) break;
        total += got;
    }
    return total;
}

/* Multipart in streaming: scrive il body della parte file, fermandosi
 * al boundary. Gestisce il boundary che attraversa i blocchi. */
static long wui_copy_multipart(int outfd, wui_src *s, const char *boundary)
{
    size_t bl = strlen(boundary);
    size_t keep = bl + 8;
    char *win = (char *)malloc(65536 + keep);
    if (!win) return -1;
    size_t hlen = 0, cap = 65536 + keep;
    long total = 0;
    int done = 0;
    while (!done) {
        char *blk;
        ssize_t got = wui_read(s, &blk, 65536);
        if (got <= 0) {
            if (hlen) { wui_write_all(outfd, win, hlen); total += (long)hlen; }
            break;
        }
        if (hlen + (size_t)got > cap) { got = (ssize_t)(cap - hlen); if (got <= 0) break; }
        memcpy(win + hlen, blk, (size_t)got);
        size_t wlen = hlen + (size_t)got;
        char *hit = NULL;
        if (wlen >= bl) {
            for (size_t i = 0; i + bl <= wlen; i++)
                if (!memcmp(win + i, boundary, bl)) { hit = win + i; break; }
        }
        if (hit) {
            size_t emit = (size_t)(hit - win);
            if (emit >= 2 && win[emit-1] == '\n' && win[emit-2] == '\r') emit -= 2;
            if (emit) { wui_write_all(outfd, win, emit); total += (long)emit; }
            done = 1;
        } else {
            size_t emit = wlen > keep ? wlen - keep : 0;
            if (emit) { wui_write_all(outfd, win, emit); total += (long)emit; }
            hlen = wlen - emit;
            memmove(win, win + emit, hlen);
        }
    }
    free(win);
    return total;
}

/* Salta gli header della parte multipart (fino a CRLFCRLF) nella sorgente. */
static void wui_skip_part_headers(wui_src *s)
{
    char c; int state = 0;
    while (wui_getc(s, &c)) {
        if (state == 0 && c == '\r') state = 1;
        else if (state == 1 && c == '\n') state = 2;
        else if (state == 2 && c == '\r') state = 3;
        else if (state == 3 && c == '\n') return;
        else state = 0;
    }
}

static long wui_read_chunk_size(wui_src *s, char *line, int cap)
{
    int i = 0; char c;
    while (i < cap - 1 && wui_getc(s, &c)) {
        if (c == '\n') break;
        if (c != '\r') line[i++] = c;
    }
    line[i] = 0;
    return strtol(line, NULL, 16);
}

/* Chunked transfer-encoding -> streaming decode su file. */
static long wui_copy_chunked(int outfd, wui_src *s, const char *boundary)
{
    long total = 0;
    if (boundary[0]) wui_skip_part_headers(s);
    char line[64];
    for (;;) {
        long cs = wui_read_chunk_size(s, line, sizeof(line));
        if (cs <= 0) break;
        long got = wui_copy_exact(outfd, s, cs);
        total += got;
        if (got < cs) break;
        char c2[2]; int g2 = 0;
        while (g2 < 2 && wui_getc(s, &c2[g2])) g2++;
        if (g2 < 2) break;
    }
    return total;
}

/* v10.02: the web File manager's "Extract": libarchive in a thread, into "<name>_extracted" next to the archive; the
 * console's own progress dialog follows it (g_fm_op_*), as for an extraction started on the console */
#include "pp_arch.h"
static void *web_extract_thread(void *arg)
{
    char *a = (char *)arg;
    char dst[700];
    snprintf(dst, sizeof dst, "%s", a);
    char *dot = strrchr(dst, '.'), *sl = strrchr(dst, '/');
    if (dot && (!sl || dot > sl)) *dot = 0;
    strncat(dst, "_extracted", sizeof dst - strlen(dst) - 1);
    const int rc = pp_arch_extract_here(a, dst);
    pp_log_write("webui", __func__, "extract %s -> %s: %s", a, dst, rc == 0 ? "ok" : pp_arch_last_error());
    free(a);
    return NULL;
}
static int web_copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    char buf[65536];
    size_t n;
    int rc = a && b ? 0 : -1;
    while (rc == 0 && (n = fread(buf, 1, sizeof buf, a)) > 0)
        if (fwrite(buf, 1, n, b) != n) rc = -1;
    if (a) fclose(a);
    if (b) fclose(b);
    return rc;
}
int pp_web_extract_async(const char *arch)
{
    pthread_t t;
    char *a = strdup(arch);
    if (!a) return -1;
    if (pthread_create(&t, NULL, web_extract_thread, a) != 0) { free(a); return -1; }
    pthread_detach(t);
    return 0;
}
static void handle_upload(int fd, char *req, ssize_t n, const char *dest_dir)
{
    /* 1) Filename: X-Filename -> ?name= -> Content-Disposition -> default.
     *    Accetta QUALUNQUE nome/tipo; solo il path viene sanitizzato. */
    char fn_buf[256] = {0};
    if (find_header(req, "x-filename", fn_buf, sizeof(fn_buf))) {
        /* v1.005 FIX: the panel sends X-Filename percent-encoded (encodeURIComponent). It was used RAW here, so
         * "catalog.json" arrived as a mangled name and fell through to the "upload-<ts>.bin" default. Decode it now,
         * so uploaded catalogs/files keep their real name and extension (.json, .m3u, ...). */
        char dec[256]; url_decode(fn_buf, dec, sizeof(dec));
        if (dec[0]) { strncpy(fn_buf, dec, sizeof(fn_buf) - 1); fn_buf[sizeof(fn_buf) - 1] = 0; }
    } else {
        const char *qname = strstr(req, "?name=");
        if (qname) {
            qname += 6;
            const char *qend = strchr(qname, ' ');
            int ql = qend ? (int)(qend - qname) : (int)strlen(qname);
            if (ql > 0) {
                char raw[512];
                if (ql > 500) ql = 500;
                memcpy(raw, qname, (size_t)ql); raw[ql] = 0;
                url_decode(raw, fn_buf, sizeof(fn_buf));
            }
        }
    }
    if (!fn_buf[0]) {
        const char *cd = strcasestr(req, "filename=\"");
        if (cd) {
            cd += 10;
            const char *ce = strchr(cd, '"');
            int fl = ce ? (int)(ce - cd) : 0;
            if (fl > 0) {
                if (fl > 250) fl = 250;
                memcpy(fn_buf, cd, (size_t)fl); fn_buf[fl] = 0;
            }
        }
    }
    else
        wui_filename_decode(req, fn_buf, sizeof(fn_buf)); /* v8.97 */
    if (!fn_buf[0])
        snprintf(fn_buf, sizeof(fn_buf), "upload-%lld.bin",
                 (long long)time(NULL));
    wui_sanitize_name(fn_buf);
    if (dest_dir[0] == '/' && !strncmp(dest_dir, "/mnt/usb", 8)) wui_fat_name(fn_buf); /* v8.97 */

    /* 2) Risoluzione path (invariata rispetto alla versione precedente) */
    char fullpath[512];
    if (strcmp(dest_dir, "roms") == 0) {
        char *ext = strrchr(fn_buf, '.');
        const char *sub = "misc";
        if (ext) {
            if (!strcasecmp(ext, ".gb") || !strcasecmp(ext, ".gbc")) sub = "gb";
            else if (!strcasecmp(ext, ".md") || !strcasecmp(ext, ".gen")) sub = "md";
            else if (!strcasecmp(ext, ".psx") || !strcasecmp(ext, ".iso") ||
                     !strcasecmp(ext, ".cue") || !strcasecmp(ext, ".img") ||
                     !strcasecmp(ext, ".bin")) sub = "psx";
        }
        snprintf(fullpath, sizeof(fullpath), "/data/ps_play/roms" "/%s/%s", sub, fn_buf);
        mkdir("/data/ps_play/roms", 0777);
        char subdir[320];
        snprintf(subdir, sizeof(subdir), "/data/ps_play/roms" "/%s", sub);
        mkdir(subdir, 0777);
    } else if (strcmp(dest_dir, "m3u") == 0) {
        snprintf(fullpath, sizeof(fullpath), PS_PLAY_IPTV "/%s", fn_buf);
        mkdir(PS_PLAY_IPTV, 0777);
    } else if (strcmp(dest_dir, "torrent") == 0) {
        snprintf(fullpath, sizeof(fullpath), PS_PLAY_DATA "/torrents/%s", fn_buf);
        mkdir(PS_PLAY_DATA, 0777);
        mkdir(PS_PLAY_DATA "/torrents", 0777);
    } else if (strcmp(dest_dir, "bg") == 0) {
        snprintf(fullpath, sizeof(fullpath), PS_PLAY_CFG "/backgrounds/%s", fn_buf);
        mkdir(PS_PLAY_CFG, 0777);
        mkdir(PS_PLAY_CFG "/backgrounds", 0777);
    } else if (!strncmp(dest_dir, "FORCE:", 6)) {   /* b65: exact destination path (app update: always LAPY47000.ffpkg) */
        snprintf(fullpath, sizeof(fullpath), "%s", dest_dir + 6);
        { char d[700]; snprintf(d, sizeof d, "%s", fullpath); char *sl = strrchr(d, '/'); if (sl) { *sl = 0; mkdir(d, 0777); } }
    } else if (dest_dir[0] == '/') {
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dest_dir, fn_buf);
        mkdir(dest_dir, 0777);
    } else {
        snprintf(fullpath, sizeof(fullpath), PS_PLAY_PAY "/%s", fn_buf);
        mkdir(PS_PLAY_PAY, 0777);
    }

    int outfd = open(fullpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (outfd < 0) {
        reply(fd, "500 Error", "text/plain", "cannot create file\n");
        return;
    }

    /* 3) Sorgente: prima i byte gia' arrivati con l'header, poi il socket */
    wui_src src;
    memset(&src, 0, sizeof(src));
    src.fd = fd;
    src.buf = g_body_start;
    src.len = n - (ssize_t)(g_body_start - req);
    if (src.len < 0) src.len = 0;

    /* 4) Metodo di lettura: chunked -> decode; Content-Length -> esatto;
     *    altrimenti -> fino a EOF. Nessun limite di dimensione. */
    char cl_buf[32] = {0};
    long content_len = -1;
    if (find_header(req, "content-length", cl_buf, sizeof(cl_buf)))
        content_len = strtol(cl_buf, NULL, 10);

    int is_chunked = 0;
    {
        const char *te = strcasestr(req, "Transfer-Encoding:");
        if (te && strcasestr(te, "chunked")) is_chunked = 1;
    }

    char boundary[170] = {0};
    {
        const char *ct = strcasestr(req, "Content-Type:");
        if (ct) {
            const char *b = strcasestr(ct, "multipart/form-data");
            if (b && (b = strcasestr(b, "boundary=")) != NULL) {
                const char *e = strchr(b + 9, '\r');
                int bl = e ? (int)(e - (b + 9)) : 0;
                if (bl > 2 && bl < 160) {
                    boundary[0] = '-'; boundary[1] = '-';
                    memcpy(boundary + 2, b + 9, (size_t)bl);
                    boundary[bl + 2] = 0;
                }
            }
        }
    }

    long total = 0;
    if (is_chunked) {
        total = wui_copy_chunked(outfd, &src, boundary);
    } else if (boundary[0]) {
        wui_skip_part_headers(&src);
        total = wui_copy_multipart(outfd, &src, boundary);
    } else {
        total = wui_copy_exact(outfd, &src, content_len);
    }

    close(outfd);
    {
        char resp[160];
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"bytes\":%ld}\n", total);
        reply(fd, "200 OK", "application/json", resp);
    }
}


/* Legge un file di testo (fino a max_bytes) e lo risponde. */
static void reply_file_text(int fd, const char *path, size_t max_bytes)
{
    FILE *f = fopen(path, "r");
    if (!f) { reply(fd, "200 OK", "text/plain", ""); return; }
    char *buf = (char *)malloc(max_bytes + 1);
    if (!buf) { fclose(f); reply(fd, "500 Error", "text/plain", "oom\n"); return; }
    size_t rd = fread(buf, 1, max_bytes, f);
    fclose(f);
    buf[rd] = 0;
    reply(fd, "200 OK", "text/plain", buf);
    free(buf);
}

struct pl_entry { char name[300]; char path[600]; };
static int pl_sort_cmp(const void *a, const void *b) {
    return strcasecmp(((const struct pl_entry *)a)->name,
                      ((const struct pl_entry *)b)->name);
}

/* Cerca \r\n\r\n in un buffer binario — NON si ferma a \0 */
static char *find_crlf_crlf(const char *buf, size_t len)
{
    size_t i;
    for (i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i+1] == '\n' && buf[i+2] == '\r' && buf[i+3] == '\n')
            return (char *)(buf + i);
    }
    return NULL;
}

int pp_http_download_file(const char *url, const char *dest_path, char *err, int errsz);

/* --- fs helpers for /api/fs/op --- */
static int pp_rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return -1;
        struct dirent *e;
        char child[1024];
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
            pp_rm_rf(child);
        }
        closedir(d);
        return rmdir(path);
    }
    return unlink(path);
}
static int pp_cp_recursive(const char *src, const char *dst)
{
    struct stat st;
    if (stat(src, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) {
        mkdir(dst, 0777);
        DIR *d = opendir(src);
        if (!d) return -1;
        struct dirent *e; char a[1024], b[1024];
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            snprintf(a, sizeof(a), "%s/%s", src, e->d_name);
            snprintf(b, sizeof(b), "%s/%s", dst, e->d_name);
            pp_cp_recursive(a, b);
        }
        closedir(d);
        return 0;
    }
    int in = open(src, O_RDONLY), out = open(dst, O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (in < 0 || out < 0) { if (in>=0) close(in); if (out>=0) close(out); return -1; }
    char buf[65536]; ssize_t r; int ok = 0;
    while ((r = read(in, buf, sizeof(buf))) > 0)
        if (write(out, buf, (size_t)r) != r) { ok = -1; break; }
    close(in); close(out);
    return ok;
}

static void json_escape(const char *in, char *out, int cap)
{
    int o = 0;
    for (const char *p = in; *p && o < cap - 2; p++) {
        if (*p == '"' || *p == '\\') out[o++] = '\\';
        out[o++] = *p;
    }
    out[o] = 0;
}


/* --- webview download capture: page proxy + universal dl queue --- */
static int wv_is_file(const char *url)
{
    const char *dot = strrchr(url, '.');
    const char *q = strchr(url, '?');
    if (!dot || (q && dot > q)) return 0;
    static const char *exts[] = {
        ".pkg",".elf",".zip",".rar",".7z",".mp4",".mkv",".avi",".iso",
        ".img",".tar",".gz",".tgz",".bz2",".xz",".mp3",".flac",".bin",
        ".webm",".mov",".wav",".apk",".deb", NULL };
    for (int i = 0; exts[i]; i++)
        if (!strncasecmp(dot, exts[i], strlen(exts[i]))) return 1;
    return 0;
}

static void wv_resolve(const char *base, const char *url, char *full, int cap)
{
    if (!strncasecmp(url, "http", 4)) { snprintf(full, cap, "%s", url); return; }
    if (url[0] == '/' && url[1] == '/') { snprintf(full, cap, "https:%s", url); return; }
    if (url[0] == '/') {
        const char *sl = strstr(base, "://");
        const char *path = sl ? strchr(sl + 3, '/') : NULL;
        size_t bl = path ? (size_t)(path - base) : strlen(base);
        snprintf(full, cap, "%.*s%s", (int)bl, base, url);
        return;
    }
    const char *sl2 = strrchr(base, '/');
    size_t bl2 = sl2 ? (size_t)(sl2 - base + 1) : 0;
    snprintf(full, cap, "%.*s%s", (int)bl2, base, url);
}

/* Riscrivi href/src/action: file -> /api/dl (coda console), pagine -> /wv/proxy */
static void wv_rewrite(const char *base, const char *in, size_t inlen,
                       char *out, size_t cap)
{
    static const char *pats[] = {
        "href=\"", "href='", "src=\"", "src='", "action=\"", "action='", NULL };
    size_t o = 0;
    const char *p = in, *end = in + inlen;
    while (p < end && o < cap - 8192) {
        const char *hit = NULL, *pat = NULL;
        for (int i = 0; pats[i]; i++) {
            const char *h = strcasestr(p, pats[i]);
            if (h && (!hit || h < hit)) { hit = h; pat = pats[i]; }
        }
        if (!hit) break;
        size_t plen = strlen(pat);
        size_t seg = (size_t)(hit - p) + plen;
        if (o + seg > cap - 8192) break;
        memcpy(out + o, p, seg); o += seg;
        const char *vstart = hit + plen;
        const char *vend = strchr(vstart, pat[plen - 1]);
        if (!vend) break;
        size_t vlen = (size_t)(vend - vstart);
        char url[2048] = {0};
        if (vlen >= sizeof(url)) vlen = sizeof(url) - 1;
        memcpy(url, vstart, vlen);
        if (url[0] == '#' || !strncasecmp(url, "javascript:", 11) ||
            !strncasecmp(url, "mailto:", 7) || !strncasecmp(url, "data:", 5)) {
            if (o + vlen > cap - 8) break;
            memcpy(out + o, vstart, vlen); o += vlen;
            p = vend;
            continue;
        }
        char full[2048];
        wv_resolve(base, url, full, sizeof(full));
        const char *route = wv_is_file(full) ? "/api/dl?u=" : "/wv/proxy?u=";
        o += snprintf(out + o, cap - o, "%s", route);
        for (const char *c = full; *c && o < cap - 8; c++) {
            if (isalnum((unsigned char)*c) || strchr("-_.~/", *c)) out[o++] = *c;
            else o += snprintf(out + o, cap - o, "%%%02X", (unsigned char)*c);
        }
        p = vend;
    }
    size_t rem = (size_t)(end - p);
    if (o + rem < cap) { memcpy(out + o, p, rem); o += rem; }
    out[o] = 0;
}

    static int wui_parse_sfo(const char *path, char *title_out, size_t title_sz, char *ver_out, size_t ver_sz)
    {
        int fd = open(path, O_RDONLY);
        if (fd < 0) return -1;
        uint8_t hdr[8];
        if (read(fd, hdr, 8) != 8 || hdr[0] != 0x00 || hdr[1] != 0x50 || hdr[2] != 0x53 || hdr[3] != 0x46) { close(fd); return -1; }
        uint32_t kts, dts, np; title_out[0]=0; ver_out[0]=0;
        lseek(fd, 8, SEEK_SET); read(fd, &kts, 4); read(fd, &dts, 4); read(fd, &np, 4);
        for (uint32_t i = 0; i < np; i++) {
            uint16_t ko, fmt; uint32_t plen, mlen, doff;
            lseek(fd, 16 + i * 16, SEEK_SET);
            read(fd, &ko, 2); read(fd, &fmt, 2); read(fd, &plen, 4); read(fd, &mlen, 4); read(fd, &doff, 4);
            char key[64]; int k = 0;
            lseek(fd, kts + ko, SEEK_SET);
            while (k < 63) { uint8_t ch; if (read(fd, &ch, 1) != 1 || ch == 0) break; key[k++] = ch; }
            key[k] = 0;
            if (fmt == 4 && (!strcmp(key, "TITLE") || !strcmp(key, "APP_VER"))) {
                char *out = !strcmp(key, "TITLE") ? title_out : ver_out;
                size_t osz = !strcmp(key, "TITLE") ? title_sz : ver_sz;
                lseek(fd, dts + doff, SEEK_SET);
                size_t t = 0; while (t < osz - 1 && t < plen) { uint8_t ch; if (read(fd, &ch, 1) != 1) break; out[t++] = ch; }
                out[t] = 0;
            }
        }
        close(fd); return (title_out[0] != 0) ? 0 : -1;
    }

/* ==================== WebUI v2: bridge servizi streaming ==================== */
#include "ppsvc.h"
#include "ppsvc_store.h"
extern int psport_http_psplay_init(psport_http *);
extern int pkg_install_start(const char *pkg_path);
extern int g_pkg_installing;
extern int g_pkg_install_progress;
extern char g_pkg_install_status[64];
extern int pp_http_download_file(const char *url, const char *dest, char *err, int ecap);

static ppsvc_service *webui_svc_by_id(const char *id)
{
    ppsvc_service **sl = NULL;
    int n = 0, i;
    if (!id || !id[0]) return NULL;
    ppsvc_registry(&sl, &n);
    for (i = 0; i < n; i++)
        if (sl[i] && strcmp(sl[i]->info.service_id, id) == 0) return sl[i];
    return NULL;
}

static const char *webui_mime(const char *p)
{
    const char *d = strrchr(p, '.');
    if (!d) return "application/octet-stream";
    if (!strcasecmp(d,".jpg")||!strcasecmp(d,".jpeg")) return "image/jpeg";
    if (!strcasecmp(d,".png")) return "image/png";
    if (!strcasecmp(d,".bmp")) return "image/bmp";
    if (!strcasecmp(d,".gif")) return "image/gif";
    if (!strcasecmp(d,".webp")) return "image/webp";
    if (!strcasecmp(d,".svg")) return "image/svg+xml";
    if (!strcasecmp(d,".mp4")||!strcasecmp(d,".m4v")) return "video/mp4";
    if (!strcasecmp(d,".webm")) return "video/webm";
    if (!strcasecmp(d,".mkv")) return "video/x-matroska";       /* v8.18 */
    if (!strcasecmp(d,".mov")) return "video/quicktime";
    if (!strcasecmp(d,".avi")) return "video/x-msvideo";
    if (!strcasecmp(d,".ts")||!strcasecmp(d,".m2ts")) return "video/mp2t";
    if (!strcasecmp(d,".m4a")) return "audio/mp4";
    if (!strcasecmp(d,".aac")) return "audio/aac";
    if (!strcasecmp(d,".ogg")||!strcasecmp(d,".opus")) return "audio/ogg";
    if (!strcasecmp(d,".wav")) return "audio/wav";
    if (!strcasecmp(d,".mp3")) return "audio/mpeg";
    if (!strcasecmp(d,".flac")) return "audio/flac";
    if (!strcasecmp(d,".m3u8")) return "application/vnd.apple.mpegurl";
    if (!strcasecmp(d,".json")) return "application/json";
    if (!strcasecmp(d,".txt")||!strcasecmp(d,".log")) return "text/plain";
    return "application/octet-stream";
}

static int webui_is_media(const char *name, int want_video_too)
{
    const char *d = strrchr(name, '.');
    if (!d) return 0;
    if (!strcasecmp(d,".jpg")||!strcasecmp(d,".jpeg")||!strcasecmp(d,".png")||
        !strcasecmp(d,".bmp")||!strcasecmp(d,".gif")||!strcasecmp(d,".webp")) return 1;
    if (want_video_too &&
        (!strcasecmp(d,".mp4")||!strcasecmp(d,".webm")||!strcasecmp(d,".m4v")||
         !strcasecmp(d,".mkv")||!strcasecmp(d,".avi"))) return 2;
    return 0;
}

/* escape minimo per stringa JSON (virgolette, backslash, controlli) */
/* v8.96: JSON escape for text that keeps its lines (console output): \\n \\r \\t and \\u00XX */
static int webui_jesc_text(const char *in, char *out, int cap)
{
    static const char hx[] = "0123456789abcdef";
    int o = 0;
    for (const unsigned char *p = (const unsigned char *)(in ? in : ""); *p && o < cap - 7; ++p) {
        const unsigned char ch = *p;
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = (char)ch; }
        else if (ch == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (ch == '\r') { out[o++] = '\\'; out[o++] = 'r'; }
        else if (ch == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (ch < 32) { out[o++] = '\\'; out[o++] = 'u'; out[o++] = '0'; out[o++] = '0'; out[o++] = hx[ch >> 4]; out[o++] = hx[ch & 15]; }
        else out[o++] = (char)ch;
    }
    out[o] = 0;
    return o;
}
static int webui_jesc(const char *in, char *out, int cap)
{
    int o = 0, i;
    if (!in) in = "";
    for (i = 0; in[i] && o < cap - 2; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c >= 32) out[o++] = (char)c;
    }
    out[o] = 0;
    return o;
}

/* v101.103: YouTube — estrazione video id e risoluzione in stream diretto
 * via Piped API con fallback su piu' istanze. Usato da /api/yt e da /play:
 * incollare un link youtube.com/watch (o youtu.be o /shorts/) nella WebUI
 * ora avvia la riproduzione reale sulla console. */
static int yt_extract_vid(const char *u, char *vidbuf, int cap) {
    vidbuf[0] = 0;
    const char *vid = strstr(u, "watch?v=");
    if (vid) { vid += 8; int i = 0; while (vid[i] && vid[i] != '&' && i < cap - 1) { vidbuf[i] = vid[i]; i++; } vidbuf[i] = 0; }
    else if (strstr(u, "youtu.be/")) { const char *b = strstr(u, "youtu.be/") + 9; int i = 0; while (b[i] && b[i] != '?' && i < cap - 1) { vidbuf[i] = b[i]; i++; } vidbuf[i] = 0; }
    else if (strstr(u, "/shorts/")) { const char *b = strstr(u, "/shorts/") + 8; int i = 0; while (b[i] && b[i] != '?' && b[i] != '/' && i < cap - 1) { vidbuf[i] = b[i]; i++; } vidbuf[i] = 0; }
    return vidbuf[0] ? 1 : 0;
}

static int yt_resolve_stream(const char *watch_url, char *out, size_t cap) {
    char vid[32];
    if (!yt_extract_vid(watch_url, vid, sizeof(vid))) return -1;
    static const char *inst[] = {
        "https://pipedapi.kavin.rocks", "https://pipedapi.adminforge.de",
        "https://api.piped.private.coffee", "https://pipedapi.reallyaweso.me", NULL
    };
    for (int i = 0; inst[i]; i++) {
        char purl[300], tmp[300];
        snprintf(purl, sizeof(purl), "%s/streams/%s", inst[i], vid);
        snprintf(tmp, sizeof(tmp), "%s/.yt_r_%s.json", PS_PLAY_DATA, vid);
        if (pp_http_download_file(purl, tmp, NULL, 0) != 0) continue;
        FILE *f = fopen(tmp, "rb");
        if (!f) continue;
        char *js = (char *)malloc(1024 * 1024);
        size_t jn = js ? fread(js, 1, 1024 * 1024 - 1, f) : 0;
        fclose(f); unlink(tmp);
        if (!js) continue;
        js[jn] = 0;
        /* primo videoStream progressivo (videoOnly:false): audio+video insieme */
        char *found = NULL;
        char *vs = strstr(js, "\"videoStreams\"");
        if (vs) {
            char *pp = vs;
            while ((pp = strstr(pp, "\"url\":\"")) != NULL) {
                char *us = pp + 7;
                char *ue = strchr(us, '"');
                if (!ue) break;
                char *ob_end = strchr(us, '}');
                char *vt = strstr(us, "\"videoOnly\":true");
                int vonly = vt && ob_end && vt < ob_end;
                if (!vonly) { *ue = 0; found = us; break; }
                pp = ue;
            }
        }
        if (found && strlen(found) < cap) {
            size_t o = 0;   /* unescape minimo: \u0026 -> &, \/ -> / */
            for (char *s = found; *s && o < cap - 1; ) {
                if (!strncmp(s, "\\u0026", 6)) { out[o++] = '&'; s += 6; }
                else if (!strncmp(s, "\\/", 2)) { out[o++] = '/'; s += 2; }
                else out[o++] = *s++;
            }
            out[o] = 0;
            free(js);
            return 0;
        }
        free(js);
    }
    return -1;
}

/* ================= v8.94: web panel PIN ================= */
static pthread_mutex_t g_auth_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_pin[64]; /* v9.25: PIN or password, up to 32 characters */
static long g_pin_mtime = -1;
static char g_tok[8][33];
static int g_tok_n = 0, g_tok_loaded = 0;
static struct { unsigned ip; int fails; time_t until; } g_pin_fail[16];
static void auth_tokens_save(void)
{
    FILE *f = fopen(PS_PLAY_CFG "/webui_tokens.txt", "wb");
    if (!f) return;
    for (int i = 0; i < g_tok_n; ++i) fprintf(f, "%s\n", g_tok[i]);
    fclose(f);
}
static void auth_reload(void) /* under g_auth_mx */
{
    struct stat st;
    char pinpath[600]; snprintf(pinpath, sizeof pinpath, "%s/config/webui_pin.txt", ppdata_root());
    char tokpath[600]; snprintf(tokpath, sizeof tokpath, "%s/config/webui_tokens.txt", ppdata_root());
    const long mt = stat(pinpath, &st) == 0 ? (long)st.st_mtime + (long)st.st_size * 7 : 0;
    if (!g_tok_loaded)
    {
        g_tok_loaded = 1;
        FILE *f = fopen(tokpath, "rb");
        char ln[64];
        while (f && g_tok_n < 8 && fgets(ln, sizeof ln, f))
        {
            ln[strcspn(ln, "\r\n")] = 0;
            if (strlen(ln) == 32) { memcpy(g_tok[g_tok_n], ln, 33); ++g_tok_n; }
        }
        if (f) fclose(f);
    }
    if (mt == g_pin_mtime) return;
    const int first = g_pin_mtime == -1;
    g_pin_mtime = mt;
    char old[16];
    memcpy(old, g_pin, sizeof old);
    g_pin[0] = 0;
    FILE *f = fopen(pinpath, "rb");
    if (f)
    {
        if (fgets(g_pin, sizeof g_pin, f)) g_pin[strcspn(g_pin, "\r\n ")] = 0;
        fclose(f);
    }
    if (!first && strcmp(old, g_pin) != 0) /* a new PIN ends every session */
    {
        g_tok_n = 0;
        remove(tokpath);
        pp_log_write("webui", "auth", "PIN changed: sessions closed");
    }
}
static void auth_rand_hex(char out[33])
{
    unsigned char b[16];
    int ok = 0;
    extern void arc4random_buf(void *, size_t);
    arc4random_buf(b, sizeof b); /* v8.95: the same source as the TLS client */
    ok = 1;
    if (!ok)
    {
        static uint64_t ctr;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t x = (uint64_t)ts.tv_nsec ^ ((uint64_t)time(NULL) << 20) ^ (uint64_t)(uintptr_t)&ts;
        for (int i = 0; i < 16; ++i)
        {
            uint64_t z = (x += 0x9E3779B97F4A7C15ULL + (++ctr));
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            b[i] = (unsigned char)(z ^ (z >> 31));
        }
        pp_log_write("webui", "auth", "/dev/urandom not readable: clock-based session key");
    }
    for (int i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", b[i]);
}
static unsigned auth_peer(int fd)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    if (getpeername(fd, (struct sockaddr *)&a, &al) != 0) return 0;
    return ntohl(a.sin_addr.s_addr);
}
/* 1 when the request may pass: no PIN set, the console itself, the PIN header, or a valid session cookie */
static int auth_ok(const char *req, unsigned ip)
{
    pthread_mutex_lock(&g_auth_mx);
    auth_reload();
    int ok = g_pin[0] == 0 || ip == 0x7F000001u;
    if (!ok)
    {
        const char *h = strcasestr(req, "\nX-PSPlay-PIN:");
        if (h)
        {
            h += 14;
            while (*h == ' ') ++h;
            const size_t pl = strlen(g_pin);
            ok = strncmp(h, g_pin, pl) == 0 && (h[pl] == '\r' || h[pl] == '\n' || h[pl] == 0);
        }
    }
    if (!ok)
    {
        const char *ck = strcasestr(req, "\nCookie:");
        const char *t = ck ? strstr(ck, "pp_auth=") : NULL;
        const char *eol = ck ? strchr(ck + 1, '\n') : NULL;
        if (t && (!eol || t < eol))
            for (int i = 0; i < g_tok_n && !ok; ++i) ok = strncmp(t + 8, g_tok[i], 32) == 0;
    }
    pthread_mutex_unlock(&g_auth_mx);
    return ok;
}
static void auth_login_page(int fd, const char *msg)
{
    char page[2600];
    snprintf(page, sizeof page,
             "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
             "<title>PS Play</title><style>body{margin:0;min-height:100vh;display:grid;place-items:center;background:#0b0e14;color:#e8ecf4;"
             "font:16px system-ui,sans-serif}form{background:#141a26;padding:32px;border-radius:18px;width:min(320px,86vw);box-shadow:0 10px 40px #0008}"
             "h1{margin:0 0 6px;font-size:22px}p{margin:0 0 18px;color:#9aa4b8;font-size:14px}input{width:100%%;box-sizing:border-box;padding:14px;"
             "border-radius:12px;border:1px solid #2a3346;background:#0b0e14;color:#fff;font-size:22px;letter-spacing:6px;text-align:center}"
             "button{margin-top:14px;width:100%%;padding:13px;border:0;border-radius:12px;background:#4b8fe8;color:#fff;font-size:16px;font-weight:600}"
             ".e{color:#f87171;min-height:18px;margin:10px 0 0;font-size:14px}</style></head><body><form method=post action=/login>"
             "<h1>PS Play</h1><p>Enter the web panel PIN or password set on the PS5.</p><input name=pin type=password autocomplete=current-password "
             "maxlength=32 autofocus><button>Unlock</button><div class=e>%s</div></form></body></html>", msg ? msg : "");
    reply(fd, "401 Unauthorized", "text/html; charset=utf-8", page);
}
/* POST /login: a session cookie for the right PIN */
static void auth_login(int fd, const char *body, unsigned ip)
{
    char pin[64] = {0};
    if (body) query_param(body, "pin", pin, sizeof pin);
    const time_t now = time(NULL);
    pthread_mutex_lock(&g_auth_mx);
    auth_reload();
    int slot = -1, freei = -1;
    for (int i = 0; i < 16; ++i)
    {
        if (g_pin_fail[i].ip == ip && ip) slot = i;
        if (freei < 0 && (g_pin_fail[i].ip == 0 || g_pin_fail[i].until < now - 600)) freei = i;
    }
    if (slot >= 0 && g_pin_fail[slot].until > now)
    {
        pthread_mutex_unlock(&g_auth_mx);
        auth_login_page(fd, "Too many wrong attempts: wait 30 seconds.");
        return;
    }
    if (g_pin[0] && strcmp(pin, g_pin) == 0)
    {
        if (slot >= 0) g_pin_fail[slot].fails = 0;
        char tok[33];
        auth_rand_hex(tok);
        if (g_tok_n == 8) { memmove(g_tok[0], g_tok[1], sizeof(g_tok[0]) * 7); g_tok_n = 7; }
        memcpy(g_tok[g_tok_n++], tok, 33);
        auth_tokens_save();
        pthread_mutex_unlock(&g_auth_mx);
        char head[512];
        snprintf(head, sizeof head, "HTTP/1.1 303 See Other\r\nLocation: /\r\nSet-Cookie: pp_auth=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=2592000\r\n"
                 "Content-Length: 0\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", tok);
        send_all(fd, head, strlen(head));
        pp_log_write("webui", "auth", "login ok from %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        return;
    }
    if (slot < 0 && freei >= 0) { slot = freei; g_pin_fail[slot].ip = ip; g_pin_fail[slot].fails = 0; g_pin_fail[slot].until = 0; }
    if (slot >= 0 && ++g_pin_fail[slot].fails >= 5) { g_pin_fail[slot].until = now + 30; g_pin_fail[slot].fails = 0; }
    pthread_mutex_unlock(&g_auth_mx);
    pp_log_write("webui", "auth", "wrong PIN from %u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    auth_login_page(fd, g_pin[0] ? "Wrong PIN." : "No PIN is set on the PS5.");
}

/* ================= v8.97: web panel back end - shop catalogs, Stremio fetch ================= */
#include <libavformat/avio.h>
#include <libavutil/dict.h>
/* GET through FFmpeg's avio (https included, as pp_epg.c); malloc'd body, *len; NULL on failure or over cap */
static char *wv2_http_get(const char *url, size_t cap, size_t *len)
{
    AVIOContext *ctx = NULL;
    AVDictionary *opts = NULL;
    av_dict_set(&opts, "timeout", "20000000", 0);
    av_dict_set(&opts, "rw_timeout", "20000000", 0);
    av_dict_set(&opts, "tls_verify", "0", 0);
    av_dict_set(&opts, "user_agent", "PSPlay/8.97", 0);
    const int rc = avio_open2(&ctx, url, AVIO_FLAG_READ, NULL, &opts);
    av_dict_free(&opts);
    if (rc < 0) return NULL;
    size_t n = 0, sz = 65536;
    char *b = (char *)malloc(sz + 1);
    while (b) {
        if (n == sz) {
            if (sz >= cap) { free(b); b = NULL; break; }
            sz = sz * 2 > cap ? cap : sz * 2;
            char *nb = (char *)realloc(b, sz + 1);
            if (!nb) { free(b); b = NULL; break; }
            b = nb;
        }
        const int r = avio_read(ctx, (unsigned char *)b + n, (int)(sz - n));
        if (r <= 0) break;
        n += (size_t)r;
    }
    avio_closep(&ctx);
    if (!b) return NULL;
    b[n] = 0;
    if (len) *len = n;
    return b;
}
/* a catalog file name from what the user typed (or the URL): letters, digits, unicode, space . _ - kept */
static void wv2_cat_name(const char *in, const char *url, char *out, size_t cap)
{
    char tmp[200] = {0};
    if (in && in[0]) snprintf(tmp, sizeof tmp, "%s", in);
    else if (url) {
        const char *s = strrchr(url, '/');
        snprintf(tmp, sizeof tmp, "%s", s ? s + 1 : url);
        char *q = strpbrk(tmp, "?#");
        if (q) *q = 0;
    }
    size_t l = strlen(tmp);
    if (l > 5 && !strcasecmp(tmp + l - 5, ".json")) tmp[l - 5] = 0;
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)tmp; *p && o + 1 < cap && o < 60; ++p)
        out[o++] = (isalnum(*p) || *p >= 0x80 || *p == ' ' || *p == '-' || *p == '_' || *p == '.') ? (char)*p : '_';
    out[o] = 0;
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) out[--o] = 0;
    while (out[0] == ' ' || out[0] == '.') memmove(out, out + 1, strlen(out));
    if (!out[0]) snprintf(out, cap, "catalog");
}
/* v9.01: the console's captures for the panel - pictures (kind 1) or videos (kind 2) under /user/av_contents */
typedef struct { char path[480]; long mt; long long sz; } wui_av_item;
static void wui_av_scan(const char *dir, int kind, wui_av_item *out, int *n, int cap, int depth)
{
    if (depth < 0 || *n >= cap) return;
    char nm[600];
    snprintf(nm, sizeof nm, "%s/.nomedia", dir);
    if (access(nm, F_OK) == 0) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *n < cap) {
        if (e->d_name[0] == '.') continue;
        char full[600];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (strcasestr(e->d_name, "thumbnail") || !strcasecmp(e->d_name, "thumbs")) continue;
            wui_av_scan(full, kind, out, n, cap, depth - 1);
        } else if (webui_is_media(e->d_name, 1) == kind && strlen(full) < sizeof out[0].path) {
            snprintf(out[*n].path, sizeof out[0].path, "%s", full);
            out[*n].mt = (long)st.st_mtime;
            out[*n].sz = (long long)st.st_size;
            (*n)++;
        }
    }
    closedir(d);
}
static int wui_av_newest_first(const void *a, const void *b)
{
    const wui_av_item *x = (const wui_av_item *)a, *y = (const wui_av_item *)b;
    return x->mt != y->mt ? (y->mt > x->mt ? 1 : -1) : strcmp(x->path, y->path);
}
/* malloc'd, sorted newest first; *n items */
static wui_av_item *wui_av_list(int kind, int *n)
{
    const int cap = 5000;
    wui_av_item *v = (wui_av_item *)malloc(sizeof(wui_av_item) * (size_t)cap);
    *n = 0;
    if (!v) return NULL;
    wui_av_scan("/user/av_contents", kind, v, n, cap, 6);
    qsort(v, (size_t)*n, sizeof *v, wui_av_newest_first);
    return v;
}

static void handle(int fd)
{
    /* Heap invece di stack: PP_WEBUI_REQ=1MB sullo stack
     * del thread server causano stack overflow su PS5. */
    char *req = (char *)malloc(PP_WEBUI_REQ);
    if (!req) { reply(fd, "500 Internal Server Error", "text/plain", "oom\n"); goto cleanup; }
    char path[512];
    char *query = NULL;
    char *sp, *end;
    ssize_t n;
    int is_post = 0;
    int is_put = 0;

    /* Legge headers + body in un loop per gestire TCP segmentation.
     * Sul PS5 il body POST può arrivare in segmenti separati dall'header. */
    n = recv(fd, req, PP_WEBUI_REQ - 1, 0);
    if (n <= 0) { goto cleanup; /* v9.73: cleanup: frees req - the explicit free here was a double free (DLNA requests crashed the app) */ }
    /* FIX: parser binario-safe */
    {
        char *hdr_end = find_crlf_crlf(req, (size_t)n);
        if (!hdr_end) { reply(fd, "400 Bad Request", "text/plain", "Malformed request\n"); goto cleanup; /* v9.73: cleanup: frees req - the explicit free here was a double free (DLNA requests crashed the app) */ }
        size_t header_len = (size_t)(hdr_end - req);
        g_body_start = hdr_end + 4;  /* Save PRIMA della null-termination */
        req[header_len] = 0;  /* Termina SOLO l'header */
    }

    /* I browser/curl mandano "Expect: 100-continue" per i body grandi e
     * ASPETTANO la risposta prima di inviare il body: senza questa riga
     * l'upload di file grandi restava appeso in attesa. */
    if (strcasestr(req, "Expect: 100-continue")) {
        const char *c100 = "HTTP/1.1 100 Continue\r\n\r\n";
        send_all(fd, c100, strlen(c100));
    }

    /* Se c'e' un body atteso, leggi fino a Content-Length bytes totali.
     * Upload: NON bufferizzare — handle_upload streamma socket->disco e
     * accetta qualsiasi dimensione (niente limite PP_WEBUI_REQ). */
    {
        const char *cl_hdr = strcasestr(req, "Content-Length:");
        int is_upload_req = strstr(req, " /upload/") != NULL;
        if (cl_hdr && !is_upload_req) {
            cl_hdr += 15;
            while (*cl_hdr == ' ') cl_hdr++;
            long body_len = strtol(cl_hdr, NULL, 10);
            /* FIX: l'header e' \0-terminato, strstr non lo trova mai.
             * g_body_start - req e' la dimensione header reale. */
            const char *hdr_end = g_body_start ? g_body_start : NULL;
            if (hdr_end && body_len > 0) {
                long hdr_size = (long)(g_body_start - req);
                long body_got = n - hdr_size;
                long body_need = body_len - body_got;
                while (body_need > 0 && n < PP_WEBUI_REQ - 1) {
                    ssize_t more = recv(fd, req + n,
                                       (size_t)(PP_WEBUI_REQ - 1 - n), 0);
                    if (more <= 0) break;
                    n += more;
                    /* req[n] = 0; REMOVED - body is binary */
                    body_need -= more;
                }
            }
        }
        req[n] = 0;  /* testo-safe per query_param su form urlencoded */
    }

    /* b47: YouTube cast (DIAL) - dd.xml and /dial/YouTube, served by the app (psplay.cpp ytc_http via pp_ytcast_http) */
    if (strncmp(req, "GET /dial/", 10) == 0 || strncmp(req, "POST /dial/", 11) == 0 || strncmp(req, "DELETE /dial/", 13) == 0 || strncmp(req, "HEAD /dial/", 11) == 0) {
        extern int pp_ytcast_http(int fd, const char *hdr, const char *body, size_t blen);
        size_t blen = (g_body_start && n > (ssize_t)(g_body_start - req)) ? (size_t)(n - (g_body_start - req)) : 0;
        if (pp_ytcast_http(fd, req, g_body_start, blen)) { goto cleanup; }
    }
    /* v8.73: DLNA renderer - descriptions, SOAP control and event subscriptions (psplay/dmr.hpp) */
    if (strncmp(req, "GET /dlna/", 10) == 0 || strncmp(req, "HEAD /dlna/", 11) == 0 || strncmp(req, "POST /dlna/", 11) == 0 ||
        strncmp(req, "SUBSCRIBE ", 10) == 0 || strncmp(req, "UNSUBSCRIBE ", 12) == 0) {
        extern int pp_dmr_http(int fd, const char *hdr, const char *body, size_t blen);
        size_t blen = (g_body_start && n > (ssize_t)(g_body_start - req)) ? (size_t)(n - (g_body_start - req)) : 0;
        if (pp_dmr_http(fd, req, g_body_start, blen)) { goto cleanup; /* v9.73: cleanup: frees req - the explicit free here was a double free (DLNA requests crashed the app) */ }
    }
    if (strncmp(req, "GET ", 4) == 0) {
        sp = req + 4;
    } else if (strncmp(req, "POST ", 5) == 0) {
        is_post = 1;
        sp = req + 5;
    } else if (strncmp(req, "PUT ", 4) == 0) {
        is_put = 1;
        sp = req + 4;
    } else if (strncmp(req, "OPTIONS ", 8) == 0) {
        /* CORS preflight — rispondi con 200 e i permessi necessari */
        const char *headers = "HTTP/1.0 200 OK\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Access-Control-Allow-Methods: GET, POST, PUT, OPTIONS\r\n"
            "Access-Control-Allow-Headers: Content-Type, X-Filename, X-Chunk-Index, X-Total-Chunks\r\n"
            "Content-Length: 0\r\n\r\n";
        (void)write(fd, headers, strlen(headers));
        goto cleanup;
    } else {
        reply(fd, "405 Method Not Allowed", "text/plain", "GET, POST or PUT only\n");
            goto cleanup;
    }

    end = strchr(sp, ' ');
    if (!end)
        goto cleanup;
    *end = 0;
    snprintf(path, sizeof(path), "%s", sp);

    query = strchr(path, '?');
    if (query)
        *query++ = 0;

    /* v101.98: logcat per-pagina — ogni richiesta API in logs/webui.log */
    if (strncmp(path, "/api/", 5) == 0 && strcmp(path, "/api/emu/frame") != 0 && strcmp(path, "/api/pad") != 0) /* v10.02: not the polls */
        pp_log_write(PP_LOG_WEBUI, "handle", "%s %s", is_post ? "POST" : "GET", path);

    /* FIX: l'header e' stato \0-terminato sopra, quindi strstr non trova
     * MAI il body. g_body_start punta al body binario reale. */
    char *body = g_body_start;

    { /* v8.94: web panel PIN */
        unsigned peer = auth_peer(fd);
        if (peer == 0x7F000001u) /* v8.95: through the HTTPS proxy - the client's address, added first by the proxy */
        {
            const char *xp = strcasestr(req, "\nX-PSPlay-Peer:");
            if (xp)
            {
                char ipb[24] = {0};
                xp += 15;
                while (*xp == ' ') ++xp;
                for (int k = 0; k < 23 && xp[k] && xp[k] != '\r' && xp[k] != '\n'; ++k) ipb[k] = xp[k];
                struct in_addr ia;
                peer = inet_pton(AF_INET, ipb, &ia) == 1 ? ntohl(ia.s_addr) : 0;
            }
        }
        if (strcmp(path, "/ca.crt") == 0) /* v8.95: the console's CA, to install once on a phone */
        {
            FILE *cf = fopen(PS_PLAY_CFG "/https/ca.der", "rb");
            unsigned char der[4096];
            const size_t dn = cf ? fread(der, 1, sizeof der, cf) : 0;
            if (cf) fclose(cf);
            if (!dn) { reply(fd, "404 Not Found", "text/plain", "Turn on Settings > Network > Sharing & remote > Secure web panel (HTTPS) first.\n"); goto cleanup; }
            char hh[320];
            snprintf(hh, sizeof hh, "HTTP/1.1 200 OK\r\nContent-Type: application/x-x509-ca-cert\r\nContent-Disposition: attachment; filename=\"PS-Play-CA.crt\"\r\n"
                     "Content-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", dn);
            send_all(fd, hh, strlen(hh));
            send_all(fd, (const char *)der, dn);
            goto cleanup;
        }
        if (strcmp(path, "/login") == 0)
        {
            if (is_post) auth_login(fd, body, peer);
            else auth_login_page(fd, NULL);
            goto cleanup;
        }
        const int open_path = strcmp(path, "/manifest.webmanifest") == 0 || strcmp(path, "/sw.js") == 0 ||
                              strcmp(path, "/icon-192.png") == 0 || strcmp(path, "/icon-512.png") == 0 || strcmp(path, "/favicon.ico") == 0;
        if (!open_path && !auth_ok(req, peer))
        {
            if (strncmp(path, "/api/", 5) == 0 || strcmp(path, "/status") == 0 || strcmp(path, "/cmd") == 0 || strcmp(path, "/play") == 0)
                reply(fd, "401 Unauthorized", "application/json", "{\"login\":true}");
            else
                auth_login_page(fd, NULL);
            goto cleanup;
        }
    }

    if (strncmp(path, "/app0/assets/icons/", 19) == 0 && !strstr(path, "..")) { /* v10.02: the app's own icons for the panel */
        FILE *pf = fopen(path, "rb");
        if (!pf) { /* v10.03: the icons are in the unpacked app assets, not in /app0/assets */
            char alt[600];
            snprintf(alt, sizeof alt, "%s/icons/%s", ppapp_base() ? ppapp_base() : "/data/ps_play/appassets", path + 19);
            pf = fopen(alt, "rb");
        }
        if (!pf) { reply(fd, "404 Not Found", "text/plain", "no icon\n"); goto cleanup; }
        fseek(pf, 0, SEEK_END); long isz = ftell(pf); fseek(pf, 0, SEEK_SET);
        const char *ct = strstr(path, ".png") ? "image/png" : "image/jpeg";
        if (isz > 0 && isz < 4 * 1024 * 1024) {
            char *ib = (char *)malloc((size_t)isz);
            if (ib && fread(ib, 1, (size_t)isz, pf) == (size_t)isz) {
                char ih[256];
                snprintf(ih, sizeof(ih), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nCache-Control: max-age=86400\r\nConnection: close\r\n\r\n", ct, isz);
                send_all(fd, ih, strlen(ih)); send_all(fd, ib, (size_t)isz);
            }
            free(ib);
        }
        fclose(pf);
        goto cleanup;
    }
    if (strcmp(path, "/api/emu/frame") == 0) { /* v10.02: the emulator's picture for the web panel's touch pad (RGB565) */
        extern int g_emu_fb_w, g_emu_fb_h;
        extern uint32_t g_emu_screen[1920 * 1080];
        extern int g_emu_current_sys; /* EmuSystem (an int-sized enum) */
        const int ps1 = g_emu_current_sys == 2 /* EMU_SYS_PS1 (emu_core.h): composed full-screen by its own glue */;
        const int fw = ps1 && g_emu_fb_w > 0 ? 1000 : g_emu_fb_w, fh = g_emu_fb_h;
        int w, h, scale = 0, ox = 0, oy = 0;
        if (fw > 0 && fh > 0 && fw <= 640 && fh <= 512) { /* integer-scaled and centred: read the native pixels back */
            scale = 1920 / fw < 1080 / fh ? 1920 / fw : 1080 / fh; if (scale < 1) scale = 1;
            ox = (1920 - fw * scale) / 2; oy = (1080 - fh * scale) / 2;
            w = fw; h = fh;
            while (w > 400) { w /= 2; h /= 2; scale *= 2; }
        } else if (fw > 0) { w = 320; h = 180; }                   /* a full-screen core (PS1): the whole screen, scaled down */
        else { reply(fd, "204 No Content", "application/octet-stream", ""); goto cleanup; }
        const size_t n = 8 + (size_t)w * (size_t)h * 2;
        unsigned char *b = (unsigned char *)malloc(n);
        if (!b) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        b[0] = 'P'; b[1] = 'S'; b[2] = 'F'; b[3] = '1'; b[4] = (unsigned char)(w & 255); b[5] = (unsigned char)(w >> 8);
        b[6] = (unsigned char)(h & 255); b[7] = (unsigned char)(h >> 8);
        unsigned char *o = b + 8;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int sx = scale ? ox + x * scale + scale / 2 : x * 1920 / w;
                const int sy = scale ? oy + y * scale + scale / 2 : y * 1080 / h;
                const uint32_t p = g_emu_screen[(size_t)sy * 1920 + (size_t)sx]; /* ABGR */
                const unsigned r = p & 255, g = (p >> 8) & 255, bl = (p >> 16) & 255;
                const unsigned v = ((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3);
                *o++ = (unsigned char)(v & 255); *o++ = (unsigned char)(v >> 8);
            }
        char hh[200];
        snprintf(hh, sizeof hh, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", n);
        send_all(fd, hh, strlen(hh));
        send_all(fd, (const char *)b, n);
        free(b);
        goto cleanup;
    }
    if (strncmp(path, "/api/ms/", 8) == 0) { /* v10.02: every service of the app (psplay.cpp ppweb_ms) */
        extern char *ppweb_ms(const char *path, const char *query, const char *body);
        char *j = ppweb_ms(path, query, body);
        reply(fd, "200 OK", "application/json", j ? j : "{}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/signin") == 0) { /* v10.02: fill the console's active sign-in form from the phone / PC (/login is the PIN page) */
        static const char *kLoginPage = "<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
"<title>PS Play - sign in</title><style>\n"
"body{margin:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:#0b0f1a;color:#eef}\n"
".w{max-width:520px;margin:0 auto;padding:22px}h1{font-size:22px;margin:6px 0 4px}p{color:#9ab;font-size:14px;line-height:1.45}\n"
"label{display:block;margin:16px 0 6px;font-size:14px;color:#cde}input{width:100%;box-sizing:border-box;padding:13px;border-radius:10px;\n"
"border:1px solid #2a3550;background:#121a2b;color:#fff;font-size:16px}.b{display:block;width:100%;margin-top:20px;padding:14px;border:0;\n"
"border-radius:12px;background:#2e7cf6;color:#fff;font-size:17px;font-weight:600;text-align:center;text-decoration:none}\n"
".g{background:#1f2a40}.ok{color:#5fd38d}.st{margin-top:14px;font-size:14px}</style></head><body><div class=\"w\">\n"
"<h1 id=\"t\">PS Play</h1><p id=\"h\">Waiting for a sign-in form on the console...</p><div id=\"f\"></div><div class=\"st\" id=\"s\"></div></div><script>\n"
"let cur=\"\";async function poll(){try{const r=await fetch('/api/form');const j=await r.json();const k=JSON.stringify(j);if(k!==cur){cur=k;draw(j);}}catch(e){}\n"
"setTimeout(poll,1500);}function esc(x){return (x||'').replace(/[&<>\"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;'}[c]));}\n"
"function draw(j){const f=document.getElementById('f');document.getElementById('s').textContent='';\n"
"if(!j.active){document.getElementById('t').textContent='PS Play';document.getElementById('h').textContent='Open a sign-in on the console (a service, a key, a field): it appears here and you can fill it from this phone or PC.';f.innerHTML='';return;}\n"
"document.getElementById('t').textContent=j.title||'Sign in';document.getElementById('h').textContent=j.hint||'Fill in and send: the console continues by itself.';\n"
"let h='';if(j.auth_url){h+='<a class=\"b g\" href=\"'+esc(j.auth_url)+'\" target=\"_blank\" rel=\"noopener\">'+esc(j.auth_label||'Open the sign-in page')+'</a>';}\n"
"(j.fields||[]).forEach((x,i)=>{h+='<label>'+esc(x.label)+'</label><input id=\"v'+i+'\" '+(x.secret?'type=\"password\" ':'')+(x.value?'value=\"'+esc(x.value)+'\" ':'')+'autocomplete=\"off\" autocapitalize=\"none\">';});\n"
"h+='<button class=\"b\" onclick=\"send()\">Send to the console</button>';f.innerHTML=h;}\n"
"async function send(){const n=document.querySelectorAll('#f input').length;const v=[];for(let i=0;i<n;i++)v.push(document.getElementById('v'+i).value);\n"
"const b='v='+encodeURIComponent(v.join('\\x1f'));try{await fetch('/api/form',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b});\n"
"document.getElementById('s').innerHTML='<span class=\"ok\">Sent - look at the console.</span>';}catch(e){document.getElementById('s').textContent='Not sent: '+e;}}\n"
"poll();</script></body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", kLoginPage);
        goto cleanup;
    }
    /* v10.03: the phone passes a host's check (Cloudflare) in its own browser and sends the FILE LINK back - the phone
     * never downloads: you long-press the host's Download button and copy its link, then paste it here */
    if (strcmp(path, "/verify") == 0) {
        char u[2048], l[512];
        pthread_mutex_lock(&g_phone_mx);
        snprintf(u, sizeof u, "%s", g_verify_url);
        snprintf(l, sizeof l, "%s", g_verify_label);
        pthread_mutex_unlock(&g_phone_mx);
        char *html = malloc(16384);
        if (!html) goto cleanup;
        snprintf(html, 16384,
            "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>PS Play - verification</title><style>body{font-family:system-ui,sans-serif;background:#111418;color:#eee;margin:0;padding:18px}"
            "h1{font-size:22px}.c{background:#1b2028;border-radius:14px;padding:16px;margin:14px 0}a.b,button{display:block;width:100%%;box-sizing:border-box;"
            "text-align:center;padding:14px;border-radius:12px;border:0;font-size:17px;background:#2f6fed;color:#fff;text-decoration:none;margin-top:10px}"
            "ol{padding-left:20px;line-height:1.6}textarea{width:100%%;box-sizing:border-box;height:90px;border-radius:10px;border:1px solid #444;background:#0c0e12;color:#eee;"
            "font-size:15px;padding:10px}.m{color:#9aa;font-size:14px}#r{margin-top:10px;font-size:16px}</style></head><body>"
            "<h1>Verification for PS Play</h1><div class=m>%s</div>"
            "<div class=c><ol><li>Open the page and pass the check.</li>"
            "<li><b>Do not tap Download.</b> Long-press the <b>Download</b> button and choose <b>Copy link</b>.</li>"
            "<li>Come back here, paste the link and send it: <b>the PS5 downloads the file</b>, the phone does not.</li></ol>"
            "<a class=b href='%s' target=_blank rel=noopener>Open the page</a></div>"
            "<div class=c><textarea id=t placeholder='Paste the download link here'></textarea>"
            "<button onclick=\"var v=document.getElementById('t').value.trim();if(!v){return}"
            "fetch('/api/verify',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'v='+encodeURIComponent(v)})"
            ".then(function(){document.getElementById('r').textContent='Sent: the PS5 is downloading it.'})"
            ".catch(function(){document.getElementById('r').textContent='Could not reach the PS5'})\">Send to PS Play</button>"
            "<div id=r></div></div></body></html>",
            l[0] ? l : "No download is waiting for a check on the PS5.", u[0] ? u : "#");
        reply(fd, "200 OK", "text/html; charset=utf-8", html);
        free(html);
        goto cleanup;
    }
    if (strcmp(path, "/api/verify") == 0 && is_post && body) {
        char v[2048] = {0};
        query_param(body, "v", v, sizeof v);
        pthread_mutex_lock(&g_phone_mx);
        snprintf(g_verify_link, sizeof g_verify_link, "%s", v);
        g_verify_new = v[0] != 0;
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }
    if (strcmp(path, "/api/form") == 0 && !is_post) {
        char j[4096];
        pthread_mutex_lock(&g_phone_mx);
        snprintf(j, sizeof j, "%s", g_form_json);
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "application/json", j);
        goto cleanup;
    }
    if (strcmp(path, "/api/form") == 0 && is_post && body) {
        char v[4096] = {0};
        query_param(body, "v", v, sizeof v);
        pthread_mutex_lock(&g_phone_mx);
        snprintf(g_form_vals, sizeof g_form_vals, "%s", v);
        g_form_new = 1;
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }
    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0 || strcmp(path, "/panel") == 0 || strcmp(path, "/panel/") == 0) {
        /* b100: the control panel (webui/panel4, concept C) is the main page; panel3 stays at /panel3, the classic at /classic */
        /* b101: a newer panel can be dropped at /data/ps_play/webui/panel4.html (upload it from the panel's Files): served
         * instead of the built-in one, so a panel fix needs no new build. Delete the file to go back to the built-in panel. */
        {
            FILE *pf = fopen(PS_PLAY_DATA "/webui/panel4.html", "rb");
            if (pf) {
                char *ph = NULL;
                long pn = 0;
                if (fseek(pf, 0, SEEK_END) == 0 && (pn = ftell(pf)) > 0 && pn < 4L * 1024 * 1024 && fseek(pf, 0, SEEK_SET) == 0 && (ph = (char *)malloc((size_t)pn + 1)) != NULL) {
                    if (fread(ph, 1, (size_t)pn, pf) == (size_t)pn) { ph[pn] = 0; fclose(pf); pf = NULL; reply(fd, "200 OK", "text/html; charset=utf-8", ph); free(ph); goto cleanup; }
                    free(ph);
                }
                if (pf) fclose(pf);
            }
        }
        reply(fd, "200 OK", "text/html; charset=utf-8", (const char *)WEBUI4_PANEL);
        goto cleanup;
    }
    if (strcmp(path, "/panel3") == 0 || strcmp(path, "/panel3/") == 0) {
        reply(fd, "200 OK", "text/html; charset=utf-8", (const char *)WEBUI3_PANEL);
        goto cleanup;
    }
    if (strcmp(path, "/classic") == 0 || strcmp(path, "/classic/") == 0) { /* v8.78 panel, kept while the new one is checked */
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI2_INDEX);
        goto cleanup;
    }
    if (strcmp(path, "/v2/app.js") == 0) {
        reply(fd, "200 OK", "application/javascript; charset=utf-8", WEBUI2_JS);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/js") == 0) { /* v8.96: run JavaScript on the PS5 with Ladybird's LibJS (js.elf) */
        static pthread_mutex_t js_mx = PTHREAD_MUTEX_INITIALIZER;
        if (!is_post) { reply(fd, "405 Method Not Allowed", "application/json", "{\"ok\":false,\"err\":\"POST the code\"}"); goto cleanup; }
        if (pthread_mutex_trylock(&js_mx) != 0) { reply(fd, "409 Conflict", "application/json", "{\"ok\":false,\"err\":\"A script is already running\"}"); goto cleanup; }
        const size_t clen = (g_body_start && n > (ssize_t)(g_body_start - req)) ? (size_t)(n - (g_body_start - req)) : 0;
        mkdir(PS_PLAY_DATA "/ladybird", 0777);
        FILE *jf = fopen(PS_PLAY_DATA "/ladybird/test.js", "wb");
        if (jf) { if (clen) fwrite(g_body_start, 1, clen, jf); fclose(jf); }
        remove(PS_PLAY_DATA "/logs/ladybird_js.log");
        const char *elf = access(PS_PLAY_DATA "/ladybird/js.elf", R_OK) == 0 ? PS_PLAY_DATA "/ladybird/js.elf" : "/app0/assets/ladybird/js.elf";
        if (!jf || access(elf, R_OK) != 0)
        {
            pthread_mutex_unlock(&js_mx);
            reply(fd, "500 Error", "application/json", jf ? "{\"ok\":false,\"err\":\"js.elf is missing\"}" : "{\"ok\":false,\"err\":\"cannot write test.js\"}");
            goto cleanup;
        }
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (pp_payload_send("127.0.0.1", 9021, elf) != 0)
        {
            pthread_mutex_unlock(&js_mx);
            reply(fd, "503 Service Unavailable", "application/json", "{\"ok\":false,\"err\":\"The ELF loader is not listening on port 9021\"}");
            goto cleanup;
        }
        pp_log_write("webui", "js", "js.elf sent (%s), %zu bytes of code", elf, clen);
        long last = -1;
        int stable = 0, waited = 0;
        for (; waited < 200 && stable < 15; ++waited) /* 100 ms steps: done when the log stops growing for 1.5 s, 20 s at most */
        {
            usleep(100 * 1000);
            struct stat ls;
            const long sz = stat(PS_PLAY_DATA "/logs/ladybird_js.log", &ls) == 0 ? (long)ls.st_size : -1;
            stable = (sz > 0 && sz == last) ? stable + 1 : 0;
            last = sz;
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const long ms = (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        char *out = (char *)calloc(1, 262145);
        char *esc = (char *)malloc(262144 * 6 + 64);
        size_t on = 0;
        FILE *lf = fopen(PS_PLAY_DATA "/logs/ladybird_js.log", "rb");
        if (lf && out) { on = fread(out, 1, 262144, lf); out[on] = 0; }
        if (lf) fclose(lf);
        if (!out || !esc) { free(out); free(esc); pthread_mutex_unlock(&js_mx); reply(fd, "500 Error", "application/json", "{\"ok\":false,\"err\":\"oom\"}"); goto cleanup; }
        int eo = snprintf(esc, 64, "{\"ok\":true,\"timeout\":%s,\"ms\":%ld,\"out\":\"", stable < 15 ? "true" : "false", ms);
        eo += webui_jesc_text(out, esc + eo, 262144 * 6);
        snprintf(esc + eo, 8, "\"}");
        pp_log_write("webui", "js", "done in %ld ms, %zu bytes of output%s", ms, on, stable < 15 ? " (timeout)" : "");
        pthread_mutex_unlock(&js_mx);
        reply(fd, "200 OK", "application/json", esc);
        free(out);
        free(esc);
        goto cleanup;
    }
    /* ---------- v8.97: shop catalogs and Stremio for the web panel ---------- */
    if (strcmp(path, "/api/v2/shop/list") == 0) {
        extern char *pp_shop2_list_json(const char *root);
        char *j = pp_shop2_list_json(PS_PLAY_DATA);
        reply(fd, "200 OK", "application/json", j ? j : "{\"sections\":[]}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/items") == 0) {
        extern char *pp_shop2_items_json(const char *root, int sec, int from, int n, const char *q);
        char qs[16] = {0}, qf[16] = {0}, qn[16] = {0}, qq[200] = {0};
        if (query) { query_param(query, "s", qs, sizeof qs); query_param(query, "from", qf, sizeof qf); query_param(query, "n", qn, sizeof qn); query_param(query, "q", qq, sizeof qq); }
        char *j = pp_shop2_items_json(PS_PLAY_DATA, atoi(qs), atoi(qf), atoi(qn), qq);
        reply(fd, "200 OK", "application/json", j ? j : "{\"total\":0,\"items\":[]}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/add") == 0 && is_post && body) {
        extern int pp_shop2_validate(const char *body, size_t len, int *seen);
        extern void pp_wb_cmd(const char *cmd);
        char u[2048] = {0}, nm[200] = {0}, rp[8] = {0}, fname[128], full[400];
        query_param(body, "url", u, sizeof u);
        query_param(body, "name", nm, sizeof nm);
        query_param(body, "replace", rp, sizeof rp);
        if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"err\":\"The address must start with http:// or https://\"}"); goto cleanup; }
        wv2_cat_name(nm, u, fname, sizeof fname);
        snprintf(full, sizeof full, PS_PLAY_DATA "/catalogs/%s.json", fname);
        if (access(full, F_OK) == 0 && rp[0] != '1') { reply(fd, "409 Conflict", "application/json", "{\"ok\":false,\"err\":\"exists\"}"); goto cleanup; }
        size_t blen = 0;
        char *cb = wv2_http_get(u, 64u << 20, &blen);
        if (!cb) { reply(fd, "502 Bad Gateway", "application/json", "{\"ok\":false,\"err\":\"The console could not download it\"}"); goto cleanup; }
        int seen = 0;
        const int cnt = pp_shop2_validate(cb, blen, &seen);
        char msg[300];
        if (cnt <= 0) {
            free(cb);
            snprintf(msg, sizeof msg, "{\"ok\":false,\"err\":\"%s\",\"seen\":%d}", seen ? "No entry has both a title and a link" : "This is not a catalog (no list of entries found)", seen);
            reply(fd, "422 Unprocessable Entity", "application/json", msg);
            goto cleanup;
        }
        mkdir(PS_PLAY_DATA "/catalogs", 0777);
        FILE *cf = fopen(full, "wb");
        const int wrote = cf && fwrite(cb, 1, blen, cf) == blen;
        if (cf) fclose(cf);
        free(cb);
        if (!wrote) { reply(fd, "500 Error", "application/json", "{\"ok\":false,\"err\":\"Cannot write the file\"}"); goto cleanup; }
        pp_wb_cmd("shopreload");
        char fe[300];
        webui_jesc(fname, fe, sizeof fe);
        snprintf(msg, sizeof msg, "{\"ok\":true,\"count\":%d,\"file\":\"%s.json\"}", cnt, fe);
        pp_log_write("webui", "shop", "catalog added from the panel: %s (%d entries)", full, cnt);
        reply(fd, "200 OK", "application/json", msg);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/del") == 0 && is_post && body) {
        extern void pp_wb_cmd(const char *cmd);
        char fn2[200] = {0}, full[400];
        query_param(body, "file", fn2, sizeof fn2);
        const size_t fl = strlen(fn2);
        if (!fn2[0] || strchr(fn2, '/') || fl < 6 || strcasecmp(fn2 + fl - 5, ".json")) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false}"); goto cleanup; }
        snprintf(full, sizeof full, PS_PLAY_DATA "/catalogs/%s", fn2);
        const int ok = remove(full) == 0;
        if (ok) pp_wb_cmd("shopreload");
        pp_log_write("webui", "shop", "catalog removed from the panel: %s (%s)", full, ok ? "ok" : "failed");
        reply(fd, ok ? "200 OK" : "404 Not Found", "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/shop/reload") == 0 && is_post) {
        extern void pp_wb_cmd(const char *cmd);
        pp_wb_cmd("shopreload");
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/fetch") == 0) {
        char u[2048] = {0};
        if (query) query_param(query, "u", u, sizeof u);
        if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) { reply(fd, "400 Bad Request", "application/json", "{\"err\":\"bad url\"}"); goto cleanup; }
        size_t blen = 0;
        char *fb = wv2_http_get(u, 8u << 20, &blen);
        if (!fb) { reply(fd, "502 Bad Gateway", "application/json", "{\"err\":\"unreachable\"}"); goto cleanup; }
        char hh[200];
        snprintf(hh, sizeof hh, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", blen);
        send_all(fd, hh, strlen(hh));
        send_all(fd, fb, blen);
        free(fb);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */
        extern char *pp_wb_get(const char *key);
        char k[32] = {0};
        if (query) query_param(query, "k", k, sizeof(k));
        char *j = k[0] ? pp_wb_get(k) : NULL;
        reply(fd, "200 OK", "application/json", j ? j : "{\"pending\":true}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/epg") == 0) { /* v8.80: one channel's programmes */
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        char qi[16] = {0}, qh[8] = {0};
        if (query) { query_param(query, "i", qi, sizeof(qi)); query_param(query, "h", qh, sizeof(qh)); }
        const int ci = atoi(qi);
        int hh = atoi(qh);
        if (hh < 1 || hh > 48) hh = 8;
        if (!qi[0] || ci < 0 || ci >= g_iptv_count) { reply(fd, "404 Not Found", "application/json", "{\"items\":[]}"); goto cleanup; }
        static pp_epg_slot sl[96];
        const long now = (long)time(NULL);
        const int ns = pp_epg_schedule(g_iptv[ci].tvg_id, g_iptv[ci].name, now - 3 * 3600, now + (long)hh * 3600, sl, 96);
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        char e1[400], e2[220];
        webui_jesc(g_iptv[ci].name, e1, sizeof(e1));
        int o = snprintf(json, 65536, "{\"now\":%ld,\"name\":\"%s\",\"items\":[", now, e1);
        for (int k = 0; k < ns && o < 64000; ++k) {
            webui_jesc(sl[k].title, e2, sizeof(e2));
            o += snprintf(json + o, 65536 - (size_t)o, "%s{\"s\":%ld,\"e\":%ld,\"t\":\"%s\"}", k ? "," : "", sl[k].start, sl[k].stop, e2);
        }
        snprintf(json + o, 65536 - (size_t)o, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/epgnow") == 0) { /* v8.80: on now / next for many channels at once */
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        char qf[16] = {0}, qn[16] = {0};
        if (query) { query_param(query, "from", qf, sizeof(qf)); query_param(query, "n", qn, sizeof(qn)); }
        int from = atoi(qf), cnt = qn[0] ? atoi(qn) : 300;
        if (from < 0) from = 0;
        if (cnt < 1 || cnt > 800) cnt = 300;
        char *json = (char *)malloc(1 << 18);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int o = snprintf(json, 1 << 18, "[");
        int first = 1;
        for (int k = from; k < g_iptv_count && k < from + cnt && o < (1 << 18) - 1024; ++k) {
            char nowt[96] = {0}, nxt[96] = {0}, e1[220], e2[220];
            int pct = -1, left = -1;
            if (!pp_epg_now_next(g_iptv[k].tvg_id, g_iptv[k].name, nowt, sizeof(nowt), nxt, sizeof(nxt), &pct, &left)) continue;
            webui_jesc(nowt, e1, sizeof(e1));
            webui_jesc(nxt, e2, sizeof(e2));
            o += snprintf(json + o, (1 << 18) - (size_t)o, "%s{\"i\":%d,\"now\":\"%s\",\"next\":\"%s\",\"p\":%d,\"m\":%d}", first ? "" : ",", k, e1, e2, pct, left);
            first = 0;
        }
        snprintf(json + o, (1 << 18) - (size_t)o, "]");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/cmd") == 0 && is_post && body) { /* v8.79: a command for the app */
        extern void pp_wb_cmd(const char *cmd);
        char *cm = (char *)calloc(1, 4096);   /* b42: service nodes can carry long links (was 700); per request: thread safe */
        if (cm) query_param(body, "c", cm, 4096);
        const int have = cm && cm[0];
        if (have) pp_wb_cmd(cm);
        free(cm);
        reply(fd, "200 OK", "application/json", have ? "{\"ok\":true}" : "{\"ok\":false}");
        goto cleanup;
    }
    if (strcmp(path, "/v2/app.css") == 0) {
        reply(fd, "200 OK", "text/css; charset=utf-8", WEBUI2_CSS);
        goto cleanup;
    }
    if (strcmp(path, "/legacy") == 0 || strcmp(path, "/legacy/") == 0) { /* v8.78: the previous panel, whole */
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI_INDEX);
        goto cleanup;
    }
    /* v8.46: PWA - manifest, service worker, icons */
    if (strcmp(path, "/manifest.webmanifest") == 0) {
        reply(fd, "200 OK", "application/manifest+json",
              "{\"name\":\"PS Play Control Center\",\"short_name\":\"PS Play\",\"id\":\"/\",\"start_url\":\"/\","
              "\"scope\":\"/\",\"display\":\"standalone\",\"orientation\":\"any\","
              "\"background_color\":\"#0b0e14\",\"theme_color\":\"#0b0e14\","
              "\"description\":\"Control your PS Play console from any device.\","
              "\"share_target\":{\"action\":\"/\",\"method\":\"GET\",\"params\":{\"title\":\"title\",\"text\":\"text\",\"url\":\"url\"}}," /* v8.78 */
              "\"icons\":[{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"any\"}," /* v8.96: real size */
              "{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"maskable\"}]}");
        goto cleanup;
    }
    if (strcmp(path, "/sw.js") == 0) {
        reply(fd, "200 OK", "application/javascript", WEBUI_SW);
        goto cleanup;
    }
    if (strcmp(path, "/icon-192.png") == 0 || strcmp(path, "/icon-512.png") == 0) {
        FILE *pf = fopen("/app0/sce_sys/icon0.png", "rb"); /* v10.03: always PS Play's own icon (the user's request) */
        /* v1.005 FIX: favicon fell back to the MediaHub tile icon; use the PS Play logo instead. */
        if (!pf) pf = fopen("/app0/assets/icons/tile_psplay.png", "rb");
        if (!pf) { reply(fd, "404 Not Found", "text/plain", "no icon\n"); goto cleanup; }
        fseek(pf, 0, SEEK_END); long isz = ftell(pf); fseek(pf, 0, SEEK_SET);
        if (isz > 0 && isz < 4 * 1024 * 1024) {
            char *ib = (char *)malloc((size_t)isz);
            if (ib && fread(ib, 1, (size_t)isz, pf) == (size_t)isz) {
                char ih[256];
                snprintf(ih, sizeof(ih), "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %ld\r\n"
                         "Cache-Control: max-age=86400\r\nConnection: close\r\n\r\n", isz);
                send_all(fd, ih, strlen(ih)); send_all(fd, ib, (size_t)isz);
            }
            free(ib);
        }
        fclose(pf);
        goto cleanup;
    }

    /* v71: pagina mobile /send — il telefono scansiona il QR nella pagina
     * Downloads della console e incolla qui un link da scaricare. */

    /* ==== v101.30: /api/shopcat + /shop page ==== */
    if (strcmp(path, "/api/shopcat") == 0) {
        extern int  shop_cat_total_g(int);
        extern const char *shop_cat_title_g(int, int);
        extern const char *shop_cat_poster_g(int, int);
        extern const char *shop_cat_id_g(int, int);
        extern long shop_cat_size_g(int, int);
        extern int  shop_cat_nlinks_g(int, int);
        extern const char *shop_cat_link_g(int, int, int);
        extern const char *shop_cat_lname_g(int, int, int);
        int cat = 0, from = 0, i, shown = 0, cap = 48;
        char qbuf[64] = {0}, lq[64];
        if (!query) query = "";
        const char *p1 = strstr(query, "cat=");
        const char *p2 = strstr(query, "from=");
        const char *p3 = strstr(query, "n=");
        const char *p4 = strstr(query, "q=");
        if (p1) cat  = atoi(p1 + 4);
        if (p2) from = atoi(p2 + 5);
        if (p3) cap  = atoi(p3 + 2);
        if (cap <= 0 || cap > 48) cap = 48;
        if (p4) {
            int k = 0;
            p4 += 2;
            while (*p4 && *p4 != '&' && k < (int)sizeof(qbuf) - 1) {
                if (*p4 == '%' && p4[1] && p4[2]) {
                    char hx[3] = { p4[1], p4[2], 0 };
                    qbuf[k++] = (char)strtol(hx, NULL, 16);
                    p4 += 3;
                } else if (*p4 == '+') { qbuf[k++] = ' '; p4++; }
                else qbuf[k++] = *p4++;
            }
            qbuf[k] = 0;
        }
        for (i = 0; qbuf[i]; i++) lq[i] = (char)tolower((unsigned char)qbuf[i]);
        lq[i] = 0;
        {
            int total = shop_cat_total_g(cat);
            char *heap = (char *)calloc(1, 1 << 19);
            int off = 0, j;
            if (!heap) { reply(fd, "500 Error", "text/plain", "oom"); return; }
            off += snprintf(heap + off, (1 << 19) - off, "{\"total\":%d,\"items\":[", total);
            for (i = from; i < total && shown < cap; i++) {
                const char *tt = shop_cat_title_g(cat, i);
                char lt[256]; int k2, nl;
                for (k2 = 0; tt[k2] && k2 < 255; k2++) lt[k2] = (char)tolower((unsigned char)tt[k2]);
                lt[k2] = 0;
                if (qbuf[0] && !strstr(lt, lq)) continue;
                nl = shop_cat_nlinks_g(cat, i);
                if (nl > 6) nl = 6;
                off += snprintf(heap + off, (1 << 19) - off, "%s{\"t\":\"", shown ? "," : "");
                json_escape(tt, heap + off, (1 << 19) - off); off = (int)strlen(heap);
                off += snprintf(heap + off, (1 << 19) - off, "\",\"p\":\"");
                json_escape(shop_cat_poster_g(cat, i), heap + off, (1 << 19) - off); off = (int)strlen(heap);
                off += snprintf(heap + off, (1 << 19) - off, "\",\"id\":\"");
                json_escape(shop_cat_id_g(cat, i), heap + off, (1 << 19) - off); off = (int)strlen(heap);
                off += snprintf(heap + off, (1 << 19) - off, "\",\"sz\":%ld,\"lk\":[",
                                shop_cat_size_g(cat, i));
                for (j = 0; j < nl; j++) {
                    off += snprintf(heap + off, (1 << 19) - off, "%s{\"n\":\"", j ? "," : "");
                    json_escape(shop_cat_lname_g(cat, i, j), heap + off, (1 << 19) - off); off = (int)strlen(heap);
                    off += snprintf(heap + off, (1 << 19) - off, "\",\"u\":\"");
                    json_escape(shop_cat_link_g(cat, i, j), heap + off, (1 << 19) - off); off = (int)strlen(heap);
                    off += snprintf(heap + off, (1 << 19) - off, "\"}");
                }
                off += snprintf(heap + off, (1 << 19) - off, "]}");
                shown++;
            }
            off += snprintf(heap + off, (1 << 19) - off, "]}");
            reply(fd, "200 OK", "application/json", heap);
            free(heap);
            return;
        }
    }
    if (strcmp(path, "/shop") == 0) {
        static const char SHOP_PAGE[] =
"<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>PSPlay Store</title><style>"
"*{box-sizing:border-box;margin:0;padding:0}"
"body{background:#070b16;color:#eef2fa;font-family:Segoe UI,Roboto,sans-serif;display:flex;min-height:100vh}"
"#side{width:234px;flex:none;background:#0b1122;border-right:1px solid #1c2745;padding:16px 12px;position:sticky;top:0;height:100vh;overflow-y:auto}"
"#side h1{font-size:15px;color:#38bdf8;margin:0 0 14px 4px;letter-spacing:1px}"
"#search{width:100%;padding:11px 12px;border-radius:10px;border:1px solid #1c2745;background:#0d1428;color:#eef2fa;font-size:14px;margin-bottom:14px}"
".cat{display:flex;align-items:center;justify-content:space-between;padding:12px 12px;border-radius:10px;cursor:pointer;margin-bottom:6px;background:#0d1428;border:1px solid #1c2745}"
".cat:hover{border-color:#2f7cf6}"
".cat.on{background:#14203d;border-color:#2f7cf6}"
".cat b{font-size:14px}"
".cat span{background:#0c2417;color:#2dd26f;border:1px solid #1c5a35;border-radius:7px;padding:2px 8px;font-size:12px}"
"#main{flex:1;padding:22px 26px}"
"#head{display:flex;align-items:baseline;justify-content:space-between;margin-bottom:18px}"
"#head h2{font-size:22px}"
"#cnt{color:#8a93ad;font-size:13px}"
"#grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:16px}"
".card{background:#101830;border:1px solid #1c2745;border-radius:12px;overflow:hidden;cursor:pointer;transition:transform .12s}"
".card:hover{transform:translateY(-4px);border-color:#2f7cf6}"
".card img{width:100%;aspect-ratio:3/4;object-fit:cover;display:block;background:#0b1120}"
".card .t{padding:8px 10px 4px;font-size:12.5px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
".card .s{padding:0 10px 10px;font-size:11px;color:#8a93ad}"
"#more{display:block;margin:22px auto;padding:12px 40px;border-radius:12px;border:1px solid #2f7cf6;background:#14203d;color:#eef2fa;font-size:15px;cursor:pointer}"
"#modal{position:fixed;inset:0;background:rgba(3,5,10,.8);display:none;align-items:center;justify-content:center;padding:20px}"
"#box{background:#101830;border:1px solid #2f7cf6;border-radius:16px;max-width:760px;width:100%;max-height:90vh;overflow-y:auto;padding:22px}"
"#box img{width:180px;border-radius:10px;float:left;margin:0 18px 12px 0}"
"#box h3{font-size:20px;margin-bottom:6px}"
".meta{color:#8a93ad;font-size:13px;margin-bottom:12px}"
".lk{display:flex;align-items:center;gap:10px;background:#1a2b52;border:1px solid #2c3f77;border-radius:10px;padding:10px 12px;margin-bottom:8px}"
".lk .nm{font-size:13px;flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}"
"button{padding:8px 16px;border-radius:9px;border:0;font-weight:600;cursor:pointer;font-size:13px}"
".bres{background:#2f7cf6;color:#fff}.bdl{background:#2dd26f;color:#04110a}.bx{background:#334155;color:#fff}"
"#dirin{width:100%;padding:10px;border-radius:9px;border:1px solid #2c3f77;background:#0d1428;color:#eef2fa;margin:8px 0;font-size:13px}"
"#msg{font-size:13px;color:#ffb020;margin:8px 0}"
"#x{position:sticky;top:0;float:right}"
"</style></head><body>"
"<div id='side'><h1>PS PLAY STORE</h1>"
"<input id='search' placeholder='Search games...' oninput='debounce()'>"
"<div id='cats'></div></div>"
"<div id='main'><div id='head'><h2 id='ct'>PS5</h2><span id='cnt'></span></div>"
"<div id='grid'></div><button id='more' onclick='load()'>Load more</button></div>"
"<div id='modal' onclick='if(event.target==this)closeM()'><div id='box'>"
"<button id='x' class='bx' onclick='closeM()'>X</button><div id='bdet'></div></div></div>"
"<script>"
"let cat=0,from=0,q='',cur=null;"
"const $=id=>document.getElementById(id);"
"function esc(s){return (s||'').replace(/[&<>\"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;'}[c]))}"
"async function api(u,o){const r=await fetch(u,o);return r.json()}"
"function debounce(){clearTimeout(window._t);window._t=setTimeout(()=>{q=$('search').value;loadCat(cat)},350)}"
"function loadCat(c){cat=c;from=0;$('grid').innerHTML='';load()}"
"async function boot(){const names=['PS5','PS4','PS3','PS2','PS1'];let html='';"
" for(let c=0;c<5;c++){const d=await api('/api/shopcat?cat='+c+'&from=0&n=0');"
"  html+='<div class=\"cat'+(c==cat?' on':'')+'\" onclick=\"selCat('+c+')\"><b>'+names[c]+'</b><span>'+d.total+'</span></div>'}"
" $('cats').innerHTML=html;load()}"
"function selCat(c){document.querySelectorAll('.cat').forEach((e,i)=>e.classList.toggle('on',i==c));$('ct').textContent=['PS5','PS4','PS3','PS2','PS1'][c];loadCat(c)}"
"async function load(){$('more').textContent='Loading...';"
" const d=await api('/api/shopcat?cat='+cat+'&from='+from+'&q='+encodeURIComponent(q));"
" d.items.forEach(it=>{const im=it.p?('/api/poster?url='+encodeURIComponent(it.p)):'';"
"  $('grid').insertAdjacentHTML('beforeend','<div class=\"card\" onclick=\\'openG('+JSON.stringify(it).replace(/'/g,\"\\'\")+')\\'>'+"
"   (im?'<img loading=\"lazy\" src=\"'+im+'\">':'')+"
"   '<div class=\"t\">'+esc(it.t)+'</div><div class=\"s\">'+(it.sz?(it.sz/1073741824).toFixed(1)+' GB':'')+'</div></div>')});"
" from+=d.items.length;$('cnt').textContent=d.total+' games';$('more').textContent='Load more';"
" $('more').style.display=from>=d.total?'none':'block'}"
"function openG(it){cur=it;"
" let h='<img src=\"'+(it.p?('/api/poster?url='+encodeURIComponent(it.p)):'')+'\" onerror=\"this.style.display=\\'none\\'\">'+"
"  '<h3>'+esc(it.t)+'</h3><div class=\"meta\">'+(it.id?esc(it.id)+' &middot; ':'')+(it.sz?(it.sz/1073741824).toFixed(1)+' GB':'')+'</div>';"
" if(it.lk&&it.lk.length){h+='<div style=\"clear:both;margin-top:10px\">'+it.lk.map((l,i)=>"
"  '<div class=\"lk\"><span class=\"nm\">'+esc(l.n||('Mirror '+(i+1)))+'</span>'+"
"  '<button class=\"bres\" onclick=\"resolve(\\''+l.u.replace(/'/g,\"\\'\")+'\\','+i+')\">Resolve</button>'+"
"  '<button class=\"bdl\" id=\"dl'+i+'\" style=\"display:none\" onclick=\"dl(this.dataset.u)\">Download</button></div>').join('')+'</div>'}"
" h+='<div id=\"msg\"></div><div style=\"clear:both;margin-top:12px;font-size:13px;color:#8a93ad\">Direct link (post-Cloudflare):</div>'+"
"  '<input id=\"dirin\" placeholder=\"https://.../file.pkg\"><button class=\"bdl\" onclick=\"dl(document.getElementById(\\'dirin\\').value)\">Download direct link</button>';"
" $('bdet').innerHTML=h;$('modal').style.display='flex'}"
"function closeM(){$('modal').style.display='none'}"
"async function resolve(u,i){const m=$('msg');m.textContent='Resolving '+u.slice(0,60)+'...';"
" const r=await api('/api/resolve',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'url='+encodeURIComponent(u)});"
" if(r.status=='ok'){const b=$('dl'+i);b.style.display='inline-block';b.dataset.u=r.direct;m.textContent='Resolved: '+r.direct.slice(0,80)}"
" else if(r.status=='captcha'){m.textContent='Captcha richiesto: '+r.message}"
" else{m.textContent='Needs browser: pass the Cloudflare check in the browser, copy the direct link and use the field below.'}}"
"async function dl(u){if(!u)return;const m=$('msg');"
" const r=await api('/api/downloads',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'url='+encodeURIComponent(u)+'&path=/data/etahen/games'});"
" m.textContent=r.ok?'Download started: '+u.slice(0,80):('Error: '+(r.error||'?'))}"
"boot();"
"</script></body></html>"
;
        reply(fd, "200 OK", "text/html; charset=utf-8", SHOP_PAGE);
        return;
    }
    /* v8.14: phone companion page + API */
    if (strcmp(path, "/phone") == 0) {
        static const char PHONE_PAGE[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1,user-scalable=no'>"
            "<meta name='theme-color' content='#0b0e14'><link rel='manifest' href='/phone.webmanifest'>"
            "<link rel='apple-touch-icon' href='/phone-icon.png'><meta name='apple-mobile-web-app-capable' content='yes'>"
            "<title>PS Play</title><style>"
            "*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}body{margin:0;background:#0b0e14;color:#e8eaf0;"
            "font-family:sans-serif;user-select:none}header{display:flex;gap:6px;padding:12px;position:sticky;top:0;background:#0b0e14}"
            "header button{flex:1;padding:12px;border:0;border-radius:12px;background:#151a26;color:#9aa3b8;font-size:15px}"
            "header button.on{background:#2e86c1;color:#fff}section{display:none;padding:14px}section.on{display:block}"
            ".pad{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;max-width:330px;margin:10px auto}"
            ".k{height:74px;border:0;border-radius:18px;background:#151a26;color:#e8eaf0;font-size:26px}"
            ".k:active,.k.press{background:#2e86c1}.row{display:flex;gap:10px;max-width:330px;margin:10px auto}.row .k{flex:1;height:56px;font-size:17px}"
            "textarea{width:100%;height:120px;padding:12px;font-size:17px;border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0}"
            ".big{width:100%;margin-top:12px;padding:16px;border:0;border-radius:12px;background:#2e86c1;color:#fff;font-size:17px;font-weight:600}"
            ".dim{color:#8a93a8}#toast{position:fixed;left:12px;right:12px;bottom:16px;padding:14px;border-radius:12px;"
            "background:#1f8f5a;color:#fff;display:none;font-size:15px}progress{width:100%;height:10px}"
            "</style></head><body><header><button data-t='r' class='on'>Remote</button><button data-t='k'>Keyboard</button>"
            "<button data-t='n'>Now playing</button><button data-t='p'>Photos</button>"
            "<button data-t='fu'>Files</button></header>"
            "<section id='r' class='on'><div class='row'><button class='k' data-m='400'>L1</button><button class='k' data-m='100'>L2</button>"
            "<button class='k' data-m='200'>R2</button><button class='k' data-m='800'>R1</button></div>"
            "<div class='pad'><span></span><button class='k' data-m='10'>&#9650;</button><span></span>"
            "<button class='k' data-m='80'>&#9664;</button><button class='k' data-m='4000'>&#10005;</button>"
            "<button class='k' data-m='20'>&#9654;</button><span></span><button class='k' data-m='40'>&#9660;</button><span></span></div>"
            "<div class='row'><button class='k' data-m='8000'>&#9633;</button><button class='k' data-m='1000'>&#9651;</button>"
            "<button class='k' data-m='2000'>&#9675;</button><button class='k' data-m='8'>Options</button></div></section>"
            "<section id='k'><p class='dim'>Type here: the text goes into PS Play's keyboard, or is kept for the next "
            "time it opens (links, passwords, searches).</p><textarea id='tx' autocapitalize='off'></textarea>"
            "<button class='big' onclick='sendTx()'>Send to PS Play</button></section>"
            "<section id='n'><h2 id='nt'>Nothing playing</h2><p class='dim' id='np'></p><progress id='pb' max='1' value='0'></progress>"
            "<button class='big' id='cont' onclick='cont()' style='display:none'>Continue on this phone</button>"
            "<h3 style='margin-top:30px'>From PS Play</h3><textarea id='clip' readonly style='height:70px'></textarea>"
            "<button class='big' onclick='cpy()'>Copy</button>"
            "<h3 style='margin-top:30px'>Play on PS Play</h3><input id='hu' placeholder='https://... video link' "
            "style='width:100%;padding:12px;font-size:16px;border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0'>"
            "<input id='ht' placeholder='start at mm:ss (optional)' style='width:100%;margin-top:8px;padding:12px;font-size:16px;"
            "border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0'>"
            "<button class='big' onclick='hand()'>Play on PS Play</button></section>"
            "<section id='p'><p class='dim'>Choose photos and videos: they are copied to the console "
            "(Gallery). Files already sent from this phone are skipped.</p>"
            "<input type='file' id='pf' multiple accept='image/*,video/*' style='width:100%;padding:16px;"
            "background:#141926;border-radius:12px;color:#e8eaf0'><button class='big' onclick='upPhotos()'>Copy to PS Play</button>"
            "<p id='pst' class='dim'></p></section>"
            "<section id='fu'><p class='dim'>Upload ANY file to the console. It is saved with its real name and "
            "extension, and sorted by type: playlists (.m3u/.m3u8) go to IPTV, guides (.xml/.epg/.xmltv) to the EPG, "
            ".pkg to the PKG installer, ROMs to the emulators, archives/videos/music/documents to your Downloads.</p>"
            "<select id='fdest' style='width:100%;padding:12px;margin-bottom:8px;border-radius:12px;border:1px solid "
            "#2a3040;background:#141926;color:#e8eaf0'>"
            "<option value='auto'>Auto (by file type)</option><option value='downloads'>Downloads</option>"
            "<option value='iptv'>IPTV playlists</option><option value='epg'>EPG / TV guide</option>"
            "<option value='pkg'>PKG installer</option><option value='roms'>Emulator ROMs</option>"
            "<option value='catalogs'>Catalogs (Shop/Payload)</option></select>"
            "<input type='file' id='ff' multiple style='width:100%;padding:16px;background:#141926;border-radius:12px;"
            "color:#e8eaf0'><button class='big' onclick='upFiles()'>Upload to PS Play</button>"
            "<p id='fst' class='dim'></p></section>"
            "<div id='toast'></div><script>"
            "var $=function(s){return document.querySelector(s)};"
            "document.querySelectorAll('header button').forEach(function(b){b.onclick=function(){"
            "document.querySelectorAll('header button,section').forEach(function(x){x.classList.remove('on')});"
            "b.classList.add('on');$('#'+b.dataset.t).classList.add('on');}});"
            "function pad(m){fetch('/api/pad?mask='+m).catch(function(){})}"
            "document.querySelectorAll('.k').forEach(function(b){var m=b.dataset.m;"
            "b.addEventListener('touchstart',function(e){e.preventDefault();b.classList.add('press');pad(m);if(navigator.vibrate)navigator.vibrate(12)});"
            "b.addEventListener('touchend',function(){b.classList.remove('press');pad('0')});"
            "b.addEventListener('mousedown',function(){pad(m)});b.addEventListener('mouseup',function(){pad('0')});});"
            "function toast(t){var e=$('#toast');e.textContent=t;e.style.display='block';if(navigator.vibrate)navigator.vibrate([60,40,60]);"
            "clearTimeout(window.tt);window.tt=setTimeout(function(){e.style.display='none'},4000)}"
            "function sendTx(){var v=$('#tx').value;if(!v)return;fetch('/api/kbd',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'t='+encodeURIComponent(v)}).then(function(){toast('Sent');$('#tx').value='';})}"
            "var now=null;function fmt(s){s=Math.max(0,s|0);return Math.floor(s/60)+':'+('0'+s%60).slice(-2)}"
            "function poll(){fetch('/api/now').then(function(r){return r.json()}).then(function(j){now=j;"
            "$('#nt').textContent=j.playing?j.title:'Nothing playing';$('#np').textContent=j.playing?fmt(j.pos)+' / '+fmt(j.dur):'';"
            "$('#pb').value=j.dur?j.pos/j.dur:0;$('#cont').style.display=j.playing&&j.url?'block':'none';}).catch(function(){})}"
            "function cont(){if(!now)return;var u=now.url.indexOf('http')==0?now.url:'/api/fs/get?inline=1&path='+encodeURIComponent(now.url);"
            "location.href=u+'#t='+(now.pos|0);}"
            "var seq=-1;function ev(){fetch('/api/events?since='+seq).then(function(r){return r.json()}).then(function(j){"
            "if(seq>=0)j.events.forEach(function(t){toast(t)});seq=j.seq;}).catch(function(){})}"
            "function cpy(){var t=$('#clip');t.select();try{document.execCommand('copy');toast('Copied')}catch(e){}}"
            "function clip(){fetch('/api/clip').then(function(r){return r.json()}).then(function(j){if($('#clip').value!=j.text)$('#clip').value=j.text}).catch(function(){})}"
            "function hand(){var u=$('#hu').value.trim();if(!u)return;var t=$('#ht').value.trim(),s=0;"
            "if(t){var p=t.split(':');s=p.length>1?(+p[0])*60+(+p[1]):+p[0]}"
            "fetch('/play?u='+encodeURIComponent(u+(s>0?'#t='+(s|0):''))).then(function(){toast('Sent to PS Play')})}"
            "setInterval(clip,3000);clip();"
            "function upPhotos(){var fs=Array.prototype.slice.call($('#pf').files),sent={};"
            "try{sent=JSON.parse(localStorage.getItem('pp_sent')||'{}')}catch(e){}"
            "fs=fs.filter(function(f){return !sent[f.name+'|'+f.size]});var i=0,tot=fs.length;"
            "if(!tot){$('#pst').textContent='Nothing new to copy.';return}"
            "function nx(){if(i>=tot){$('#pst').textContent='Done: '+tot+' files copied.';toast('Photos copied');return}"
            "var f=fs[i],x=new XMLHttpRequest();x.open('POST','/upload/photo',true);x.setRequestHeader('X-Filename',f.name);"
            "x.upload.onprogress=function(e){if(e.lengthComputable)$('#pst').textContent=(i+1)+'/'+tot+'  '+f.name+'  '+Math.round(e.loaded*100/e.total)+'%'};"
            "x.onload=function(){sent[f.name+'|'+f.size]=1;localStorage.setItem('pp_sent',JSON.stringify(sent));i++;nx()};"
            "x.onerror=function(){$('#pst').textContent='Error on '+f.name};x.send(f)}nx()}"
            "function upFiles(){var fs=Array.prototype.slice.call($('#ff').files);var d=$('#fdest').value;"
            "var i=0,tot=fs.length;if(!tot){$('#fst').textContent='Pick one or more files.';return}"
            "function nx(){if(i>=tot){$('#fst').textContent='Done: '+tot+' file(s) uploaded.';toast('Uploaded');return}"
            "var f=fs[i],x=new XMLHttpRequest();x.open('POST','/upload/file?dest='+d,true);"
            "x.setRequestHeader('X-Filename',encodeURIComponent(f.name));x.setRequestHeader('X-Filename-Encoding','percent');"
            "x.upload.onprogress=function(e){if(e.lengthComputable)$('#fst').textContent=(i+1)+'/'+tot+'  '+f.name+'  '+"
            "Math.round(e.loaded/e.total*100)+'%'};"
            "x.onload=function(){i++;nx()};x.onerror=function(){$('#fst').textContent='Error on '+f.name};x.send(f)}nx()}"
            "poll();ev();setInterval(poll,2000);setInterval(ev,4000);"
            "</script></body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", PHONE_PAGE);
        goto cleanup;
    }
    if (strcmp(path, "/media") == 0) { /* v8.18: the console's videos and music for any device */
        size_t len = 0, cap = 65536;
        int count = 0;
        char *list = (char *)malloc(cap);
        if (!list) { reply(fd, "500 Error", "text/plain", "no memory\n"); goto cleanup; }
        list[0] = 0;
        media_scan("/data/ps_play", 0, &list, &len, &cap, &count);
        for (int u = 0; u < 4; u++) { char up[32]; snprintf(up, sizeof(up), "/mnt/usb%d", u); media_scan(up, 0, &list, &len, &cap, &count); }
        static const char HEAD_[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>PS Play media</title><style>body{margin:0;padding:14px;background:#0b0e14;color:#e8eaf0;"
            "font-family:sans-serif}.r{display:flex;gap:12px;align-items:center;padding:12px;border-radius:12px;"
            "background:#141926;margin:8px 0}.i{font-size:24px;width:30px;text-align:center}b{display:block;"
            "word-break:break-all}small{color:#8a93a8;margin-right:10px}a{display:inline-block;margin:6px 10px 0 0;"
            "padding:6px 14px;border-radius:8px;background:#2e86c1;color:#fff;text-decoration:none}</style></head>"
            "<body><h2>PS Play media</h2><p style='color:#8a93a8'>Videos and music on the console. Play opens them "
            "in this browser, VLC in the VLC app.</p>";
        char tail[160];
        snprintf(tail, sizeof(tail), "%s<p style='color:#8a93a8'>%d files</p></body></html>",
                 count ? "" : "<p>No videos or music found.</p>", count);
        char hd[200];
        const size_t total = strlen(HEAD_) + len + strlen(tail);
        int hl = snprintf(hd, sizeof(hd), "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                          "Content-Length: %zu\r\nConnection: close\r\n\r\n", total);
        send_all(fd, hd, (size_t)hl);
        send_all(fd, HEAD_, strlen(HEAD_));
        send_all(fd, list, len);
        send_all(fd, tail, strlen(tail));
        free(list);
        goto cleanup;
    }
    if (strcmp(path, "/phone.webmanifest") == 0) {
        reply(fd, "200 OK", "application/manifest+json",
              "{\"name\":\"PS Play\",\"short_name\":\"PS Play\",\"start_url\":\"/phone\",\"display\":\"standalone\","
              "\"background_color\":\"#0b0e14\",\"theme_color\":\"#0b0e14\","
              "\"icons\":[{\"src\":\"/phone-icon.png\",\"sizes\":\"512x512\",\"type\":\"image/png\"}]}");
        goto cleanup;
    }
    if (strcmp(path, "/phone-icon.png") == 0) {
        FILE *f = fopen("/app0/sce_sys/icon0.png", "rb");
        if (!f) { reply(fd, "404 Not Found", "text/plain", "no icon\n"); goto cleanup; }
        static char ibuf[512 * 1024];
        size_t n = fread(ibuf, 1, sizeof(ibuf), f);
        fclose(f);
        char hd[256];
        int hl = snprintf(hd, sizeof(hd), "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %zu\r\n"
                          "Cache-Control: max-age=86400\r\nConnection: close\r\n\r\n", n);
        send(fd, hd, (size_t)hl, MSG_NOSIGNAL);
        send(fd, ibuf, n, MSG_NOSIGNAL);
        goto cleanup;
    }
    if (strcmp(path, "/api/kbd") == 0 && is_post && body) {
        char t[1024] = {0};
        query_param(body, "t", t, sizeof(t));
        pthread_mutex_lock(&g_phone_mx);
        snprintf(g_phone_text, sizeof(g_phone_text), "%s", t);
        g_phone_text_new = t[0] != 0;
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "text/plain", "ok\n");
        goto cleanup;
    }
    if (strcmp(path, "/api/feeds") == 0) { /* v8.24: RSS feeds (series, podcasts) */
        const char *fp = PS_PLAY_CFG "/feeds.txt";
        if (is_post && body) {
            char op[8] = {0}, line[1200] = {0};
            query_param(body, "op", op, sizeof(op));
            query_param(body, "line", line, sizeof(line));
            for (char *c = line; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
            static char all[16384];
            all[0] = 0;
            FILE *f = fopen(fp, "rb");
            if (f) { size_t n2 = fread(all, 1, sizeof(all) - 1, f); all[n2] = 0; fclose(f); }
            char out[17000]; out[0] = 0;
            for (char *ln = strtok(all, "\n"); ln; ln = strtok(NULL, "\n"))
                if (strcmp(ln, line) != 0) { strncat(out, ln, sizeof(out) - strlen(out) - 2); strcat(out, "\n"); }
            if (strcmp(op, "add") == 0 && (strncmp(line, "series|", 7) == 0 || strncmp(line, "podcast|", 8) == 0))
            { strncat(out, line, sizeof(out) - strlen(out) - 2); strcat(out, "\n"); }
            mkdir(PS_PLAY_CFG, 0777);
            f = fopen(fp, "wb");
            if (f) { fputs(out, f); fclose(f); }
            reply(fd, "200 OK", "text/plain", "ok\n");
            goto cleanup;
        }
        static char txt[16384];
        txt[0] = 0;
        FILE *f = fopen(fp, "rb");
        if (f) { size_t n2 = fread(txt, 1, sizeof(txt) - 1, f); txt[n2] = 0; fclose(f); }
        reply(fd, "200 OK", "text/plain; charset=utf-8", txt);
        goto cleanup;
    }
    if (strcmp(path, "/api/clip") == 0) { /* v8.24 */
        char js[2600], e[2500];
        pthread_mutex_lock(&g_phone_mx);
        json_esc(g_clip, e, sizeof(e));
        pthread_mutex_unlock(&g_phone_mx);
        snprintf(js, sizeof(js), "{\"text\":\"%s\"}", e);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/now") == 0) {
        char js[2048], t1[520], t2[2100];
        pthread_mutex_lock(&g_phone_mx);
        json_esc(g_now_title, t1, sizeof(t1));
        json_esc(g_now_url, t2, sizeof(t2));
        snprintf(js, sizeof(js), "{\"playing\":%s,\"title\":\"%s\",\"url\":\"%s\",\"pos\":%d,\"dur\":%d}",
                 g_now_playing ? "true" : "false", t1, t2, g_now_pos, g_now_dur);
        pthread_mutex_unlock(&g_phone_mx);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/events") == 0) {
        char since_s[16] = {0};
        if (query) query_param(query, "since", since_s, sizeof(since_s));
        int since = since_s[0] ? atoi(since_s) : -1;
        char js[4096];
        size_t o = 0;
        pthread_mutex_lock(&g_phone_mx);
        o += (size_t)snprintf(js + o, sizeof(js) - o, "{\"seq\":%d,\"events\":[", g_ev_seq);
        if (since >= 0) {
            int from = since < g_ev_seq - PHONE_EV ? g_ev_seq - PHONE_EV : since;
            for (int i = from; i < g_ev_seq && o + 420 < sizeof(js); ++i) {
                char e[420];
                json_esc(g_ev[i % PHONE_EV], e, sizeof(e));
                o += (size_t)snprintf(js + o, sizeof(js) - o, "%s\"%s\"", i > from ? "," : "", e);
            }
        }
        pthread_mutex_unlock(&g_phone_mx);
        snprintf(js + o, sizeof(js) - o, "]}");
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    /* v8.03: login dei servizi dal telefono (QR nella pagina Streaming) */
    if (strcmp(path, "/svc") == 0) {
        static const char SVC_PAGE[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>PS Play - Services</title><style>"
            "body{background:#0b0e14;color:#e8eaf0;font-family:sans-serif;margin:0;padding:24px;}"
            "h1{font-size:22px;margin:0 0 6px;}p{color:#8a93a8;margin:0 0 18px;font-size:14px;}"
            "label{display:block;margin:14px 0 6px;font-size:14px;color:#b8c0d0;}"
            "input,select{width:100%;box-sizing:border-box;padding:14px;font-size:16px;border-radius:10px;"
            "border:1px solid #2a3040;background:#141926;color:#e8eaf0;}"
            "button{margin-top:22px;width:100%;padding:16px;font-size:17px;border:0;border-radius:12px;"
            "background:#2e86c1;color:#fff;font-weight:600;}#st{margin-top:16px;text-align:center;}"
            "</style></head><body><h1>PS Play &middot; Services</h1>"
            "<p>Sign in to a media server. The console picks it up right away.</p>"
            "<label>Service</label><select id='k'><option value='jellyfin'>Jellyfin</option>"
            "<option value='emby'>Emby</option><option value='xtream'>Xtream Codes</option>"
            "<option value='kodi'>Kodi</option></select>"
            "<label>Server address</label><input id='u' placeholder='http://192.168.1.10:8096' autocapitalize='off'>"
            "<label>Username</label><input id='n' autocapitalize='off'>"
            "<label>Password</label><input id='p' type='password'>"
            "<button onclick='go()'>Save on the console</button><div id='st'></div>"
            "<h1 style='margin-top:36px'>Feeds</h1><p>Series: a torrent RSS feed and the words to look for "
            "(for example: the show name 1080p) - new episodes start by themselves. Podcast: an RSS feed - the "
            "episodes appear in the radio on the Music page.</p>"
            "<select id='ft'><option value='series'>Series (torrent RSS)</option><option value='podcast'>Podcast</option></select>"
            "<input id='fu' placeholder='https://... RSS feed' autocapitalize='off'><input id='fk' placeholder='words to match (series)'>"
            "<button onclick='fadd()'>Add feed</button><div id='fl'></div>"
            "<h1 style='margin-top:36px'>Stream proxy</h1><p>Optional: IPTV and Stremio streams go through this "
            "HTTP proxy (for example http://192.168.1.20:8080). Leave empty and save to turn it off.</p>"
            "<input id='px' placeholder='http://host:port' autocapitalize='off'>"
            "<button onclick=\"put('proxy_url',document.getElementById('px').value.trim()).then(function(){"
            "document.getElementById('pst').textContent='Saved.'})\">Save proxy</button><div id='pst'></div>"
            "<h1 style='margin-top:36px'>Debrid services</h1>"
            "<p>Paste an API key: PS Play uses it to unlock host links (Real-Debrid first, then "
            "AllDebrid, then Premiumize). Leave empty and save to remove a key.</p>"
            "<label>Service</label><select id='dk'><option value='realdebrid'>Real-Debrid</option>"
            "<option value='alldebrid'>AllDebrid</option><option value='premiumize'>Premiumize</option></select>"
            "<label>API key</label><input id='dv' autocapitalize='off' autocomplete='off'>"
            "<button onclick='dgo()'>Save key</button><div id='dst'></div>"
            "<script>"
            "var h=location.hash.replace('#','');if(h)document.getElementById('k').value=h;"
            "function put(k,v){return fetch('/api/services',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'k='+encodeURIComponent(k)+'&v='+encodeURIComponent(v)});}"
            "function go(){var k=document.getElementById('k').value,u=document.getElementById('u').value.trim();"
            "var st=document.getElementById('st');if(!/^https?:\\/\\//.test(u)){st.textContent='Enter an http(s):// address';return;}"
            "put('url_'+k,u).then(function(){return put('user_'+k,document.getElementById('n').value);})"
            ".then(function(){return put('pass_'+k,document.getElementById('p').value);})"
            ".then(function(){st.textContent='Saved. You can close this page.';})"
            ".catch(function(){st.textContent='Error: console not reachable';});}"
            "function fl(){fetch('/api/feeds').then(function(r){return r.text()}).then(function(t){var h='';"
            "t.split('\\n').forEach(function(l){if(!l)return;h+='<p style=\\'word-break:break-all\\'>'+l.replace(/</g,'&lt;')+"
            "' <a href=\\'#\\' onclick=\\'fdel(this.dataset.l);return false\\' data-l=\\''+encodeURIComponent(l)+'\\'>remove</a></p>'});"
            "document.getElementById('fl').innerHTML=h||'<p>No feeds yet.</p>'})}"
            "function fpost(op,l){return fetch('/api/feeds',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},"
            "body:'op='+op+'&line='+encodeURIComponent(l)}).then(fl)}"
            "function fadd(){var t=document.getElementById('ft').value,u=document.getElementById('fu').value.trim(),"
            "k=document.getElementById('fk').value.trim();if(!u)return;fpost('add',t+'|'+u+'|'+(t=='series'?k:''))}"
            "function fdel(l){fpost('del',decodeURIComponent(l))}fl();"
            "function dgo(){var k=document.getElementById('dk').value,v=document.getElementById('dv').value.trim();"
            "var d=document.getElementById('dst');fetch('/api/debrid',{method:'POST',headers:{'Content-Type':"
            "'application/x-www-form-urlencoded'},body:'k='+k+'&v='+encodeURIComponent(v)})"
            ".then(function(r){d.textContent=r.ok?(v?'Key saved.':'Key removed.'):'Error';})"
            ".catch(function(){d.textContent='Error: console not reachable';});}"
            "if(location.hash=='#debrid')setTimeout(function(){document.getElementById('dk').scrollIntoView();},50);"
            "</script></body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", SVC_PAGE);
        goto cleanup;
    }
    if (strcmp(path, "/api/debrid") == 0) { /* v8.13 */
        static const char *const kD[] = {"realdebrid", "alldebrid", "premiumize"};
        if (is_post && body) {
            char k[32] = {0}, v[256] = {0};
            query_param(body, "k", k, sizeof(k));
            query_param(body, "v", v, sizeof(v));
            int ok = 0;
            for (int i = 0; i < 3; i++) if (strcmp(k, kD[i]) == 0) ok = 1;
            for (const char *p = v; ok && *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') ok = 0;
            if (!ok) { reply(fd, "400 Bad Request", "text/plain", "bad key\n"); goto cleanup; }
            char path_k[256];
            mkdir(PS_PLAY_CFG, 0777);
            snprintf(path_k, sizeof(path_k), PS_PLAY_CFG "/%s.key", k);
            if (!v[0]) unlink(path_k);
            else {
                FILE *f = fopen(path_k, "w");
                if (!f) { reply(fd, "500 Error", "text/plain", "write fail\n"); goto cleanup; }
                fprintf(f, "%s\n", v);
                fclose(f);
            }
            reply(fd, "200 OK", "text/plain", "ok\n");
            goto cleanup;
        }
        char js[160] = "{";
        for (int i = 0; i < 3; i++) {
            char path_k[256], part[48];
            snprintf(path_k, sizeof(path_k), PS_PLAY_CFG "/%s.key", kD[i]);
            snprintf(part, sizeof(part), "%s\"%s\":%s", i ? "," : "", kD[i], access(path_k, R_OK) == 0 ? "true" : "false");
            strncat(js, part, sizeof(js) - strlen(js) - 1);
        }
        strncat(js, "}", sizeof(js) - strlen(js) - 1);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/services") == 0) {
        const char *svp = PS_PLAY_ROOT "/services.cfg";
        if (is_post && body) {
            char k[64] = {0}, v[512] = {0};
            query_param(body, "k", k, sizeof(k));
            query_param(body, "v", v, sizeof(v));
            int ok = (strncmp(k, "url_", 4) == 0 || strncmp(k, "user_", 5) == 0 || strncmp(k, "pass_", 5) == 0 ||
                      strcmp(k, "proxy_url") == 0); /* v8.17: stream proxy */
            for (const char *p = k; ok && *p; p++)
                if (!isalnum((unsigned char)*p) && *p != '_') ok = 0;
            for (const char *p = v; ok && *p; p++)
                if (*p == '\n' || *p == '\r') ok = 0;
            if (!ok) { reply(fd, "400 Bad Request", "text/plain", "bad key\n"); goto cleanup; }
            mkdir(PS_PLAY_ROOT, 0777);
            if (svc_cfg_set(svp, k, v) != 0) { reply(fd, "500 Error", "text/plain", "write fail\n"); goto cleanup; }
            reply(fd, "200 OK", "text/plain", "ok\n");
            goto cleanup;
        }
        char js[512] = "{";
        static const char *const kS[] = {"jellyfin", "emby", "xtream", "kodi"};
        for (int i = 0; i < 4; i++) {
            char key[32], line[1024];
            snprintf(key, sizeof(key), "url_%s=", kS[i]);
            int set = 0;
            FILE *f = fopen(svp, "r");
            if (f) { while (fgets(line, sizeof(line), f)) if (strncmp(line, key, strlen(key)) == 0 && line[strlen(key)] > ' ') set = 1; fclose(f); }
            char part[64];
            snprintf(part, sizeof(part), "%s\"%s\":%s", i ? "," : "", kS[i], set ? "true" : "false");
            strncat(js, part, sizeof(js) - strlen(js) - 1);
        }
        strncat(js, "}", sizeof(js) - strlen(js) - 1);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/send") == 0) {
        static const char SEND_PAGE[] =
            "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>PSPlay Send</title><style>"
            "body{background:#0b0e14;color:#e8eaf0;font-family:sans-serif;margin:0;padding:24px;}"
            "h1{font-size:20px;margin:0 0 16px;}input{width:100%;box-sizing:border-box;padding:14px;"
            "font-size:16px;border-radius:10px;border:1px solid #2a3040;background:#141926;color:#e8eaf0;}"
            "button{width:100%;margin-top:16px;padding:16px;font-size:17px;font-weight:bold;border:0;"
            "border-radius:10px;background:#3b82f6;color:#fff;}#st{margin-top:16px;font-size:14px;color:#9aa3b2;}"
            "</style></head><body>"
            "<h1>PSPlay &mdash; send downloads to the console</h1>"
            "<input id='u' type='url' placeholder='Paste a direct link or magnet: here...' autocomplete='off'>"
            "<button onclick='go()'>DOWNLOAD ON CONSOLE</button>"
            "<div id='st'></div>"
            "<script>function go(){var u=document.getElementById('u').value.trim();"
            "if(!u){return;}document.getElementById('st').textContent='Invio...';"
            "fetch('/cmd?cmd=download_url&url='+encodeURIComponent(u))"
            ".then(function(r){return r.text();})"
            ".then(function(t){document.getElementById('st').textContent='Download started on the console!';"
            "document.getElementById('u').value='';})"
            ".catch(function(e){document.getElementById('st').textContent='Error: '+e;});}</script>"
            "</body></html>";
        reply(fd, "200 OK", "text/html; charset=utf-8", SEND_PAGE);
        goto cleanup;
    }


    /* Stato import addon (polling dal HTML) */
    if (strcmp(path, "/status/addon") == 0) {
        extern volatile int g_str_import_status;
        extern volatile int g_str_add_status;
        extern char g_str_import_msg[];
        extern char g_str_add_msg[];
        char resp[256];
        int busy = (g_str_import_status == 1) || (g_str_add_status == 1);
        int ok   = (g_str_import_status == 2) || (g_str_add_status == 2);
        const char *msg = g_str_import_msg[0] ? g_str_import_msg : g_str_add_msg;
        snprintf(resp, sizeof(resp),
                 "{\"busy\":%s,\"ok\":%s,\"msg\":\"%s\"}",
                 busy ? "true" : "false",
                 ok   ? "true" : "false",
                 msg[0] ? msg : "idle");
        reply(fd, "200 OK", "application/json", resp);
            goto cleanup;
    }

    if (strcmp(path, "/addon") == 0) {
        if (is_post && body && body[0]) {
            char url[2048];
            if (query_param(body, "url", url, sizeof(url)) && url[0]) {
                /* Append al file di testo unificato in /data/ps_play/db/ */
                mkdir(PS_PLAY_DB, 0777);
                {
                    FILE *fa = fopen(PS_PLAY_DB "/stremio_addons.txt", "a");
                    if (fa) { fprintf(fa, "%s\n", url); fclose(fa); }
                }
                queue_push(PP_WEBUI_CMD_STREMIO_ADDON, url);
                reply(fd, "200 OK", "text/plain", "Addon queued for import. Check the Addon List in the app in a few seconds.\n");
            } else {
                reply(fd, "400 Bad Request", "text/plain", "missing url\n");
            }
        } else {
            /* GET o body vuoto: non restituire la PAGE HTML
             * (il browser la mostrerebbe come status "ok" con il sorgente). */
            reply(fd, "400 Bad Request", "text/plain", "POST url= required\n");
        }
        goto cleanup;
    }

    if (strcmp(path, "/magnet") == 0) {
        if (is_post && body && body[0]) {
            char magnet[2048];
            /* v101.97: accetta sia url= che magnet= (le due UI usano nomi diversi) */
            if ((!query_param(body, "url", magnet, sizeof(magnet)) || !magnet[0]) &&
                (!query_param(body, "magnet", magnet, sizeof(magnet)) || !magnet[0])) {
                reply(fd, "400 Bad Request", "text/plain", "missing magnet\n");
                goto cleanup;
            }
            queue_push(PP_WEBUI_CMD_MAGNET, magnet);
            reply(fd, "200 OK", "text/plain", "ok\n");
        } else {
            char u[2048];
            if (query_param(query, "u", u, sizeof(u)) && u[0]) {
                queue_push(PP_WEBUI_CMD_MAGNET, u);
                reply(fd, "200 OK", "text/plain", "ok\n");
            } else {
                reply(fd, "400 Bad Request", "text/plain", "missing u\n");
            }
        }
        goto cleanup;
    }


    if (strcmp(path, "/m3u") == 0) {
        if (is_post && body && body[0]) {
            char url[2048];
            if (query_param(body, "url", url, sizeof(url)) && url[0]) {
                save_text_to_file(PS_PLAY_CFG "/iptv_m3u.txt", url);
                /* L'app scarica la playlist e ricarica i canali
                 * (handler PP_WEBUI_CMD_M3U_URL in loop_main.inc). */
                queue_push(PP_WEBUI_CMD_M3U_URL, url);
                reply(fd, "200 OK", "text/plain", "URL saved - console is downloading the playlist...\n");
            } else {
                reply(fd, "400 Bad Request", "text/plain", "missing url\n");
            }
        }
        goto cleanup;
    }

    if (strcmp(path, "/epg") == 0) {
        if (is_post && body && body[0]) {
            char url[2048];
            if (query_param(body, "url", url, sizeof(url)) && url[0]) {
                save_text_to_file(PS_PLAY_CFG "/epg.txt", url);
                queue_push(PP_WEBUI_CMD_EPG_URL, url);
                reply(fd, "200 OK", "text/plain", "ok\n");
            } else {
                reply(fd, "400 Bad Request", "text/plain", "missing url\n");
            }
        }
        goto cleanup;
    }

    if (strcmp(path, "/opensub") == 0) {
        if (is_post && body && body[0]) {
            char key[512];
            if (query_param(body, "key", key, sizeof(key)) && key[0]) {
                save_text_to_file(PS_PLAY_CFG "/opensub.txt", key);
                queue_push(PP_WEBUI_CMD_OPENSUB_KEY, key);
                reply(fd, "200 OK", "text/plain", "OpenSubtitles key saved!\n");
            } else {
                reply(fd, "400 Bad Request", "text/plain", "missing key\n");
            }
        }
        goto cleanup;
    }


    if (strcmp(path, "/addon_db") == 0) {
        if (is_post && body && body[0]) {
            /* Save in /data/ps_play/db/stremio_addons.txt:
             * è il file unificato letto da pp_str_import_worker/pp_str_usb_auto. */
            mkdir(PS_PLAY_DB, 0777);
            save_text_to_file(PS_PLAY_DB "/stremio_addons.txt", body);
            queue_push(PP_WEBUI_CMD_RELOAD_ADDONS, "");
            char cnt[64]; int n=0; for(const char*p=body;*p;p++) if(*p=='\n') n++;
            snprintf(cnt, sizeof(cnt), "%d url(s) saved - importing\n", n+1);
            reply(fd, "200 OK", "text/plain", cnt);
        } else {
            reply_file_text(fd, PS_PLAY_DB "/stremio_addons.txt", 256 * 1024);
        }
        goto cleanup;
    }


    /* GET /payloads — lista JSON degli .elf/.bin/.pkg con sort alfabetico */
    if (strcmp(path, "/payloads") == 0 && !is_post && !is_put) {
        const char *dirs[] = {
            PS_PLAY_PAY,
            "/mnt/usb0/ps_play/payloads",
            "/mnt/usb1/ps_play/payloads",
            "/data/payloads",
            NULL
        };
        /* Raccogli tutti i payload in un array temporaneo */
        struct { char name[300]; char path[600]; } pl[256];
        int pl_count = 0;
        for (int si = 0; dirs[si] && pl_count < 256; si++) {
            DIR *d = opendir(dirs[si]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL && pl_count < 256) {
                const char *nm = e->d_name;
                size_t nl = strlen(nm); int ok = 0;
                if (nl>4 && strcasecmp(nm+nl-4,".elf")==0) ok=1;
                if (nl>4 && strcasecmp(nm+nl-4,".bin")==0) ok=1;
                if (nl>4 && strcasecmp(nm+nl-4,".pkg")==0) ok=1;
                if (!ok) continue;
                snprintf(pl[pl_count].name, sizeof(pl[pl_count].name), "%s", nm);
                snprintf(pl[pl_count].path, sizeof(pl[pl_count].path), "%s/%s", dirs[si], nm);
                pl_count++;
            }
            closedir(d);
        }
        /* Sort alfabetico per nome */
        qsort(pl, pl_count, sizeof(pl[0]), pl_sort_cmp);
        /* Genera JSON */
        char json[32768]; int jlen = 0;
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "[");
        int first = 1;
        for (int i = 0; i < pl_count && jlen < (int)sizeof(json)-300; i++) {
            char esc[300]; int ei=0;
            size_t nl = strlen(pl[i].name);
            for (size_t k=0; k<nl && ei<(int)sizeof(esc)-2; k++) {
                if (pl[i].name[k]=='"' || pl[i].name[k]=='\\') esc[ei++]='\\';
                esc[ei++] = pl[i].name[k];
            }
            esc[ei] = 0;
            struct stat pst;   /* b42: the panel showed "0 B" - the size was never sent */
            const long long psz = stat(pl[i].path, &pst) == 0 ? (long long)pst.st_size : 0;
            jlen += snprintf(json+jlen, sizeof(json)-jlen,
                "%s{\"name\":\"%s\",\"path\":\"%s\",\"size\":%lld}",
                first ? "" : ",", esc, pl[i].path, psz);
            first = 0;
        }
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "]");
        reply(fd, "200 OK", "application/json", json);
        goto cleanup;
    }
    if (strcmp(path, "/autoloader") == 0) {
        if (is_post && body && body[0]) {
            mkdir(PS_PLAY_PAY, 0777);
            save_text_to_file(PS_PLAY_PAY "/config.txt", body);
            reply(fd, "200 OK", "text/plain", "saved\n");
        } else {
            reply_file_text(fd, PS_PLAY_PAY "/config.txt", 256 * 1024);
        }
        goto cleanup;
    }

    /* Proxy catalogo store: fetch lato server (TLS gestito dall'app,
     * niente CORS, funziona anche se il browser non ha rete diretta) */
    if (strcmp(path, "/store") == 0) {
        const char *tmp = PS_PLAY_DATA "/.store_catalog.json";
        int rc = pp_http_download_file(
            "https://nexgen999.github.io/PS5-Super-PLDMGR-Auto-Updater/json/payloads.json",
            tmp, NULL, 0);
        if (rc == 0)
            reply_file_text(fd, tmp, 1024 * 1024);
        else
            reply(fd, "502 Bad Gateway", "text/plain", "catalog fetch failed\n");
        goto cleanup;
    }

    if (strcmp(path, "/qr.js") == 0) {
        char hdr[160];
        int hl = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: application/javascript\r\n"
            "Content-Length: %zu\r\nCache-Control: max-age=86400\r\n\r\n",
            sizeof(g_qr_lib_js));
        send_all(fd, hdr, (size_t)hl);
        send_all(fd, (const char *)g_qr_lib_js, sizeof(g_qr_lib_js));
        goto cleanup;
    }
    if (strcmp(path, "/style.css") == 0) {
        reply(fd, "200 OK", "text/css", WEBUI_CSS);
        goto cleanup;
    }
    if (strcmp(path, "/app.js") == 0) {
        reply(fd, "200 OK", "application/javascript", WEBUI_JS);
        goto cleanup;
    }

    /* Logo PSPlay (PNG trasparente embedded, v101.107) */
    if (strcmp(path, "/logo") == 0) {
        char hdr[256];
        int hl = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n"
            "Content-Length: %zu\r\nCache-Control: max-age=86400\r\n\r\n",
            sizeof(g_logo_png));
        send_all(fd, hdr, (size_t)hl);
        send_all(fd, (const char *)g_logo_png, sizeof(g_logo_png));
        goto cleanup;
    }

    /* File operations: POST /api/fs/op  op=rename|mkdir|delete|copy|cut|paste */
    if (strcmp(path, "/api/fs/op") == 0 && is_post && body) {
        char op[16]={0}, src[600]={0}, dst[600]={0}, mode[16]={0};
        query_param(body, "op", op, sizeof(op));
        query_param(body, "src", src, sizeof(src));
        query_param(body, "dst", dst, sizeof(dst));
        query_param(body, "mode", mode, sizeof(mode)); /* v8.97: "" ask (409), "replace", "keep" (paste: a numbered name) */
        if (wui_has_dotdot(src) || wui_has_dotdot(dst)) {
            reply(fd, "403 Forbidden", "text/plain", "no ..\n");
            goto cleanup;
        }
        static char s_clip[600]; static int s_clip_cut = 0;
        int rc = -1;
        if (!strcmp(op, "mkdir") && src[0]) rc = mkdir(src, 0777);
        else if (!strcmp(op, "delete") && src[0]) rc = pp_rm_rf(src);
        else if (!strcmp(op, "extract") && src[0]) { /* v10.02: extract an archive on the console, next to it (worker thread) */
            extern int pp_web_extract_async(const char *arch);
            rc = pp_web_extract_async(src);
        }
        else if (!strcmp(op, "install") && src[0]) { /* v10.02: install a .pkg (or copy a font to the fonts folder) */
            extern int pkg_install_start(const char *pkg_path);
            const char *e = strrchr(src, '.');
            if (e && (!strcasecmp(e, ".ttf") || !strcasecmp(e, ".otf"))) {
                char fd2[640]; const char *bn = strrchr(src, '/'); bn = bn ? bn + 1 : src;
                mkdir("/data/ps_play/fonts", 0777);
                snprintf(fd2, sizeof fd2, "/data/ps_play/fonts/%s", bn);
                rc = web_copy_file(src, fd2);
            } else rc = pkg_install_start(src) == 0 ? 0 : -1;
        }
        else if (!strcmp(op, "rename") && src[0] && dst[0]) {
            if (strcasecmp(src, dst) != 0 && access(dst, F_OK) == 0) { /* v8.97: never overwrite silently */
                if (strcmp(mode, "replace") != 0) { reply(fd, "409 Conflict", "text/plain", "exists\n"); goto cleanup; }
                pp_rm_rf(dst);
            }
            rc = rename(src, dst);
        }
        else if (!strcmp(op, "copy") && src[0]) { strncpy(s_clip, src, sizeof(s_clip)-1); s_clip_cut = 0; rc = 0; }
        else if (!strcmp(op, "cut") && src[0]) { strncpy(s_clip, src, sizeof(s_clip)-1); s_clip_cut = 1; rc = 0; }
        else if (!strcmp(op, "paste") && dst[0] && s_clip[0]) {
            const char *bn = strrchr(s_clip, '/');
            bn = bn ? bn + 1 : s_clip;
            char full[1200];
            snprintf(full, sizeof(full), "%s/%s", dst, bn);
            if (access(full, F_OK) == 0 && strcmp(full, s_clip) != 0) { /* v8.97: never overwrite silently */
                if (!strcmp(mode, "keep")) wui_unique(dst, bn, full, sizeof(full));
                else if (!strcmp(mode, "replace")) pp_rm_rf(full);
                else { reply(fd, "409 Conflict", "text/plain", "exists\n"); goto cleanup; }
            }
            rc = s_clip_cut ? rename(s_clip, full) : pp_cp_recursive(s_clip, full);
            if (rc == 0) s_clip[0] = 0;
        }
        reply(fd, rc == 0 ? "200 OK" : "500 Error", "text/plain",
              rc == 0 ? "ok\n" : "failed\n");
        goto cleanup;
    }

    /* PKG files on console storage */
    if (strcmp(path, "/api/pkg/files") == 0) {
        static const char *scan_dirs[] = {
            "/mnt/usb0/pkg", "/mnt/usb0", "/mnt/usb1/pkg",
            "/data/ps_play/downloads", NULL
        };
        char *json = (char *)malloc(131072);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 131072, "{\"items\":[");
        for (int di = 0; scan_dirs[di] && jlen < 120000; di++) {
            DIR *d = opendir(scan_dirs[di]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL && jlen < 120000) {
                const char *dot = strrchr(e->d_name, '.');
                if (!dot || strcasecmp(dot, ".pkg")) continue;
                char full[700];
                snprintf(full, sizeof(full), "%s/%s", scan_dirs[di], e->d_name);
                struct stat st; long sz = -1;
                if (stat(full, &st) == 0) sz = (long)st.st_size;
                jlen += snprintf(json+jlen, 131072-jlen,
                    "%s{\"name\":\"%s\",\"path\":\"%s\",\"size\":%ld}",
                    jlen > 10 ? "," : "", e->d_name, full, sz);
            }
            closedir(d);
        }
        snprintf(json+jlen, 131072-jlen, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    /* ROM catalog (starter set - real archive.org no-intro collection URLs) */
    /* ROM catalog: configurable source (no bundled fake data).
     * Set URL: POST /api/roms/catalog  body: url=<json catalog url>
     * Reads /data/ps_play/config/rom_catalog.txt; fetches and proxies real JSON. */
    if (strncmp(path, "/api/roms/catalog", 17) == 0) {
        if (is_post && body) {
            char u[1024] = {0};
            if (!query_param(body, "url", u, sizeof(u))) {
                reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup;
            }
            if (u[0] && strncasecmp(u, "http", 4)) {
                reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup;
            }
            save_text_to_file(PS_PLAY_CFG "/rom_catalog.txt", u);
            reply(fd, "200 OK", "text/plain", u[0] ? "catalog url saved\n" : "catalog cleared\n");
            goto cleanup;
        }
        char curl_buf[1024] = {0};
        FILE *cf = fopen(PS_PLAY_CFG "/rom_catalog.txt", "r");
        if (cf) { fgets(curl_buf, sizeof(curl_buf), cf); fclose(cf); }
        char *nl = strpbrk(curl_buf, "\r\n"); if (nl) *nl = 0;
        if (!curl_buf[0]) {
            reply(fd, "200 OK", "application/json",
                "{\"items\":[],\"hint\":\"No ROM catalog configured. POST url=<catalog json> to /api/roms/catalog\"}");
            goto cleanup;
        }
        const char *tmp = PS_PLAY_DATA "/.rom_catalog.json";
        if (pp_http_download_file(curl_buf, tmp, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "application/json",
                "{\"items\":[],\"error\":\"catalog fetch failed\"}");
            goto cleanup;
        }
        reply_file_text(fd, tmp, 1024 * 1024);
        goto cleanup;
    }
    if (strcmp(path, "/api/roms/download") == 0 && is_post && body) {
        char url[1024] = {0}, sys[32] = {0};
        if (!query_param(body, "url", url, sizeof(url)) || !url[0]) {
            reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup;
        }
        query_param(body, "system", sys, sizeof(sys));
        if (!sys[0]) snprintf(sys, sizeof(sys), "misc");
        if (strstr(sys, "..") || strchr(sys, '/')) {
            reply(fd, "403 Forbidden", "text/plain", "bad system\n"); goto cleanup;
        }
        (void)sys;
        char dest[640];
        snprintf(dest, sizeof(dest), "/data/ps_play/roms");
        mkdir("/data/ps_play/roms", 0777);
        extern int pp_dl_add(const char *url, const char *dest_dir, const char *label);
        int id = pp_dl_add(url, dest, NULL);
        char resp[96];
        snprintf(resp, sizeof(resp), "{\"ok\":%s,\"id\":%d}\n", id >= 0 ? "true" : "false", id);
        reply(fd, id >= 0 ? "200 OK" : "500 Error", "application/json", resp);
        goto cleanup;
    }

    /* Installed Stremio addons (one URL per line in db file)
     * v101.97: SOLO GET qui — prima questo handler catturava anche i POST
     * (op=add/del), rendendo irraggiungibile il handler POST piu' sotto:
     * aggiungere/rimuovere addon dalla WebUI era impossibile. */
    if (strcmp(path, "/api/addons") == 0 && !is_post) {
        FILE *f = fopen(PS_PLAY_DB "/stremio_addons.txt", "r");
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 65536, "{\"items\":[");
        if (f) {
            char line[1024];
            while (fgets(line, sizeof(line), f) && jlen < 60000) {
                char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
                char *p = line; while (*p==' '||*p=='\t') p++;
                if (!*p || *p=='#') continue;
                char url[900]={0}; strncpy(url, p, sizeof(url)-1);
                char *q = strchr(url, '?'); if (q) *q = 0;
                char *sl = strstr(url, "://");
                char host[256]={0};
                if (sl) { sl += 3; char *e = strchr(sl, '/'); int hl = e ? (int)(e-sl) : (int)strlen(sl); if (hl>250) hl=250; memcpy(host, sl, hl); }
                jlen += snprintf(json+jlen, 65536-jlen, "%s{\"name\":\"%s\",\"url\":\"%s\"}",
                                 jlen>10?",":"", host[0]?host:url, url);
            }
            fclose(f);
        }
        snprintf(json+jlen, 65536-jlen, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    /* Addon catalog proxy: fetch manifest server-side (CORS-free) */
    if (strcmp(path, "/api/addon/catalog") == 0) {
        char aid[900] = {0};
        if (!query || !query_param(query, "id", aid, sizeof(aid)) || !aid[0] || strstr(aid, "..")) {
            reply(fd, "400 Bad Request", "text/plain", "missing id\n"); goto cleanup;
        }
        const char *tmp = PS_PLAY_DATA "/.addon_manifest.json";
        char murl[1024]; snprintf(murl, sizeof(murl), "%s/manifest.json", aid);
        if (pp_http_download_file(murl, tmp, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "text/plain", "manifest fetch failed\n"); goto cleanup;
        }
        reply_file_text(fd, tmp, 256 * 1024);
        goto cleanup;
    }

    /* Addon catalog items: fetch first catalog page (movie+series) */
    if (strncmp(path, "/api/addon/items", 16) == 0) {
        char aid[900]={0}, type[32]="movie", skip[16]="0";
        if (query) {
            query_param(query, "id", aid, sizeof(aid));
            query_param(query, "type", type, sizeof(type));
            query_param(query, "skip", skip, sizeof(skip));
        }
        if (!aid[0] || strstr(aid, "..")) {
            reply(fd, "400 Bad Request", "text/plain", "missing id\n"); goto cleanup;
        }
        /* extract first catalog id from manifest, then fetch its page */
        extern int pp_http_download_file(const char *, const char *, char *, int);
        const char *tmpm = PS_PLAY_DATA "/.addon_manifest.json";
        const char *tmpc = PS_PLAY_DATA "/.addon_cat.json";
        char murl[1024]; snprintf(murl, sizeof(murl), "%s/manifest.json", aid);
        if (pp_http_download_file(murl, tmpm, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "text/plain", "manifest fetch failed\n"); goto cleanup;
        }
        FILE *mf = fopen(tmpm, "r");
        char cat_id[256] = {0};
        if (mf) {
            char mbuf[65536]; size_t mrd = fread(mbuf, 1, sizeof(mbuf)-1, mf); fclose(mf); mbuf[mrd]=0;
            /* naive: find first "id":"..." after "catalogs" */
            char *cpos = strstr(mbuf, "\"catalogs\"");
            if (cpos) {
                char *ipos = strstr(cpos, "\"id\":\"");
                if (ipos) {
                    ipos += 7;
                    char *e = strchr(ipos, '"');
                    int cl = e ? (int)(e - ipos) : 0;
                    if (cl > 0 && cl < 250) { memcpy(cat_id, ipos, cl); cat_id[cl]=0; }
                }
            }
        }
        if (!cat_id[0]) snprintf(cat_id, sizeof(cat_id), "%s", type);
        char curl[1400];
        snprintf(curl, sizeof(curl), "%s/catalog/%s/%s.json?skip=%s", aid, type, cat_id, skip);
        if (pp_http_download_file(curl, tmpc, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "text/plain", "catalog fetch failed\n"); goto cleanup;
        }
        reply_file_text(fd, tmpc, 1024 * 1024);
        goto cleanup;
    }
    /* Stream resolve: proxy addon stream endpoint */
    if (strncmp(path, "/api/stream", 11) == 0) {
        char aid[900]={0}, stype[32]="movie", sid[256]={0};
        if (query) {
            query_param(query, "id", aid, sizeof(aid));
            query_param(query, "type", stype, sizeof(stype));
            query_param(query, "sid", sid, sizeof(sid));
        }
        if (!aid[0] || !sid[0] || strstr(aid, "..")) {
            reply(fd, "400 Bad Request", "text/plain", "missing params\n"); goto cleanup;
        }
        const char *tmps = PS_PLAY_DATA "/.addon_stream.json";
        char surl[1600];
        snprintf(surl, sizeof(surl), "%s/stream/%s/%s.json", aid, stype, sid);
        if (pp_http_download_file(surl, tmps, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "text/plain", "stream fetch failed\n"); goto cleanup;
        }
        reply_file_text(fd, tmps, 512 * 1024);
        goto cleanup;
    }

    /* Torrent search via app engine (pp_torrent_search) */
    if (strncmp(path, "/api/torrent/search", 19) == 0) {
        char q[256] = {0};
        if (query) query_param(query, "q", q, sizeof(q));
        if (!q[0]) { reply(fd, "400 Bad Request", "text/plain", "missing q\n"); goto cleanup; }
        static pp_ts_result results[PP_TS_MAX_RESULTS];
        int n = pp_torrent_search(q, results, 20);
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 65536, "{\"items\":[");
        for (int i = 0; i < n && jlen < 60000; i++) {
            char name[300], magnet[600];
            json_escape(results[i].name, name, sizeof(name));
            json_escape(results[i].magnet, magnet, sizeof(magnet));
            jlen += snprintf(json+jlen, 65536-jlen,
                "%s{\"name\":\"%s\",\"magnet\":\"%s\",\"size\":\"%s\",\"seeds\":%d}",
                i ? "," : "", name, magnet, results[i].size, results[i].seeds);
        }
        snprintf(json+jlen, 65536-jlen, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* Universal URL download -> console queue (webview capture target) */
    /* ---- Resolver catalogo (v100.39): hosting -> link diretto ---- */
    #include "pp_resolver.h"
    if (strncmp(path, "/api/sysbrowser_url", 19) == 0) {
        FILE *sf=fopen("/data/ps_play/.sysbrowser_url","rb"); char su[2048]={0};
        if(sf){ size_t n=fread(su,1,sizeof(su)-1,sf); fclose(sf); su[n]=0; remove("/data/ps_play/.sysbrowser_url"); }
        reply(fd,"200 OK","text/plain", su); return;
    }
    if (strncmp(path, "/api/capture/start", 18) == 0) {
        /* v101.135: anche la cattura da WebUI passa dal cfproxy (scansione
         * HTML post-challenge + chiusura auto browser + snapshot header). */
        char u[2048]={0}; extern int pp_cfproxy_start(const char*);
        if (!query) query=""; if (query_param(query,"url",u,sizeof(u)) || (is_post && body && query_param(body,"url",u,sizeof(u)))) {
            if (pp_cfproxy_start(u)==0) {
                extern int pp_write_sysbrowser_url(const char*);
                extern int pp_sysbrowser_open(const char*);
                extern const char *pp_cfproxy_open_url(void);
                const char *ou = pp_cfproxy_open_url();
                pp_write_sysbrowser_url(ou ? ou : u); pp_sysbrowser_open(ou ? ou : u);
                reply(fd,"200 OK","application/json","{\"status\":\"ok\",\"msg\":\"System browser opened. Pass the check and start the download.\"}");
            } else reply(fd,"200 OK","application/json","{\"status\":\"err\",\"msg\":\"capture non avviata\"}");
        } else reply(fd,"200 OK","application/json","{\"status\":\"err\",\"msg\":\"no url\"}");
        return;
    }
    if (strncmp(path, "/api/capture/poll", 17) == 0) {
        extern const char *pp_capture_poll(void); const char *cu=pp_capture_poll();
        extern const char *pp_cfproxy_captured_url(void);   /* v101.135 */
        extern int pp_cfproxy_running(void);
        if ((!cu || !cu[0]) && pp_cfproxy_running()) cu = pp_cfproxy_captured_url();
        if (cu && cu[0]) { char j[2100]; snprintf(j,sizeof(j),"{\"status\":\"ok\",\"url\":\"%s\"}",cu); reply(fd,"200 OK","application/json",j); }
        else reply(fd,"200 OK","application/json","{\"status\":\"wait\"}");
        return;
    }
    if (strncmp(path, "/api/capture/stop", 17) == 0) {
        extern void pp_capture_stop(void); pp_capture_stop();
        extern void pp_cfproxy_stop(void); pp_cfproxy_stop();   /* v101.135 */
        reply(fd,"200 OK","application/json","{\"status\":\"ok\"}"); return;
    }
    /* v101.130: /api/resolve UNIVERSALE — accetta GET ?u= / ?url=, POST form
     * url= e POST JSON {"links":[...]}. Prima accettava SOLO POST form: la
     * pagina Resolver del telefono (e la UI v3) chiamano GET ?u= e prendevano
     * sempre 400 ("missing url") — il resolver shop non funzionava MAI.
     * Piu' mirror provati in sequenza: il primo risolvibile vince; se uno
     * richiede il browser parte cfproxy + apertura WebKit sulla TV e il
     * client fa polling su /api/proxy/status. */
    if (strncmp(path, "/api/resolve", 12) == 0) {
        char links[8][2048]; int nl = 0;
        memset(links, 0, sizeof links);
        if (query && (query_param(query, "u", links[0], sizeof links[0]) ||
                      query_param(query, "url", links[0], sizeof links[0])))
            nl = 1;
        if (nl == 0 && is_post && body) {
            if (query_param(body, "url", links[0], sizeof links[0])) nl = 1;
            else if (strstr(body, "\"links\"") || strstr(body, "\"url\"")) {
                /* JSON minimale: estrae gli URL http* nell'ordine dato */
                const char *qp = body;
                while (nl < 8 && (qp = strstr(qp, "http")) != NULL) {
                    const char *e = qp;
                    while (*e && *e != '"' && *e != '\'' && (unsigned char)*e > 0x20) e++;
                    size_t L = (size_t)(e - qp);
                    if (L > 10 && L < sizeof links[0]) {
                        memcpy(links[nl], qp, L); links[nl][L] = 0; nl++;
                    }
                    qp = e;
                }
            }
        }
        if (nl == 0) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
        char direct[2048] = {0}, err[256] = {0};
        int browser_idx = -1, ok_done = 0;
        pp_res_t rsb = PP_RES_ERROR;
        for (int i = 0; i < nl; i++) {
            pp_res_t rs = pp_resolve(links[i], direct, sizeof(direct), err, sizeof(err));
            if (rs == PP_RES_OK) {
                char j[2300];
                snprintf(j, sizeof j, "{\"status\":\"ok\",\"direct\":\"%s\",\"mirror\":%d}", direct, i);
                reply(fd, "200 OK", "application/json", j);
                ok_done = 1; break;
            }
            if ((rs == PP_RES_CAPTCHA || rs == PP_RES_NEEDSBROWSER) && browser_idx < 0) {
                browser_idx = i; rsb = rs;
            }
        }
        if (!ok_done) {
            if (browser_idx >= 0) {
                const char *u = links[browser_idx];
                const char *ou = "";
                if (!pp_cfproxy_running()) pp_cfproxy_start(u);
                { const char *t = pp_cfproxy_open_url(); if (t) ou = t; }
                if (ou[0]) {
                    extern int pp_sysbrowser_open(const char*);
                    pp_sysbrowser_open(ou);   /* v101.123: stile Pegasus */
                }
                char j[2600];
                snprintf(j, sizeof j, "{\"status\":\"%s\",\"url\":\"%s\",\"proxy\":\"%s\"}",
                         rsb == PP_RES_CAPTCHA ? "captcha" : "needs_browser", u, ou);
                reply(fd, "200 OK", "application/json", j);
            } else {
                char j[360];
                snprintf(j, sizeof j, "{\"status\":\"dead\",\"error\":\"%s\"}", err);
                reply(fd, "200 OK", "application/json", j);
            }
        }
        goto cleanup;
    }
    /* v101.130: alias /api/proxy/start|status sul :2124 (stesso contratto
     * della UI v3) — la pagina Resolver del telefono arma la cattura e
     * apre il browser TV, poi fa polling qui. */
    if (strncmp(path, "/api/proxy/status", 17) == 0) {
        int running = pp_cfproxy_running();
        const char *cap = running ? pp_cfproxy_captured_url() : NULL;
        const char *ou = running ? pp_cfproxy_open_url() : NULL;
        const char *ttl = pp_cfproxy_title();
        int st = !running ? 0 : (cap && cap[0]) ? 2 : 1;
        char js[3600];
        snprintf(js, sizeof js,
            "{\"state\":%d,\"armed\":%s,\"url\":\"%s\",\"captured\":\"%s\",\"title\":\"%s\"}",
            st, running ? "true" : "false",
            (ou && ou[0]) ? ou : "", (cap && cap[0]) ? cap : "", (ttl && ttl[0]) ? ttl : "");
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strncmp(path, "/api/proxy/start", 16) == 0) {
        char u[1600] = {0};
        if (query) { if (!query_param(query, "u", u, sizeof u)) query_param(query, "url", u, sizeof u); }
        if (!u[0] && is_post && body) query_param(body, "url", u, sizeof u);
        if (!u[0]) { reply(fd, "400 Bad Request", "application/json", "{}"); goto cleanup; }
        char ttl[200] = "RESOLVE";
        if (query) query_param(query, "t", ttl, sizeof ttl);
        if (!pp_cfproxy_running()) pp_cfproxy_start(u);
        pp_cfproxy_set_title(ttl);
        if (query && strstr(query, "b=1")) {
            const char *ou = pp_cfproxy_open_url();
            if (ou && ou[0]) {
                extern int pp_sysbrowser_open(const char*);
                pp_sysbrowser_open(ou);
            }
        }
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }
    if (strncmp(path, "/api/queue", 10) == 0) {
        char u[2048] = {0};
        if (!is_post || !body || !query_param(body, "url", u, sizeof(u))) {
            reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup;
        }
        const char *okext[] = {".exfat",".pkg",".rar",".zip",".7z",".iso",".cue",".bin",
                               ".img",".pbp",".chd",".gb",".gbc",".md",".gen",".sms",".gg",
                               ".a78",".nes",".fds",".mp4",".mkv",NULL};
        char *dot = strrchr(u, '.');
        int ok = (strncasecmp(u, "http", 4) == 0) && (dot != NULL);
        if (ok) { ok = 0; for (int i = 0; okext[i]; i++) if (strcasecmp(dot, okext[i]) == 0) { ok = 1; break; } }
        char j[2300];
        if (!ok) { snprintf(j, sizeof(j), "{\"ok\":false,\"error\":\"URL non valida\"}"); }
        else     { snprintf(j, sizeof(j), "{\"ok\":true,\"direct\":\"%s\"}", u); }
        reply(fd, "200 OK", "application/json", j);
        goto cleanup;
    }
    if (strncmp(path, "/api/dl", 7) == 0) {
        char u[2048] = {0}, dest[256] = "/data/ps_play/downloads";
        if (query) {
            query_param(query, "u", u, sizeof(u));
            query_param(query, "dest", dest, sizeof(dest));
        }
        if (!u[0] || strstr(u, "..") || strncasecmp(u, "http", 4)) {
            reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup;
        }
        mkdir("/data/ps_play", 0777);
        mkdir(dest, 0777);
        /* v101.110: resolve_page=1 — le pagine di hosting (akirabox ecc.)
         * vanno risolte nel link diretto, non salvate come HTML .bin */
        extern int pp_dl_add_ex(const char *, const char *, const char *,
                                const char *, const char *, int);
        int id = pp_dl_add_ex(u, dest, NULL, NULL, "WEBUI", 1);
        char resp[160];
        snprintf(resp, sizeof(resp),
                 "{\"ok\":%s,\"id\":%d}\n", id >= 0 ? "true" : "false", id);
        reply(fd, id >= 0 ? "200 OK" : "500 Error", "application/json", resp);
        goto cleanup;
    }
    /* Page proxy: fetch page server-side, rewrite links for download capture */
    if (strncmp(path, "/wv/proxy", 9) == 0) {
        char u[2048] = {0};
        if (query) query_param(query, "u", u, sizeof(u));
        if (!u[0] || strstr(u, "..") || strncasecmp(u, "http", 4)) {
            reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup;
        }
        const char *tmp = PS_PLAY_DATA "/.wv_page.html";
        if (pp_http_download_file(u, tmp, NULL, 0) != 0) {
            reply(fd, "502 Bad Gateway", "text/plain", "page fetch failed\n"); goto cleanup;
        }
        FILE *pf = fopen(tmp, "rb");
        if (!pf) { reply(fd, "500 Error", "text/plain", "read failed\n"); goto cleanup; }
        fseek(pf, 0, SEEK_END); long psz = ftell(pf); fseek(pf, 0, SEEK_SET);
        if (psz > 900 * 1024) psz = 900 * 1024;
        char *pin = (char *)malloc((size_t)psz + 1);
        size_t prd = fread(pin, 1, (size_t)psz, pf);
        fclose(pf);
        pin[prd] = 0;
        size_t cap = prd * 4 + 65536;
        char *pout = (char *)malloc(cap);
        if (!pout) { free(pin); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        wv_rewrite(u, pin, prd, pout, cap);
        reply(fd, "200 OK", "text/html; charset=utf-8", pout);
        free(pin); free(pout);
        goto cleanup;
    }

    /* ===== v100.17: REAL data endpoints ===== */
    if (strcmp(path, "/api/pkg/installed") == 0) {
        static const char *am_paths[] = { "/user/appmeta", "/mnt/ext0/user/appmeta", NULL };
        char *json = (char *)malloc(131072);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 131072, "{\"items\":[");
        for (int pi = 0; am_paths[pi] && jlen < 120000; pi++) {
            DIR *d = opendir(am_paths[pi]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL && jlen < 120000) {
                if (e->d_name[0] == '.') continue;
                if (strncmp(e->d_name, "PPSA", 4) != 0 && strncmp(e->d_name, "CUSA", 4) != 0 && strncmp(e->d_name, "EP", 2) != 0) continue;
                char sfo[600], title[160] = {0}, ver[48] = {0};
                snprintf(sfo, sizeof(sfo), "%s/%s/sce_sys/param.sfo", am_paths[pi], e->d_name);
                if (wui_parse_sfo(sfo, title, sizeof(title), ver, sizeof(ver)) != 0) continue;
                char jt[340], jv[120];
                json_escape(title, jt, sizeof(jt)); json_escape(ver, jv, sizeof(jv));
                jlen += snprintf(json+jlen, 131072-jlen, "%s{\"id\":\"%s\",\"title\":\"%s\",\"ver\":\"%s\",\"path\":\"%s/%s\"}",
                    jlen > 10 ? "," : "", e->d_name, jt, jv, am_paths[pi], e->d_name);
            }
            closedir(d);
        }
        snprintf(json+jlen, 131072-jlen, "]}");
        reply(fd, "200 OK", "application/json", json); free(json); goto cleanup;
    }
    if (strcmp(path, "/api/emu/local") == 0) {
        char *json = (char *)malloc(32768);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 32768, "{\"items\":[");
        /* v100.39: cartella unificata — unica scansione flat */
        {
            DIR *d = opendir("/data/ps_play/roms");
            if (d) {
                int n = 0; struct dirent *e;
                while ((e = readdir(d)) != NULL) if (e->d_name[0] != '.') n++;
                closedir(d);
                if (n > 0) jlen += snprintf(json+jlen, 32768-jlen, "{\"sys\":\"all\",\"roms\":%d}", n);
            }
        }
        snprintf(json+jlen, 32768-jlen, "]}");
        reply(fd, "200 OK", "application/json", json); free(json); goto cleanup;
    }
    /* v101.97: lista MULTI-SLOT (motore: 3 slot) + controlli pausa/stop.
     * Prima mostrava un solo item aggregato. */
    if (strcmp(path, "/api/torrent/list") == 0) {
        static char tj[4096]; size_t tl = 0; int first = 1;
        tl += snprintf(tj+tl, sizeof(tj)-tl, "{\"items\":[");
        for (int s = 0; s < 3; s++) {
            pp_bt_dl_status st; memset(&st, 0, sizeof(st));
            if (pp_bt_dl_slot_status(s, &st) != 0 || !st.name[0]) continue;
            char jn[560]; json_escape(st.name, jn, sizeof(jn));
            tl += snprintf(tj+tl, sizeof(tj)-tl,
                "%s{\"slot\":%d,\"name\":\"%s\",\"status\":%d,\"progress\":%d,"
                "\"peers\":%d,\"speed_kbps\":%.0f,\"paused\":%d}",
                first?"":",", s, jn, st.status, st.progress,
                st.peers_connected, (double)st.down_speed_kbps, st.paused);
            first = 0;
        }
        if (first) {  /* nessuno slot attivo: stato aggregato (retrocompatibile) */
            pp_bt_dl_status st; memset(&st, 0, sizeof(st));
            pp_bt_dl_poll(&st);
            char jn[560]; json_escape(st.name, jn, sizeof(jn));
            tl += snprintf(tj+tl, sizeof(tj)-tl,
                "{\"slot\":-1,\"name\":\"%s\",\"status\":%d,\"progress\":%d,"
                "\"peers\":%d,\"speed_kbps\":%.0f,\"paused\":%d}",
                jn[0]?jn:"-", st.status, st.progress, st.peers_connected,
                (double)st.down_speed_kbps, st.paused);
        }
        snprintf(tj+tl, sizeof(tj)-tl, "]}");
        reply(fd, "200 OK", "application/json", tj); goto cleanup;
    }
    /* v101.98: /api/cfproxy/start|status|stop — proxy bypass Cloudflare
     * via browser di sistema PS5 (WebKit). */
    if (strncmp(path, "/api/cfproxy/", 13) == 0) {
        const char *op = path + 13;
        if (strcmp(op, "start") == 0) {
            char u[1600] = {0};
            if (query) query_param(query, "url", u, sizeof(u));
            if (!u[0] && is_post && body) query_param(body, "url", u, sizeof(u));
            if (!u[0]) { reply(fd,"400 Bad Request","text/plain","missing url\n"); goto cleanup; }
            int rc = pp_cfproxy_start(u);
            if (rc != 0) {
                char eb[128]; snprintf(eb, sizeof eb, "{\"ok\":false,\"err\":%d}", rc);
                reply(fd, "500 Internal Server Error", "application/json", eb); goto cleanup;
            }
            const char *ou = pp_cfproxy_open_url();
            char jb[2400];
            snprintf(jb, sizeof jb, "{\"ok\":true,\"open_url\":\"%s\"}", ou ? ou : "");
            reply(fd, "200 OK", "application/json", jb); goto cleanup;
        }
        if (strcmp(op, "status") == 0) {
            const char *cap = pp_cfproxy_captured_url();
            const char *ou  = pp_cfproxy_open_url();
            char jb[4400];
            snprintf(jb, sizeof jb,
                "{\"running\":%d,\"state\":\"%s\",\"open_url\":\"%s\",\"captured\":\"%s\"}",
                pp_cfproxy_running(), pp_cfproxy_state_name(),
                ou ? ou : "", cap ? cap : "");
            reply(fd, "200 OK", "application/json", jb); goto cleanup;
        }
        if (strcmp(op, "stop") == 0) {
            pp_cfproxy_stop();
            reply(fd, "200 OK", "application/json", "{\"ok\":true}"); goto cleanup;
        }
        reply(fd, "404 Not Found", "text/plain", "unknown cfproxy op\n"); goto cleanup;
    }
    /* v101.97: /api/torrent/ctl?slot=N&op=pause|resume|stop */
    if (strcmp(path, "/api/torrent/ctl") == 0) {
        char sb[8]={0}, op[12]={0};
        if (query) { query_param(query,"slot",sb,sizeof(sb)); query_param(query,"op",op,sizeof(op)); }
        int slot = atoi(sb);
        if (!op[0]) { reply(fd,"400 Bad Request","text/plain","missing op\n"); goto cleanup; }
        if (!strcmp(op,"pause"))       pp_bt_dl_slot_pause(slot, 1);
        else if (!strcmp(op,"resume")) pp_bt_dl_slot_pause(slot, 0);
        else if (!strcmp(op,"stop"))   pp_bt_dl_slot_stop(slot);
        else { reply(fd,"400 Bad Request","text/plain","bad op\n"); goto cleanup; }
        reply(fd, "200 OK", "application/json", "{\"ok\":true}"); goto cleanup;
    }
    if (strncmp(path, "/api/yt", 7) == 0) {
        char u[1200] = {0};
        if (query) query_param(query, "url", u, sizeof(u));
        const char *vid = strstr(u, "watch?v=");
        char vidbuf[32] = {0};
        if (vid) { vid += 8; int i = 0; while (vid[i] && vid[i] != '&' && i < 31) { vidbuf[i] = vid[i]; i++; } vidbuf[i] = 0; }
        else if (strstr(u, "youtu.be/")) { const char *b = strstr(u, "youtu.be/") + 9; int i = 0; while (b[i] && b[i] != '?' && i < 31) { vidbuf[i] = b[i]; i++; } vidbuf[i] = 0; }
        if (!vidbuf[0]) { reply(fd, "400 Bad Request", "text/plain", "no video id\n"); goto cleanup; }
        char purl[200], tmp[256];
        snprintf(purl, sizeof(purl), "https://pipedapi.kavin.rocks/streams/%s", vidbuf);
        snprintf(tmp, sizeof(tmp), "%s/.yt_%s.json", PS_PLAY_DATA, vidbuf);
        if (pp_http_download_file(purl, tmp, NULL, 0) != 0) { reply(fd, "502 Bad Gateway", "text/plain", "piped fetch failed\n"); goto cleanup; }
        reply_file_text(fd, tmp, 512 * 1024); goto cleanup;
    }

    /* Addon add/remove: POST /api/addons  op=add|del, url=... */
    if (strcmp(path, "/api/addons") == 0 && is_post && body) {
        char op[8] = {0}, u[900] = {0};
        query_param(body, "op", op, sizeof(op));
        query_param(body, "url", u, sizeof(u));
        if (!u[0] || strstr(u, "..")) { reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup; }
        if (!strcmp(op, "add")) {
            FILE *f = fopen(PS_PLAY_DB "/stremio_addons.txt", "a");
            if (!f) { reply(fd, "500 Error", "text/plain", "open failed\n"); goto cleanup; }
            fprintf(f, "%s\n", u);
            fclose(f);
            queue_push(PP_WEBUI_CMD_RELOAD_ADDONS, "");
            reply(fd, "200 OK", "text/plain", "addon added\n");
        } else if (!strcmp(op, "del")) {
            /* rebuild file without matching url */
            FILE *f = fopen(PS_PLAY_DB "/stremio_addons.txt", "r");
            if (!f) { reply(fd, "500 Error", "text/plain", "open failed\n"); goto cleanup; }
            char *keep = (char *)malloc(65536); int klen = 0; keep[0] = 0;
            char line[1024];
            while (fgets(line, sizeof(line), f)) {
                char trimmed[1024]; strncpy(trimmed, line, sizeof(trimmed)-1); trimmed[sizeof(trimmed)-1]=0;
                char *nl = strpbrk(trimmed, "\r\n"); if (nl) *nl = 0;
                char *p = trimmed; while (*p==' '||*p=='\t') p++;
                if (!strcmp(p, u)) continue;
                klen += snprintf(keep+klen, 65536-klen, "%s\n", p);
            }
            fclose(f);
            save_text_to_file(PS_PLAY_DB "/stremio_addons.txt", keep);
            free(keep);
            queue_push(PP_WEBUI_CMD_RELOAD_ADDONS, "");
            reply(fd, "200 OK", "text/plain", "addon removed\n");
        } else reply(fd, "400 Bad Request", "text/plain", "bad op\n");
        goto cleanup;
    }

    /* Pegasus game catalog: embedded exFAT catalog (config override supported) */
    if (strncmp(path, "/api/pkg/catalog", 16) == 0) {
        if (is_post && body) {
            char u[1024] = {0};
            if (!query_param(body, "url", u, sizeof(u))) {
                reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup;
            }
            if (u[0] && strncasecmp(u, "http", 4)) {
                reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup;
            }
            save_text_to_file(PS_PLAY_CFG "/pkg_catalog.txt", u);
            reply(fd, "200 OK", "text/plain", u[0] ? "override saved\n" : "override cleared (embedded catalog active)\n");
            goto cleanup;
        }
        char ovr[1024] = {0};
        FILE *of = fopen(PS_PLAY_CFG "/pkg_catalog.txt", "r");
        if (of) { fgets(ovr, sizeof(ovr), of); fclose(of); }
        char *nl = strpbrk(ovr, "\r\n"); if (nl) *nl = 0;
        if (ovr[0]) {
            const char *tmp = PS_PLAY_DATA "/.pkg_catalog.json";
            if (pp_http_download_file(ovr, tmp, NULL, 0) == 0) {
                reply_file_text(fd, tmp, 2 * 1024 * 1024);
                goto cleanup;
            }
        }
        char hdr[256];
        int hl = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
            "Content-Length: %zu\r\nCache-Control: max-age=3600\r\n\r\n",
            sizeof(g_pegasus_catalog));
        send_all(fd, hdr, (size_t)hl);
        send_all(fd, (const char *)g_pegasus_catalog, sizeof(g_pegasus_catalog));
        goto cleanup;
    }

    /* Virtual gamepad: WebUI remote control - mask of held buttons (hex) */
    if (strncmp(path, "/api/pad", 8) == 0) {
        char m[16] = {0}, sx[8] = {0}, sy[8] = {0}, rxq[8] = {0}, ryq[8] = {0};
        if (query) { query_param(query, "mask", m, sizeof(m)); query_param(query, "lx", sx, sizeof(sx));
            query_param(query, "ly", sy, sizeof(sy)); query_param(query, "rx", rxq, sizeof(rxq));
            query_param(query, "ry", ryq, sizeof(ryq)); }
        g_webui_pad_bits = (uint32_t)strtoul(m, NULL, 16);
        if (sx[0])  g_webui_pad_lx = (uint8_t)strtoul(sx, NULL, 16);
        if (sy[0])  g_webui_pad_ly = (uint8_t)strtoul(sy, NULL, 16);
        if (rxq[0]) g_webui_pad_rx = (uint8_t)strtoul(rxq, NULL, 16);
        if (ryq[0]) g_webui_pad_ry = (uint8_t)strtoul(ryq, NULL, 16);
        reply(fd, "200 OK", "text/plain", "ok\n");
        goto cleanup;
    }

    /* Config editor whitelistato: GET/POST /cfg?f=<key> */
    if (strncmp(path, "/cfg", 4) == 0 && (path[4] == 0 || path[4] == '/')) {
        static const struct { const char *key; const char *path; } CFG_MAP[] = {
            {"stremio_addons", PS_PLAY_DB  "/stremio_addons.txt"},
            {"autoloader",     PS_PLAY_PAY "/config.txt"},
            {"iptv_m3u",       PS_PLAY_CFG "/iptv_m3u.txt"},
            {"epg",            PS_PLAY_CFG "/epg.txt"},
            {"opensub",        PS_PLAY_CFG "/opensub.txt"},
            {NULL, NULL}
        };
        char key[64] = {0};
        if (query && query_param(query, "f", key, sizeof(key))) {
            const char *fp = NULL;
            for (int i = 0; CFG_MAP[i].key; i++)
                if (!strcmp(key, CFG_MAP[i].key)) fp = CFG_MAP[i].path;
            if (!fp) {
                reply(fd, "403 Forbidden", "text/plain", "unknown config\n");
            } else if (is_post && body && body[0]) {
                save_text_to_file(fp, body);
                if (!strcmp(key, "stremio_addons"))
                    queue_push(PP_WEBUI_CMD_RELOAD_ADDONS, "");
                reply(fd, "200 OK", "text/plain", "saved\n");
            } else {
                reply_file_text(fd, fp, 256 * 1024);
            }
        } else {
            reply(fd, "400 Bad Request", "text/plain", "missing f\n");
        }
        goto cleanup;
    }

    if (strcmp(path, "/upload/payload") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "payloads");
        goto cleanup;
    }

    /* b65: app self-update. /data/homebrew/PSPL47000.ffpkg is the mounted image (ShadowMountPlus; b102: PSPL47000 - the
     * folder's title ID - instead of LAPY47000: one ID for the folder, the image and the title). The panel receives a
     * new .ffpkg, backs up the current one, then replaces it keeping the FIXED name so the home-screen tile (a shortcut to
     * that path) still points at it. The app can't rewrite a mounted image while running, so after the file is in place the
     * phone (or /api/update/relaunch) closes PS Play; ShadowMount mounts the new image and the watcher relaunches it. */
    /* b102: the Shop's catalogues from the phone - list, upload in two steps (the file lands in .incoming; "commit"
     * checks it, puts it in /data/ps_play/catalogs and answers with the result: the upload's own reply comes before any
     * check), delete. PS Play reloads them after every change (the "shopreload" command). Only .json, a safe name,
     * 64 MB at most, and the content must start like JSON. */
    if (strncmp(path, "/api/catalogs", 13) == 0) {
        static const char *CAT = "/data/ps_play/catalogs";
        char nm[96] = {0};
        if (query) query_param(query, "name", nm, sizeof(nm));
        int name_ok = 0;
        {
            const size_t L = strlen(nm);
            name_ok = L >= 6 && L <= 80 && nm[0] != '.' && strstr(nm, "..") == NULL && strcasecmp(nm + L - 5, ".json") == 0;
            for (size_t i = 0; name_ok && i < L; ++i) {
                const char c = nm[i];
                name_ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
            }
        }
        mkdir("/data/ps_play", 0777);
        mkdir(CAT, 0777);
        mkdir("/data/ps_play/catalogs/.incoming", 0777);
        if (strcmp(path, "/api/catalogs") == 0 && !is_post && !is_put) {   /* the list */
            DIR *d = opendir(CAT);
            char *json = (char *)malloc(32768);
            if (!json) { if (d) closedir(d); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
            int jl = snprintf(json, 32768, "{\"ok\":true,\"dir\":\"%s\",\"items\":[", CAT);
            int first = 1;
            if (d) {
                struct dirent *e;
                while ((e = readdir(d)) != NULL && jl < 31000) {
                    const size_t L = strlen(e->d_name);
                    if (L < 6 || e->d_name[0] == '.' || strcasecmp(e->d_name + L - 5, ".json") != 0) continue;
                    char full[512];
                    snprintf(full, sizeof full, "%s/%s", CAT, e->d_name);
                    struct stat st;
                    if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
                    char en[256];
                    json_esc(e->d_name, en, sizeof en);
                    jl += snprintf(json + jl, 32768 - jl, "%s{\"name\":\"%s\",\"size\":%lld,\"mtime\":%lld}", first ? "" : ",", en,
                                   (long long)st.st_size, (long long)st.st_mtime);
                    first = 0;
                }
                closedir(d);
            }
            snprintf(json + jl, 32768 - jl, "]}\n");
            reply(fd, "200 OK", "application/json", json);
            free(json);
            goto cleanup;
        }
        if (!name_ok) {
            reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"error\":\"the name: letters, digits, . _ - and .json at the end\"}\n");
            goto cleanup;
        }
        char part[512], dest[512];
        snprintf(part, sizeof part, "%s/.incoming/%s.part", CAT, nm);
        snprintf(dest, sizeof dest, "%s/%s", CAT, nm);
        if (strcmp(path, "/api/catalogs/upload") == 0 && (is_put || is_post)) {
            char force[600];
            snprintf(force, sizeof force, "FORCE:%s", part);
            handle_upload(fd, req, n, force);   /* replies with what it received; the check is the commit */
            goto cleanup;
        }
        if (strcmp(path, "/api/catalogs/commit") == 0 && is_post) {
            struct stat st;
            const char *err = NULL;
            if (stat(part, &st) != 0 || st.st_size <= 0) err = "nothing was uploaded";
            else if (st.st_size > 64LL * 1024 * 1024) err = "too big (64 MB at most)";
            else {
                FILE *f = fopen(part, "rb");
                int c = EOF;
                if (f) { do { c = fgetc(f); } while (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == 0xEF || c == 0xBB || c == 0xBF); fclose(f); }
                if (c != '{' && c != '[') err = "this is not a JSON catalogue";
            }
            if (err) {
                unlink(part);
                char js[200];
                snprintf(js, sizeof js, "{\"ok\":false,\"error\":\"%s\"}\n", err);
                reply(fd, "200 OK", "application/json", js);
                goto cleanup;
            }
            if (rename(part, dest) != 0) {
                unlink(part);
                reply(fd, "200 OK", "application/json", "{\"ok\":false,\"error\":\"could not save it\"}\n");
                goto cleanup;
            }
            pp_log_write("shop", "catalogs", "catalogue from the web panel: %s (%lld bytes)", nm, (long long)st.st_size);
            extern void pp_wb_cmd(const char *cmd);
            pp_wb_cmd("shopreload");   /* PS Play reads the folder again */
            char js[200];
            snprintf(js, sizeof js, "{\"ok\":true,\"size\":%lld}\n", (long long)st.st_size);
            reply(fd, "200 OK", "application/json", js);
            goto cleanup;
        }
        if (strcmp(path, "/api/catalogs/delete") == 0 && is_post) {
            const int ok = unlink(dest) == 0;
            if (ok) {
                pp_log_write("shop", "catalogs", "catalogue removed from the web panel: %s", nm);
                extern void pp_wb_cmd(const char *cmd);
                pp_wb_cmd("shopreload");
            }
            reply(fd, "200 OK", "application/json", ok ? "{\"ok\":true}\n" : "{\"ok\":false,\"error\":\"not found\"}\n");
            goto cleanup;
        }
    }

    if (strcmp(path, "/api/update/ffpkg") == 0 && (is_put || is_post)) {
        /* b68 fix: the receive-into-.new path and the swap-into-place both happen BEFORE we reply, in one place, so the
         * phone never sees a half-done state and never has to rename anything itself (the b67 run lost the image to a
         * race between the panel's rename and a manual one). ShadowMount mounts ANY *.ffpkg here, and PS Play's image can
         * have any name (LAPY47000_v1005RC_buildNN-x.ffpkg), so we first move EVERY existing LAPY47000*.ffpkg aside to
         * *.ffpkg.bak (one backup kept), then land the new one as the single LAPY47000.ffpkg. Upload goes to .part first;
         * only a complete .part is renamed into place. */
        mkdir("/data/homebrew", 0777);
        /* 1) receive into a .part file (handle_upload replies to the client here) */
        handle_upload(fd, req, n, "FORCE:/data/homebrew/PSPL47000.ffpkg.part");
        struct stat st;
        if (stat("/data/homebrew/PSPL47000.ffpkg.part", &st) != 0 || st.st_size <= 0) {
            pp_log_write("update", "ffpkg", "upload produced no file - nothing changed");
            goto cleanup;
        }
        const long long got = (long long)st.st_size;
        /* 2) move every existing LAPY47000*.ffpkg (any name) to <name>.bak, so only the new image remains mountable */
        DIR *d = opendir("/data/homebrew");
        if (d) {
            struct dirent *e; char old_bak_done = 0;
            while ((e = readdir(d)) != NULL) {
                const size_t L = strlen(e->d_name);
                /* b102: the old image name too (LAPY47000*.ffpkg, until b101): moved aside the first time, or the
                 * console would have two PS Play, the old LAPY47000 and the new PSPL47000 */
                if (strncmp(e->d_name, "PSPL47000", 9) != 0 && strncmp(e->d_name, "LAPY47000", 9) != 0) continue;
                if (L < 6 || strcmp(e->d_name + L - 6, ".ffpkg") != 0) continue; /* only *.ffpkg, not .part/.bak */
                char from[512], to[512];
                snprintf(from, sizeof from, "/data/homebrew/%s", e->d_name);
                snprintf(to, sizeof to, "/data/homebrew/%s.bak", e->d_name);
                if (!old_bak_done) { /* keep just one generation of backups: drop any previous *.bak first */
                    /* (best-effort; a stale .bak from this same name is overwritten by rename below anyway) */
                    old_bak_done = 1;
                }
                if (strncmp(e->d_name, "LAPY47000", 9) == 0) {   /* b106: the old PS Play (another title ID): deleted, */
                    unlink(from);                                  /* not kept - kept, it stayed on the Home as a second PS Play */
                    pp_log_write("update", "ffpkg", "old PS Play image %s deleted", e->d_name);
                    continue;
                }
                rename(from, to);
                pp_log_write("update", "ffpkg", "old image %s -> %s.bak", e->d_name, e->d_name);
            }
            closedir(d);
        }
        /* 3) land the new image as the single canonical name */
        rename("/data/homebrew/PSPL47000.ffpkg.part", "/data/homebrew/PSPL47000.ffpkg");
        pp_log_write("update", "ffpkg", "new image in place as PSPL47000.ffpkg (%lld bytes); old images kept as .bak", got);
        goto cleanup;
    }

    /* b65: close PS Play so ShadowMount picks up the new image (the watcher relaunches it). The phone calls this after the
     * upload confirms. relaunch2.txt is NOT written here, so the watcher does not immediately relaunch the OLD image; the
     * app's own shutdown path writes it if "return to PS Play" is on. */
    if (strcmp(path, "/api/update/relaunch") == 0 && (is_post || is_put)) {
        pp_log_write("update", "relaunch", "update: closing PS Play for remount");
        queue_push(PP_WEBUI_CMD_SELF_RELAUNCH, "");   /* the app handles this on its own thread (see psplay.cpp) */
        reply(fd, "200 OK", "application/json", "{\"ok\":true,\"msg\":\"relaunch requested\"}\n");
        goto cleanup;
    }

    /* b65: update status - does the image exist, how big, is a backup present */
    if (strcmp(path, "/api/update/status") == 0 && !is_post) {
        struct stat cur, bak;
        /* b102: PSPL47000.ffpkg; until the first update to the new name, the old LAPY47000.ffpkg */
        long long cs = stat("/data/homebrew/PSPL47000.ffpkg", &cur) == 0 ? (long long)cur.st_size : -1;
        if (cs < 0 && stat("/data/homebrew/LAPY47000.ffpkg", &cur) == 0) cs = (long long)cur.st_size;
        long long bs = stat("/data/homebrew/PSPL47000.ffpkg.bak", &bak) == 0 ? (long long)bak.st_size : -1;
        if (bs < 0 && stat("/data/homebrew/LAPY47000.ffpkg.bak", &bak) == 0) bs = (long long)bak.st_size;
        char js[256];
        snprintf(js, sizeof js, "{\"ok\":true,\"image\":%lld,\"backup\":%lld,\"build\":\"%s\"}\n", cs, bs, PP_WEBUI_VERSION);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }

    /* v1.005: universal file upload. Keeps the real name + extension and routes by ?dest= or, when dest=auto, by the
     * file extension: playlists -> IPTV, guides -> EPG, .pkg -> PKG, ROMs -> emulators, catalogs -> catalog dir,
     * everything else -> Downloads. This replaces the photo-only limitation so ANY file works. */
    if (strcmp(path, "/upload/file") == 0 && (is_put || is_post)) {
        char dest[32] = "auto";
        { const char *q = strstr(req, "?dest="); if (q) { q += 6; int k = 0; while (q[k] && q[k] != ' ' && q[k] != '&' && k < 31) { dest[k] = q[k]; k++; } dest[k] = 0; } }
        /* pull the filename to pick a target when dest=auto */
        char fn[256] = {0};
        if (!find_header(req, "x-filename", fn, sizeof fn)) { const char *cd = strcasestr(req, "filename=\""); if (cd) { cd += 10; const char *ce = strchr(cd, '"'); int fl = ce ? (int)(ce - cd) : 0; if (fl > 0 && fl < 250) { memcpy(fn, cd, fl); fn[fl] = 0; } } }
        else { char tmp[256]; wui_filename_decode(req, tmp, sizeof tmp); snprintf(fn, sizeof fn, "%s", tmp); }
        const char *ext = strrchr(fn, '.'); char e[16] = {0};
        if (ext) { int k = 0; while (ext[k] && k < 15) { e[k] = (char)tolower((unsigned char)ext[k]); k++; } e[k] = 0; }
        const char *target;
        if      (!strcmp(dest, "downloads")) target = PS_PLAY_DATA "/downloads";
        else if (!strcmp(dest, "iptv"))      target = "m3u"; /* handle_upload maps "m3u" -> PS_PLAY_IPTV */
        else if (!strcmp(dest, "epg"))       target = PS_PLAY_DATA "/epg";
        else if (!strcmp(dest, "pkg"))       target = PS_PLAY_DATA "/pkg";
        else if (!strcmp(dest, "roms"))      target = "roms";
        else if (!strcmp(dest, "catalogs"))  target = PS_PLAY_DATA "/catalogs";
        else { /* auto: decide from the extension */
            if      (!strcmp(e, ".m3u") || !strcmp(e, ".m3u8")) target = "m3u";
            else if (!strcmp(e, ".xml") || !strcmp(e, ".epg") || !strcmp(e, ".xmltv") || !strcmp(e, ".gz")) target = PS_PLAY_DATA "/epg";
            else if (!strcmp(e, ".pkg")) target = PS_PLAY_DATA "/pkg";
            else if (!strcmp(e, ".gb") || !strcmp(e, ".gbc") || !strcmp(e, ".gba") || !strcmp(e, ".nes") || !strcmp(e, ".sfc") || !strcmp(e, ".smc") || !strcmp(e, ".md") || !strcmp(e, ".gen") || !strcmp(e, ".z64") || !strcmp(e, ".n64")) target = "roms";
            else if (!strcmp(e, ".json")) target = PS_PLAY_DATA "/catalogs";
            else target = PS_PLAY_DATA "/downloads";
        }
        /* make sure PS_PLAY_DATA subfolders exist */
        mkdir(PS_PLAY_DATA "/downloads", 0777); mkdir(PS_PLAY_DATA "/epg", 0777);
        mkdir(PS_PLAY_DATA "/pkg", 0777); mkdir(PS_PLAY_DATA "/catalogs", 0777);
        handle_upload(fd, req, n, target);
        goto cleanup;
    }

    if (strcmp(path, "/upload/rom") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "roms");
        goto cleanup;
    }

    if (strcmp(path, "/upload/m3u") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "m3u");
        goto cleanup;
    }

    if (strcmp(path, "/upload/torrent") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "torrent");
        goto cleanup;
    }

    if (strcmp(path, "/upload/photo") == 0 && (is_put || is_post)) { /* v8.21: photos from the phone */
        mkdir(PS_PLAY_DATA "/photos", 0777);
        handle_upload(fd, req, n, PS_PLAY_DATA "/photos/phone");
        goto cleanup;
    }

    if (strcmp(path, "/upload/bg") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "bg");
        goto cleanup;
    }

    /* Upload generico in una directory arbitraria (file manager FTP):
     * /upload/fs?dir=/data/ps_play/... — solo sotto /data o /mnt */
    if (strcmp(path, "/upload/iptv") == 0 && (is_put || is_post)) {
        handle_upload(fd, req, n, "m3u");
        goto cleanup;
    }
    if (strcmp(path, "/upload/fs") == 0 && (is_put || is_post)) {
        char dd[600] = {0};
        if (!query_param(query, "dir", dd, sizeof(dd)) || dd[0] != '/' || strstr(dd, "..")) { /* v10.02: any folder (was /data and /mnt only) */
            reply(fd, "403 Forbidden", "text/plain", "dir not allowed\n");
            goto cleanup;
        }
        handle_upload(fd, req, n, dd);
        goto cleanup;
    }

    if (strcmp(path, "/status") == 0) {
        char body[1280];
        char title[256];
        int playing;
        double pos, dur;
        int i, o = 0;

        pthread_mutex_lock(&g_mtx);
        snprintf(title, sizeof(title), "%s", g_title);
        playing = g_playing;
        pos = g_pos;
        dur = g_dur;
        pthread_mutex_unlock(&g_mtx);

        (void)o;
        for (i = 0; title[i]; i++)
            if (title[i] == '"' || title[i] == '\\')
                title[i] = ' ';

        /* accento dell'app: la WebUI si colora come la UI sulla console */
        uint32_t acc = pp_theme_accent_color();
        char acc_hex[16];
        snprintf(acc_hex, sizeof(acc_hex), "#%02X%02X%02X",
                 (int)(acc & 0xFF), (int)((acc >> 8) & 0xFF),
                 (int)((acc >> 16) & 0xFF));

        {
            char pk[80]; int pi;
            snprintf(pk, sizeof(pk), "%s", g_pkg_install_status);
            for (pi = 0; pk[pi]; pi++) if (pk[pi] == '"' || pk[pi] == '\\') pk[pi] = ' ';
            snprintf(body, sizeof(body),
                 "{\"title\":\"%s\",\"playing\":%d,"
                 "\"position\":%.1f,\"duration\":%.1f,\"accent\":\"%s\","
                 "\"dl_active\":%d,\"pkg_on\":%d,\"pkg_pct\":%d,\"pkg_status\":\"%s\","
                 "\"version\":\"%s\"}",
                 title, playing ? 1 : 0, pos, dur, acc_hex,
                 pp_dl_active_count(), g_pkg_installing,
                 g_pkg_install_progress, pk, PP_WEBUI_VERSION);
        }
        reply(fd, "200 OK", "application/json", body);
            goto cleanup;
    }

    if (strcmp(path, "/play") == 0) {
        char u[2048];
        if (query_param(query, "u", u, sizeof(u)) && u[0]) {
            /* v101.103: link YouTube -> risoluzione in stream diretto (Piped).
             * SponsorBlock viene attivato sull'URL originale prima del push. */
            if (strstr(u, "youtube.com/watch") || strstr(u, "youtu.be/") || strstr(u, "/shorts/")) {
                char su[2048];
                if (yt_resolve_stream(u, su, sizeof(su)) == 0) {
                    extern void pp_sb_prime(const char *url);
                    pp_sb_prime(u);
                    queue_push(PP_WEBUI_CMD_PLAY, su);
                    reply(fd, "200 OK", "text/plain", "ok\n");
                } else {
                    reply(fd, "502 Bad Gateway", "text/plain",
                          "youtube resolve failed (all piped instances down?)\n");
                }
                goto cleanup;
            }
            queue_push(PP_WEBUI_CMD_PLAY, u);
            reply(fd, "200 OK", "text/plain", "ok\n");
        } else {
            reply(fd, "400 Bad Request", "text/plain", "missing u\n");
        }
        goto cleanup;
    }

    /* GET /api/browser_history — legge la cronologia del browser */
    if (strcmp(path, "/api/browser_history") == 0) {
        char body[8192] = {0};
        int off = 0;
        off += snprintf(body + off, sizeof(body) - off, "[");
        for (int i = 0; i < g_web_history_count && i < WEB_HISTORY_MAX; i++) {
            if (i > 0) off += snprintf(body + off, sizeof(body) - off, ",");
            off += snprintf(body + off, sizeof(body) - off, "\"%s\"", g_web_history[i]);
        }
        off += snprintf(body + off, sizeof(body) - off, "]");
        reply(fd, "200 OK", "application/json", body);
        goto cleanup;
    }

    /* POST /api/browser_history — aggiunge URL alla cronologia */
    if (strcmp(path, "/api/browser_history") == 0 && is_post) {
        char url[512] = {0};
        if (body && body[0]) {
            snprintf(url, sizeof(url), "%s", body);
            web_history_add(url);
            reply(fd, "200 OK", "text/plain", "ok\n");
        } else {
            reply(fd, "400 Bad Request", "text/plain", "missing url\n");
        }
        goto cleanup;
    }

    /* v81: /dlna — pagina mobile per castare un URL video su renderer DLNA */
    if (strcmp(path, "/dlna") == 0) {
        reply(fd, "200 OK", "text/html; charset=utf-8",
            "<!DOCTYPE html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>PS PLAY DLNA</title><style>body{font-family:sans-serif;background:#111;color:#eee;"
            "padding:20px;max-width:500px;margin:auto}input,button{width:100%;padding:12px;margin:8px 0;"
            "border-radius:8px;border:1px solid #444;background:#222;color:#eee;font-size:16px}"
            "button{background:#4a90e2;border:none;font-weight:bold}h2{color:#4a90e2}</style></head><body>"
            "<h2>DLNA Cast</h2>"
            "<form method='POST' action='/play'>"
            "<input name='url' placeholder='Video URL (http://...)' required>"
            "<button type='submit'>Cast to TV</button></form>"
            "<p style='color:#aaa;font-size:13px'>Paste a direct video link (mp4/mkv) and press Cast. "
            "The video will be played on the DLNA renderer selected on the console.</p>"
            "</body></html>");
        return;
    }

    /* v81: /iptv — gestione lista M3U ed EPG da telefono */
    if (strcmp(path, "/iptv") == 0) {
        char list_html[16384]; int lp = 0;
        lp += snprintf(list_html+lp, sizeof(list_html)-lp,
            "<!DOCTYPE html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>PS PLAY IPTV</title><style>body{font-family:sans-serif;background:#111;color:#eee;"
            "padding:20px;max-width:500px;margin:auto}input,button{width:100%%;padding:12px;margin:8px 0;"
            "border-radius:8px;border:1px solid #444;background:#222;color:#eee;font-size:16px}"
            "button{background:#e24a90;border:none;font-weight:bold}h2{color:#e24a90}"
            ".f{display:flex;justify-content:space-between;align-items:center;padding:10px;"
            "background:#1a1a1a;border-radius:8px;margin:6px 0}.f a{color:#4a90e2;text-decoration:none}"
            ".del{color:#e24a4a;font-size:20px;padding:4px 10px;background:none;border:none}</style>"
            "</head><body><h2>IPTV Manager</h2><h3 style='color:#aaa'>Playlist M3U caricate</h3>");
        DIR *id = opendir("/data/ps_play/iptv");
        if (id) {
            struct dirent *ie;
            while ((ie = readdir(id)) && lp < (int)sizeof(list_html)-512) {
                if (ie->d_name[0] == '.') continue;
                const char *dot = strrchr(ie->d_name, '.');
                if (!dot || (strcasecmp(dot,".m3u") && strcasecmp(dot,".m3u8"))) continue;
                char fn[256]; snprintf(fn, sizeof(fn), "%s", ie->d_name); /* v7.15: era "%%s" */
                char *sp = strchr(fn, '_');
                if (sp) *sp = 0;
                lp += snprintf(list_html+lp, sizeof(list_html)-lp,
                    "<div class=f><a href='/cmd?c=iptv_load&name=%s'>%s</a>"
                    "<button class=del onclick=\"if(confirm('Delete %s?'))fetch('/cmd?c=iptv_del&name=%s').then(()=>location.reload())\">&#10005;</button></div>",
                    ie->d_name, sp?sp+1:ie->d_name, sp?sp+1:ie->d_name, ie->d_name);
            }
            closedir(id);
        }
        lp += snprintf(list_html+lp, sizeof(list_html)-lp,
            "<h3 style='color:#aaa'>Load from URL</h3>"
            "<form method='POST' action='/cmd?c=iptv_fetch'><input name='url' placeholder='https://.../lista.m3u'>"
            "<button>Download playlist</button></form>"
            "<h3 style='color:#aaa'>Load from file</h3>"
            "<form method='POST' action='/upload/m3u' enctype='multipart/form-data'>"
            "<input type=file name=f accept='.m3u,.m3u8'><button>Upload file</button></form>"
            "<h3 style='color:#aaa'>EPG (epg.xml)</h3>"
            "<form method='POST' action='/cmd?c=epg_fetch'><input name='url' placeholder='https://.../epg.xml'>"
            "<button>Download EPG</button></form>"
            "<p style='color:#666;font-size:12px'>Playlists go in /data/ps_play/iptv/</p>"
            "</body></html>");
        reply(fd, "200 OK", "text/html; charset=utf-8", list_html);
        return;
    }

    if (strcmp(path, "/cmd") == 0) {
        /* I parametri possono arrivare nella query (?c=...) o nel body
         * POST (cmd=...&name=...): prima il body restava ignorato e
         * send_payload / download_rom dalla WebUI fallivano sempre. */
        const char *qs = (body && body[0]) ? body : query;
        char c[64] = {0}, v[256] = {0};
        if (!query_param(qs, "c", c, sizeof(c)))
            query_param(qs, "cmd", c, sizeof(c));
        query_param(qs, "v", v, sizeof(v));

        if (strcmp(c, "pause") == 0)      queue_push(PP_WEBUI_CMD_PAUSE, "");
        else if (strcmp(c, "stop") == 0)  queue_push(PP_WEBUI_CMD_STOP, "");
        else if (strcmp(c, "home") == 0)  queue_push(PP_WEBUI_CMD_HOME, "");
        else if (strcmp(c, "seek") == 0)  queue_push(PP_WEBUI_CMD_SEEK, v);

        /* v81: IPTV manager — delete/fetch playlist, fetch EPG */
        else if (strcmp(c, "iptv_del") == 0) {
            char nm[512] = {0};
            query_param(qs, "name", nm, sizeof(nm));
            char full[640];
            if (nm[0] && strchr(nm, '/') == NULL && strchr(nm, '.') != nm) {
                snprintf(full, sizeof(full), "/data/ps_play/iptv/%s", nm);
                if (unlink(full) == 0) reply(fd, "200 OK", "text/plain", "deleted\n");
                else reply(fd, "404 Not Found", "text/plain", "not found\n");
            } else reply(fd, "400 Bad Request", "text/plain", "bad name\n");
            goto cleanup;
        }
        else if (strcmp(c, "iptv_fetch") == 0) {
            char u[1024] = {0};
            query_param(qs, "url", u, sizeof(u));
            if (!u[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
            const char *bn = strrchr(u, '/');
            char dest[640];
            snprintf(dest, sizeof(dest), "/data/ps_play/iptv/%s", bn ? bn+1 : "lista.m3u");
            /* sostituisci query string nel nome se presente */
            char *q = strchr(dest, '?'); if (q) *q = 0;
            if (pp_http_download_file(u, dest, NULL, 0) == 0)
                reply(fd, "200 OK", "text/plain", "playlist saved\n");
            else reply(fd, "500 Error", "text/plain", "download failed\n");
            goto cleanup;
        }
        else if (strcmp(c, "epg_fetch") == 0) {
            char u[1024] = {0};
            query_param(qs, "url", u, sizeof(u));
            if (!u[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
            if (pp_http_download_file(u, "/data/ps_play/epg.xml", NULL, 0) == 0)
                reply(fd, "200 OK", "text/plain", "epg saved\n");
            else reply(fd, "500 Error", "text/plain", "download failed\n");
            goto cleanup;
        }

        /* ---- payload manager: invia un payload alla console ---- */
        else if (strcmp(c, "send_payload") == 0) {
            char nm[600] = {0};
            query_param(qs, "name", nm, sizeof(nm));
            if (!nm[0]) { reply(fd, "400 Bad Request", "text/plain", "missing name\n"); goto cleanup; }
            /* path assoluto consentito solo sotto /data o /mnt */
            char full[700];
            if (nm[0] == '/') {
                if (strncmp(nm, "/data/", 6) != 0 && strncmp(nm, "/mnt/", 5) != 0) {
                    reply(fd, "403 Forbidden", "text/plain", "path not allowed\n");
                    goto cleanup;
                }
                snprintf(full, sizeof(full), "%s", nm);
            } else {
                snprintf(full, sizeof(full), "%s/%s", PS_PLAY_PAY, nm);
            }
            struct stat st;
            if (stat(full, &st) != 0) {
                reply(fd, "404 Not Found", "text/plain", "payload not found\n");
                goto cleanup;
            }
            int r = pp_payload_send("127.0.0.1", 9021, full);
            if (r == 0) reply(fd, "200 OK", "text/plain", "payload sent\n");
            else reply(fd, "500 Error", "text/plain", "send failed (elfldr not listening on 9021?)\n");
            goto cleanup;
        }

        /* ---- download manager ---- */
        else if (strcmp(c, "dl_pause") == 0 || strcmp(c, "dl_resume") == 0 ||
                 strcmp(c, "dl_cancel") == 0 || strcmp(c, "dl_remove") == 0) {
            char ids[16] = {0};
            query_param(qs, "id", ids, sizeof(ids));
            int id = atoi(ids);
            if (strcmp(c, "dl_pause") == 0) pp_dl_pause(id);
            else if (strcmp(c, "dl_resume") == 0) pp_dl_resume(id);
            else if (strcmp(c, "dl_cancel") == 0) pp_dl_cancel(id);
            else pp_dl_remove(id);
        }
        else if (strcmp(c, "download_url") == 0) {
            char url[1024] = {0}, dest[600] = {0}, label[160] = {0};
            query_param(qs, "url", url, sizeof(url));
            query_param(qs, "dest", dest, sizeof(dest));
            query_param(qs, "label", label, sizeof(label));
            if (!url[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
            if (!dest[0]) snprintf(dest, sizeof(dest), "%s", pp_dl_default_dir());
            /* sicurezza: destinazione solo sotto /data o /mnt */
            if (strncmp(dest, "/data/", 6) != 0 && strncmp(dest, "/mnt/", 5) != 0) {
                reply(fd, "403 Forbidden", "text/plain", "dest not allowed\n");
                goto cleanup;
            }
            /* v101.103: i magnet: incollati in /send partono col motore torrent */
            if (!strncmp(url, "magnet:?", 8)) {
                extern int pp_bt_dl_start_magnet(const char *, const char *);
                int brc = pp_bt_dl_start_magnet(url, dest);
                reply(fd, brc >= 0 ? "200 OK" : "500 Error", "application/json",
                      brc >= 0 ? "{\"ok\":true,\"torrent\":true}\n"
                               : "{\"ok\":false,\"err\":\"torrent start failed\"}\n");
                goto cleanup;
            }
            int id = pp_dl_add_ex(url, dest, NULL, label[0] ? label : NULL, "PHONE", 1);
            char resp[96];
            if (id >= 0) snprintf(resp, sizeof(resp), "{\"ok\":true,\"id\":%d}\n", id);
            else snprintf(resp, sizeof(resp), "{\"ok\":false,\"err\":\"queue full or bad url\"}\n");
            reply(fd, id >= 0 ? "200 OK" : "500 Error", "application/json", resp);
            goto cleanup;
        }
        else if (strcmp(c, "store_download") == 0) {
            /* v101.117: download dallo store payload per INDICE — finisce in
             * /data/ps_play/payloads con tracking versione + SHA-256 */
            char idxs[16] = {0};
            query_param(qs, "idx", idxs, sizeof(idxs));
            extern int pm_store_download(int idx);
            int rc = idxs[0] ? pm_store_download(atoi(idxs)) : -1;
            reply(fd, rc == 0 ? "200 OK" : "500 Error", "application/json",
                  rc == 0 ? "{\"ok\":true}\n"
                          : "{\"ok\":false,\"err\":\"queue full or bad idx\"}\n");
            goto cleanup;
        }
        else if (strcmp(c, "payload_update_all") == 0) {
            /* v101.117: aggiorna tutti i payload non allineati al catalogo */
            extern int pm_store_update_all(void);
            int q = pm_store_update_all();
            char resp[96];
            snprintf(resp, sizeof(resp), "{\"ok\":true,\"queued\":%d}\n", q);
            reply(fd, "200 OK", "application/json", resp);
            goto cleanup;
        }
        else if (strcmp(c, "download_rom") == 0) {
            char url[1024] = {0}, sys[32] = {0};
            query_param(qs, "url", url, sizeof(url));
            query_param(qs, "sys", sys, sizeof(sys));
            if (!url[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
            (void)sys;
            char dest[600], label[160];
            snprintf(dest, sizeof(dest), "/data/ps_play/roms");
            mkdir("/data/ps_play/roms", 0777);
            const char *bn = strrchr(url, '/');
            snprintf(label, sizeof(label), "%s", bn ? bn + 1 : "rom");
            int id = pp_dl_add(url, dest, label);
            char resp[128];
            if (id >= 0) snprintf(resp, sizeof(resp), "Download started (#%d) in %s\n", id, dest);
            else snprintf(resp, sizeof(resp), "Download queue full or invalid URL\n");
            reply(fd, id >= 0 ? "200 OK" : "500 Error", "text/plain", resp);
            goto cleanup;
        }
        else {
            reply(fd, "400 Bad Request", "text/plain", "unknown cmd\n");
            goto cleanup;
        }
        reply(fd, "200 OK", "text/plain", "ok\n");
            goto cleanup;
    }

    /* ---- shop catalogo PS5 (v100.91) ---- */
    if (strcmp(path, "/api/shop") == 0) {
        extern int shop_cat_ps5_count(void);
        extern const char *shop_cat_ps5_title(int);
        extern const char *shop_cat_ps5_link(int, int);
        extern const char *shop_cat_ps5_poster(int);
        int n = shop_cat_ps5_count();
        char *json = (char *)malloc(262144);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = snprintf(json, 262144, "[");
        for (int i = 0; i < n && jlen < 250000; i++) {
            jlen += snprintf(json + jlen, 262144 - jlen,
                "%s{\"t\":\"%s\",\"p\":\"%s\",\"l\":\"%s\",\"l2\":\"%s\",\"l3\":\"%s\"}",
                i ? "," : "", shop_cat_ps5_title(i), shop_cat_ps5_poster(i),
                shop_cat_ps5_link(i, 0), shop_cat_ps5_link(i, 1), shop_cat_ps5_link(i, 2));
        }
        jlen += snprintf(json + jlen, 262144 - jlen, "]\n");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* ---- download manager: lista coda ---- */
    if (strcmp(path, "/api/downloads") == 0 && is_post && body) {
        char u[2048] = {0}, dst[256] = "/data/ps_play/downloads";
        query_param(body, "url", u, sizeof(u));
        query_param(body, "path", dst, sizeof(dst));
        if (!u[0] || strncasecmp(u, "http", 4)) {
            reply(fd, "400 Bad Request", "text/plain", "bad url\n"); goto cleanup;
        }
        if (strstr(dst, "..")) {
            reply(fd, "403 Forbidden", "text/plain", "bad dest\n"); goto cleanup;
        }
        mkdir("/data/ps_play", 0777);
        mkdir(dst, 0777);
        /* v101.110: resolve_page=1 anche qui (pagine hosting -> link diretto) */
        extern int pp_dl_add_ex(const char *, const char *, const char *,
                                const char *, const char *, int);
        int id = pp_dl_add_ex(u, dst, NULL, NULL, "WEBUI", 1);
        char resp[160];
        snprintf(resp, sizeof(resp),
                 "{\"ok\":%s,\"id\":%d}\n", id >= 0 ? "true" : "false", id);
        reply(fd, id >= 0 ? "200 OK" : "500 Error", "application/json", resp);
        goto cleanup;
    }
    if (strcmp(path, "/api/downloads") == 0 && !is_post && !is_put) {
        pp_dl_info items[PP_DL_MAX_ITEMS];
        int cnt = pp_dl_list(items, PP_DL_MAX_ITEMS);
        static const char *stn[] = {"queued","active","paused","done","error","canceled"};
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = 0;
        jlen += snprintf(json+jlen, 65536-jlen, "[");
        for (int i = 0; i < cnt && jlen < 64000; i++) {
            pp_dl_info *it = &items[i];
            const char *sn = (it->state >= 0 && it->state <= 5) ? stn[it->state] : "?";
            char lab[160]; int ei = 0;
            for (const char *p = it->label; *p && ei < 150; p++) {
                if (*p == '"' || *p == '\\') lab[ei++] = ' ';
                else lab[ei++] = *p;
            }
            lab[ei] = 0;
            jlen += snprintf(json+jlen, 65536-jlen,
                "%s{\"id\":%d,\"label\":\"%s\",\"state\":\"%s\","
                "\"total\":%ld,\"have\":%ld,\"kbps\":%.1f}",
                i ? "," : "", it->id, lab, sn, it->total, it->have, (double)it->kbps);
        }
        jlen += snprintf(json+jlen, 65536-jlen, "]");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* v101.98: gestione cronologia download.
     * POST /api/downloads/remove?id=N     -> rimuove voce (solo done/error/canceled, file NON toccato)
     * POST /api/downloads/clear_finished  -> svuota voci concluse (file NON toccati)
     * POST /api/downloads/cancel?id=N     -> ferma download attivo ed elimina il file parziale */
    if (strncmp(path, "/api/downloads/", 15) == 0 && is_post && body) {
        const char *op = path + 15;
        extern void pp_dl_remove(int);
        extern void pp_dl_cancel(int);
        extern void pp_dl_clear_finished(void);
        if (strcmp(op, "clear_finished") == 0) {
            pp_dl_clear_finished();
            reply(fd, "200 OK", "application/json", "{\"ok\":true}"); goto cleanup;
        }
        char ib[16] = {0};
        query_param(body, "id", ib, sizeof(ib));
        int id = atoi(ib);
        if (strcmp(op, "remove") == 0) {
            pp_dl_remove(id);
            reply(fd, "200 OK", "application/json", "{\"ok\":true}"); goto cleanup;
        }
        if (strcmp(op, "cancel") == 0) {
            pp_dl_cancel(id);
            reply(fd, "200 OK", "application/json", "{\"ok\":true}"); goto cleanup;
        }
        reply(fd, "404 Not Found", "text/plain", "unknown downloads op\n"); goto cleanup;
    }

    /* ---- b231b: cataloghi giochi da FILE emu_catalog_<key>.json ---- */
    if (strcmp(path, "/api/catalogs") == 0 && !is_post) {
        char cjson[65536]; size_t cjl = 0;
        cjl += snprintf(cjson+cjl, sizeof(cjson)-cjl, "{\"items\":[");
        int cfirst = 1;
        static const char *cdirs[2] = { "/mnt/usb0/emu-catalog", "/data/ps_play/emu-catalog" };
        for (int cdi = 0; cdi < 2; cdi++) {
            DIR *cdd = opendir(cdirs[cdi]); if (!cdd) continue;
            struct dirent *cde;
            while ((cde = readdir(cdd))) {
                if (strncmp(cde->d_name, "emu_catalog_", 12)) continue;
                size_t cnl = strlen(cde->d_name);
                if (cnl < 6 || strcmp(cde->d_name + cnl - 5, ".json")) continue;
                char ckey[64]; size_t ckl = cnl - 5 - 12;
                if (!ckl || ckl >= sizeof(ckey)) continue;
                memcpy(ckey, cde->d_name + 12, ckl); ckey[ckl] = 0;
                int cok = 1; for (const char *cp = ckey; *cp; cp++) { char c = *cp; if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-')) { cok = 0; break; } }
                if (!cok) continue;
                char cfull[512]; snprintf(cfull, sizeof(cfull), "%s/%s", cdirs[cdi], cde->d_name);
                struct stat cfst; long cbytes = 0; int ccount = 0;
                if (!stat(cfull, &cfst) && cfst.st_size > 0 && cfst.st_size < 96*1024*1024) {
                    cbytes = (long)cfst.st_size;
                    FILE *cfc = fopen(cfull, "rb");
                    if (cfc) { char *cbuf = malloc((size_t)cbytes + 1); if (cbuf) { if (fread(cbuf,1,(size_t)cbytes,cfc)==(size_t)cbytes){ cbuf[cbytes]=0; const char *cq=cbuf; while((cq=strstr(cq,"\"title\""))){ccount++;cq+=7;} } free(cbuf);} fclose(cfc); }
                }
                cjl += snprintf(cjson+cjl, sizeof(cjson)-cjl, "%s{\"key\":\"%s\",\"bytes\":%ld,\"count\":%d}",
                    cfirst?"":",", ckey, cbytes, ccount);
                cfirst = 0;
                if (cjl > sizeof(cjson) - 1024) break;
            }
            closedir(cdd);
        }
        cjl += snprintf(cjson+cjl, sizeof(cjson)-cjl, "]}");
        reply(fd, "200 OK", "application/json", cjson);
        goto cleanup;
    }
    if (strcmp(path, "/api/catalog") == 0 && !is_post) {
        char ckey[80] = {0};
        if (!query_param(query, "f", ckey, sizeof(ckey)) || !ckey[0]) { reply(fd, "403 Forbidden", "text/plain", "bad key\n"); goto cleanup; }
        for (const char *cp = ckey; *cp; cp++) { char c = *cp; if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-')) { reply(fd, "403 Forbidden", "text/plain", "bad key\n"); goto cleanup; } }
        static const char *cdirs2[2] = { "/mnt/usb0/emu-catalog", "/data/ps_play/emu-catalog" };
        int csent = 0;
        for (int cdi = 0; cdi < 2 && !csent; cdi++) {
            char cfull[512]; snprintf(cfull, sizeof(cfull), "%s/emu_catalog_%s.json", cdirs2[cdi], ckey);
            struct stat cfst; if (stat(cfull, &cfst) || cfst.st_size <= 0 || cfst.st_size > 48*1024*1024) continue;
            FILE *cfc = fopen(cfull, "rb"); if (!cfc) continue;
            char *cbuf = malloc((size_t)cfst.st_size + 1);
            if (!cbuf) { fclose(cfc); continue; }
            size_t crd = fread(cbuf, 1, (size_t)cfst.st_size, cfc); fclose(cfc);
            cbuf[crd] = 0;
            reply(fd, "200 OK", "application/json", cbuf);
            free(cbuf);
            csent = 1;
        }
        if (!csent) reply(fd, "404 Not Found", "text/plain", "catalog not found (put emu_catalog_<name>.json in /mnt/usb0/emu-catalog or /data/ps_play/emu-catalog)\n");
        goto cleanup;
    }

    /* ---- b231c: game download — queue diretto o risoluzione via Internet Archive ---- */
    if (strcmp(path, "/api/gamedl") == 0 && !is_post) {
        char gkey[80]={0}, gidx[16]={0};
        if (!query_param(query,"f",gkey,sizeof(gkey)) || !query_param(query,"i",gidx,sizeof(gidx))) { reply(fd,"400 Bad Request","text/plain","params f,i required\n"); goto cleanup; }
        for (const char *cp=gkey; *cp; cp++){char c=*cp; if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-')){reply(fd,"403 Forbidden","text/plain","bad key\n");goto cleanup;}}
        int gi = atoi(gidx); if (gi < 0) gi = 0;
        static const char *gdirs[2]={"/mnt/usb0/emu-catalog","/data/ps_play/emu-catalog"};
        char *gbuf=NULL; long gsz=0;
        for (int d=0; d<2 && !gbuf; d++){
            char gfull[512]; snprintf(gfull,sizeof(gfull),"%s/emu_catalog_%s.json",gdirs[d],gkey);
            struct stat gst; if (stat(gfull,&gst)||gst.st_size<=0||gst.st_size>48*1024*1024) continue;
            FILE *gf=fopen(gfull,"rb"); if(!gf) continue; gsz=gst.st_size;
            gbuf=malloc((size_t)gsz+1);
            if(!gbuf){fclose(gf);reply(fd,"500 Internal Server Error","text/plain","oom\n");goto cleanup;}
            if(fread(gbuf,1,(size_t)gsz,gf)!=(size_t)gsz){free(gbuf);gbuf=NULL;fclose(gf);continue;}
            fclose(gf); gbuf[gsz]=0;
        }
        if (!gbuf) { reply(fd,"404 Not Found","text/plain","catalog not found\n"); goto cleanup; }
        /* v101.97: parsing per-entry. Prima "title" e "romFile" erano cercati
         * con DUE walk indipendenti di strstr: se una voce non aveva romFile
         * gli indici si disallineavano -> download col titolo/file sbagliato.
         * Ora si isola l'entry gi-esima e romFile si cerca SOLO li' dentro. */
        const char *tstart=NULL; long tlen=0; char grom[512]={0};
        const char *p=gbuf;
        for (int k=0;k<=gi;k++){
            p=strstr(p,"\"title\""); if(!p)break;
            const char *ts=strchr(p,':'); if(!ts)break; ts++;
            while(*ts==' '||*ts=='\"')ts++;
            const char *te=strchr(ts,'\"'); if(!te)break;
            if(k==gi){
                tstart=ts;tlen=te-ts;
                const char *next=strstr(te,"\"title\"");
                const char *rf=strstr(te,"\"romFile\"");
                if(rf && (!next || rf<next)){
                    const char *rs=strchr(rf,':');
                    if(rs){ rs++; while(*rs==' '||*rs=='\"')rs++;
                        const char *re=strchr(rs,'\"');
                        if(re){ long rl=re-rs; if(rl>511)rl=511; memcpy(grom,rs,rl); grom[rl]=0; } }
                }
                break;
            }
            p=te;
        }
        char gtitle[300]={0}; if(tstart){ long l=tlen<299?tlen:299; memcpy(gtitle,tstart,l); gtitle[l]=0; }
        free(gbuf);
        if (!gtitle[0]) { reply(fd,"404 Not Found","text/plain","entry not found\n"); goto cleanup; }
        if (!strncmp(grom,"http",4)) {
            char gdest[300]; snprintf(gdest,sizeof(gdest),"/data/ps_play/roms/%s",gkey); mkdir(gdest,0777);
            /* v101.97: resolve_page=1 — se romFile punta a una pagina di
             * hosting protetta (cloudflare/js-wall), il motore download la
             * risolve ON-CONSOLE all'avvio invece di salvare l'HTML. */
            pp_dl_add_ex(grom,gdest,NULL,gtitle,grom,1);
            char gj[700]; snprintf(gj,sizeof(gj),"{\"status\":\"queued\",\"via\":\"direct\",\"title\":\"%s\"}",gtitle);
            reply(fd,"200 OK","application/json",gj); goto cleanup;
        }
        {   /* Internet Archive: advancedsearch -> metadata -> file esatto o prima estensione nota */
            char aq[700]; int ap=0;
            strcpy(aq,"https://archive.org/advancedsearch.php?q="); ap=(int)strlen(aq);
            for (const char *c=gtitle; *c && ap<520; c++){ unsigned char ch=(unsigned char)*c;
                if((ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')) aq[ap++]=(char)ch;
                else if(ch==' ') aq[ap++]='+';
                else ap+=snprintf(aq+ap,sizeof(aq)-ap,"%%%02X",ch); }
            snprintf(aq+ap,sizeof(aq)-ap,"&fl[]identifier&rows=5&output=json");
            char *ab=NULL; size_t al=0; char act[64];
            if (pp_fetch(aq,&ab,&al,act,sizeof(act))==PP_RES_OK && ab) {
                const char *idp=strstr(ab,"\"identifier\":\"");
                if (idp){
                    idp+=14; const char *ide=strchr(idp,'\"');
                    if (ide){
                        char iid[128]={0}; long il=ide-idp; if(il>127)il=127; memcpy(iid,idp,il); iid[il]=0;
                        char mu[320]; snprintf(mu,sizeof(mu),"https://archive.org/metadata/%s",iid);
                        char *mb=NULL; size_t ml=0;
                        pp_res_t mr = pp_fetch(mu,&mb,&ml,act,sizeof(act));
                        if (mr==PP_RES_OK && mb){
                            char furl[900]; furl[0]=0;
                            if (grom[0] && strstr(mb,grom)) snprintf(furl,sizeof(furl),"https://archive.org/download/%s/%s",iid,grom);
                            else {
                                static const char *exs[]={".chd",".7z",".zip",".iso",".bin",".cue",".pkg",0};
                                for (int e=0; exs[e] && !furl[0]; e++){
                                    const char *s=mb;
                                    while((s=strstr(s,"\"name\":\""))){
                                        s+=8; const char *se=strchr(s,'\"'); if(!se)break;
                                        long sl=se-s; if(sl>0&&sl<400){ char nm[400]; memcpy(nm,s,sl); nm[sl]=0;
                                            const char *dot=strrchr(nm,'.'); if(dot&&!strcasecmp(dot,exs[e])){ snprintf(furl,sizeof(furl),"https://archive.org/download/%s/%s",iid,nm); break; } }
                                        s=se;
                                    }
                                }
                            }
                            free(mb);
                            if (furl[0]){
                                char gdest[300]; snprintf(gdest,sizeof(gdest),"/data/ps_play/roms/%s",gkey); mkdir(gdest,0777);
                                pp_dl_add(furl,gdest,gtitle);
                                char gj[900]; snprintf(gj,sizeof(gj),"{\"status\":\"queued\",\"via\":\"archive.org\",\"item\":\"%s\",\"title\":\"%s\"}",iid,gtitle);
                                reply(fd,"200 OK","application/json",gj); free(ab); goto cleanup;
                            }
                        }
                        free(ab);
                        reply(fd,"200 OK","application/json","{\"status\":\"nolink\",\"msg\":\"no downloadable file found in the archive.org item\"}");
                        goto cleanup;
                    }
                }
                free(ab);
            }
        }
        reply(fd,"200 OK","application/json","{\"status\":\"nolink\",\"msg\":\"not found on archive.org — copy your own dump to /data/ps_play/roms\"}");
        goto cleanup;
    }

    /* ---- b231d: recent media, payload store, klog, sys info ---- */
    if (strcmp(path, "/api/recent") == 0 && !is_post) {
        extern int pp_recent_count(void);
        extern const char *pp_recent_path(int i);
        char rjson[8192]; size_t rjl = 0;
        rjl += snprintf(rjson+rjl, sizeof(rjson)-rjl, "{\"items\":[");
        int rc = pp_recent_count(); if (rc > 16) rc = 16;
        int rfirst = 1;
        for (int ri = 0; ri < rc; ri++) {
            const char *rp = pp_recent_path(ri); if (!rp || !rp[0]) continue;
            const char *rn = strrchr(rp, '/'); rn = rn ? rn + 1 : rp;
            rjl += snprintf(rjson+rjl, sizeof(rjson)-rjl, "%s{\"name\":\"%s\",\"path\":\"%s\"}",
                rfirst?"":",", rn, rp);
            rfirst = 0;
            if (rjl > sizeof(rjson) - 512) break;
        }
        rjl += snprintf(rjson+rjl, sizeof(rjson)-rjl, "]}");
        reply(fd, "200 OK", "application/json", rjson);
        goto cleanup;
    }
    if (strcmp(path, "/api/payload_store") == 0 && !is_post) {
        /* v101.117: catalogo completo (fino a 160 voci) con versione,
         * categoria, stato installazione e flag aggiornamento disponibile */
        extern int pm_store_count(void);
        extern const char *pm_store_name(int i);
        extern const char *pm_store_url(int i);
        extern const char *pm_store_ver(int i);
        extern const char *pm_store_cat_pub(int i);
        extern const char *pm_store_file_pub(int i);
        extern int pm_store_installed(int i);
        extern int pm_store_update_avail(int i);
        char *sjson = (char *)malloc(131072);
        if (!sjson) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        size_t sjl = 0;
        sjl += snprintf(sjson+sjl, 131072-sjl, "{\"items\":[");
        int sc2 = pm_store_count(); if (sc2 > 160) sc2 = 160;
        int sfirst = 1;
        for (int si = 0; si < sc2; si++) {
            const char *sn2 = pm_store_name(si); const char *su = pm_store_url(si);
            if (!sn2 || !su) continue;
            char en[192], ef[320], ev[80], ec[128];
            json_escape(sn2, en, sizeof(en));
            json_escape(pm_store_file_pub(si), ef, sizeof(ef));
            json_escape(pm_store_ver(si), ev, sizeof(ev));
            json_escape(pm_store_cat_pub(si), ec, sizeof(ec));
            sjl += snprintf(sjson+sjl, 131072-sjl,
                "%s{\"idx\":%d,\"name\":\"%s\",\"url\":\"%s\",\"file\":\"%s\",\"ver\":\"%s\",\"cat\":\"%s\",\"installed\":%d,\"update\":%d}",
                sfirst?"":",", si, en, su, ef, ev, ec,
                pm_store_installed(si) ? 1 : 0,
                pm_store_update_avail(si) ? 1 : 0);
            sfirst = 0;
            if (sjl > 131072 - 1024) break;
        }
        sjl += snprintf(sjson+sjl, 131072-sjl, "]}");
        reply(fd, "200 OK", "application/json", sjson);
        free(sjson);
        goto cleanup;
    }
    /* v101.117: quanti aggiornamenti payload disponibili (badge WebUI) */
    if (strcmp(path, "/api/payload_updates") == 0 && !is_post) {
        extern int pm_store_updates_count(void);
        char uj[64];
        snprintf(uj, sizeof(uj), "{\"updates\":%d}", pm_store_updates_count());
        reply(fd, "200 OK", "application/json", uj);
        goto cleanup;
    }
    /* v101.98: /api/logs — logcat per pagina.
     * GET /api/logs          -> ["downloads","webui",...]
     * GET /api/logs?p=<page> -> ultime 64KB del log di quella pagina */
    /* v8.10: all logs as one .tar archive (ustar), for the "Send logs to phone" QR */
    if (strcmp(path, "/logs.tar") == 0 && !is_post) {
        const char *ldir = "/data/ps_play/logs";
        char names[64][96];
        long long sizes[64];
        int nf = 0;
        long long total = 1024; /* two empty blocks at the end */
        DIR *d = opendir(ldir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL && nf < 64) {
                if (e->d_name[0] == '.' || strlen(e->d_name) > 90) continue;
                char fp[256];
                snprintf(fp, sizeof(fp), "%s/%s", ldir, e->d_name);
                struct stat st;
                if (stat(fp, &st) != 0 || !S_ISREG(st.st_mode)) continue;
                snprintf(names[nf], sizeof(names[nf]), "%s", e->d_name);
                sizes[nf] = (long long)st.st_size;
                total += 512 + ((sizes[nf] + 511) / 512) * 512;
                nf++;
            }
            closedir(d);
        }
        char head[256];
        snprintf(head, sizeof(head),
                 "HTTP/1.0 200 OK\r\nContent-Type: application/x-tar\r\nContent-Length: %lld\r\n"
                 "Content-Disposition: attachment; filename=\"psplay-logs.tar\"\r\nConnection: close\r\n\r\n", total);
        send_all(fd, head, strlen(head));
        char *blk = (char *)malloc(262144);
        for (int i = 0; blk && i < nf; i++) {
            char h[512];
            memset(h, 0, sizeof(h));
            snprintf(h, 100, "psplay-logs/%s", names[i]);
            snprintf(h + 100, 8, "%07o", 0644);
            snprintf(h + 108, 8, "%07o", 0);
            snprintf(h + 116, 8, "%07o", 0);
            snprintf(h + 124, 12, "%011llo", sizes[i]);
            snprintf(h + 136, 12, "%011llo", (long long)time(NULL));
            memset(h + 148, ' ', 8);
            h[156] = '0';
            memcpy(h + 257, "ustar", 5);
            memcpy(h + 263, "00", 2);
            unsigned sum = 0;
            for (int k = 0; k < 512; k++) sum += (unsigned char)h[k];
            snprintf(h + 148, 8, "%06o", sum);
            h[155] = ' ';
            send_all(fd, h, 512);
            char fp[256];
            snprintf(fp, sizeof(fp), "%s/%s", ldir, names[i]);
            long long sent = 0;
            FILE *f = fopen(fp, "rb");
            while (f && sent < sizes[i]) {
                size_t want = (size_t)((sizes[i] - sent) < 262144 ? (sizes[i] - sent) : 262144);
                size_t r = fread(blk, 1, want, f);
                if (r == 0) break;
                send_all(fd, blk, r);
                sent += (long long)r;
            }
            if (f) fclose(f);
            if (sent < sizes[i]) { /* the file shrank: keep the archive consistent */
                memset(blk, 0, 262144);
                while (sent < sizes[i]) {
                    size_t z = (size_t)((sizes[i] - sent) < 262144 ? (sizes[i] - sent) : 262144);
                    send_all(fd, blk, z);
                    sent += (long long)z;
                }
            }
            const long long pad = ((sizes[i] + 511) / 512) * 512 - sizes[i];
            if (pad > 0) { memset(blk, 0, (size_t)pad); send_all(fd, blk, (size_t)pad); }
        }
        if (blk) { memset(blk, 0, 1024); send_all(fd, blk, 1024); free(blk); }
        goto cleanup;
    }
    if (strcmp(path, "/api/logs") == 0 && !is_post) {
        char pb[64] = {0};
        if (query) query_param(query, "p", pb, sizeof(pb));
        if (!pb[0]) {
            DIR *d = opendir("/data/ps_play/logs");
            char *json = (char *)malloc(16384);
            if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
            int jl = snprintf(json, 16384, "[");
            int first = 1;
            if (d) {
                struct dirent *e;
                while ((e = readdir(d)) != NULL && jl < 15000) {
                    size_t nl = strlen(e->d_name);
                    if (nl < 5 || strcmp(e->d_name + nl - 4, ".log")) continue;
                    char nm[64]; size_t cl = nl - 4; if (cl > 60) cl = 60;
                    memcpy(nm, e->d_name, cl); nm[cl] = 0;
                    jl += snprintf(json + jl, 16384 - jl, "%s\"%s\"", first ? "" : ",", nm);
                    first = 0;
                }
                closedir(d);
            }
            jl += snprintf(json + jl, 16384 - jl, "]");
            reply(fd, "200 OK", "application/json", json);
            free(json);
            goto cleanup;
        }
        /* solo nome semplice: niente path traversal */
        int ok = 1;
        for (const char *p = pb; *p; p++)
            if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') { ok = 0; break; }
        if (!ok) { reply(fd, "403 Forbidden", "text/plain", "bad page\n"); goto cleanup; }
        char lp[300];
        snprintf(lp, sizeof lp, "/data/ps_play/logs/%s.log", pb);
        struct stat st;
        if (stat(lp, &st) != 0 || st.st_size <= 0) {
            reply(fd, "200 OK", "text/plain", "(log vuoto)\n"); goto cleanup;
        }
        char kbs[16] = {0};   /* b100: ?kb=N reads the last N KB (up to 4 MB) - whole logs without the pplogd payload */
        if (query) query_param(query, "kb", kbs, sizeof(kbs));
        long want = 65536;
        if (kbs[0]) { const long k = atol(kbs); if (k > 64) want = (k > 4096 ? 4096L : k) * 1024L; }
        long off = st.st_size > want ? st.st_size - want : 0;
        FILE *lf = fopen(lp, "rb");
        if (!lf) { reply(fd, "404 Not Found", "text/plain", "open fail\n"); goto cleanup; }
        fseek(lf, off, SEEK_SET);
        char *lb = (char *)malloc((size_t)want + 1);
        if (!lb) { fclose(lf); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        size_t lrd = fread(lb, 1, (size_t)want, lf);
        fclose(lf);
        lb[lrd] = 0;
        reply(fd, "200 OK", "text/plain; charset=utf-8", lb);
        free(lb);
        goto cleanup;
    }

    if (strcmp(path, "/api/klog") == 0 && !is_post) {
        static const char *kl[4] = { "/data/ps_play/logs/psplay.log", "/data/ps_play/psplay.log", "/data/ps_play/klog.txt", "/tmp/psplay_klog.txt" };
        int ksent = 0;
        for (int ki = 0; ki < 4 && !ksent; ki++) {
            struct stat kst; if (stat(kl[ki], &kst) || kst.st_size <= 0) continue;
            long koff = kst.st_size > 65536 ? kst.st_size - 65536 : 0;
            FILE *kf = fopen(kl[ki], "rb"); if (!kf) continue;
            fseek(kf, koff, SEEK_SET);
            char *kb = malloc(65537); if (!kb) { fclose(kf); continue; }
            size_t krd = fread(kb, 1, 65536, kf); fclose(kf); kb[krd] = 0;
            reply(fd, "200 OK", "text/plain", kb);
            free(kb);
            ksent = 1;
        }
        if (!ksent) reply(fd, "404 Not Found", "text/plain", "no log file found (enable logging in the app)\n");
        goto cleanup;
    }
    if (strcmp(path, "/api/sys") == 0 && !is_post) {
        reply(fd, "200 OK", "application/json", "{\"app\":\"PS PLAY 3.0 v100.96-b231\",\"model\":\"PS5\",\"target_fw\":\"4.00+\",\"exploit\":\"umtx\"}");
        goto cleanup;
    }

    /* v101.98: /api/sysinfo — usato dalla WebUI per mostrare l'IP console */
    if ((strcmp(path, "/api/procs") == 0 && !is_post) || strcmp(path, "/api/procs/kill") == 0) {
        /* v1.005 b38: running processes / payloads for the panel, and stopping one - through bckscan (PROCS / KILL), the
         * elevated service: the app's own sysctl sees only itself. Not running -> 503 and the app starts it. */
        const int kill_req = strcmp(path, "/api/procs/kill") == 0;
        char cmd[64] = "PROCS\n";
        if (kill_req)
        {
            char pid[16] = "", sig[8] = "15";
            query_param(body ? body : "", "pid", pid, sizeof pid);
            if (!pid[0]) query_param(query ? query : "", "pid", pid, sizeof pid);
            query_param(body ? body : "", "sig", sig, sizeof sig);
            if (atoi(pid) <= 1) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"err\":\"pid\"}"); goto cleanup; }
            snprintf(cmd, sizeof cmd, "KILL %d %d\n", atoi(pid), atoi(sig) == 9 ? 9 : 15);
        }
        int s = socket(AF_INET, SOCK_STREAM, 0);
        char *buf = (char *)malloc(65536); size_t got = 0; int ok = 0;
        if (s >= 0 && buf)
        {
            struct sockaddr_in a; memset(&a, 0, sizeof a);
            a.sin_family = AF_INET; a.sin_port = htons(9022); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            struct timeval tv = {2, 0};
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && send(s, cmd, strlen(cmd), 0) == (ssize_t)strlen(cmd))
            {
                ssize_t r;
                while (got < 65535 && (r = recv(s, buf + got, 65535 - got, 0)) > 0) got += (size_t)r;
                ok = got > 0;
            }
        }
        if (s >= 0) close(s);
        if (!ok) { g_webui_want_bckscan = 1; free(buf); reply(fd, "503 Service Unavailable", "application/json", "{\"ok\":false,\"err\":\"bckscan\"}"); goto cleanup; }
        buf[got] = 0;
        if (kill_req)
        {
            char jb[160];
            snprintf(jb, sizeof jb, "{\"ok\":%s,\"reply\":\"%.60s\"}", strncmp(buf, "OK", 2) == 0 ? "true" : "false", strtok(buf, "\r\n") ? buf : "");
            free(buf);
            reply(fd, "200 OK", "application/json", jb);
            goto cleanup;
        }
        /* "pid ppid name" lines, then END -> [{"pid","ppid","name"}] */
        char *js = (char *)malloc(got * 2 + 64); size_t k = 0;
        if (!js) { free(buf); reply(fd, "500 Internal Server Error", "application/json", "{\"ok\":false}"); goto cleanup; }
        js[k++] = '[';
        for (char *ln = strtok(buf, "\n"); ln; ln = strtok(NULL, "\n"))
        {
            int pid = 0, ppid = 0; char nm[40] = "";
            if (sscanf(ln, "%d %d %39s", &pid, &ppid, nm) != 3 || pid <= 0) continue;
            for (char *c = nm; *c; ++c) if (*c == '"' || *c == '\\') *c = '_';
            k += (size_t)snprintf(js + k, got * 2 + 64 - k, "%s{\"pid\":%d,\"ppid\":%d,\"name\":\"%s\"}", js[k - 1] == '[' ? "" : ",", pid, ppid, nm);
        }
        js[k++] = ']'; js[k] = 0;
        reply(fd, "200 OK", "application/json", js);
        free(js); free(buf);
        goto cleanup;
    }
    if (strcmp(path, "/api/status") == 0 && !is_post) { /* v1.005 b38: live console numbers for the new panel (/panel) */
        /* from bckscan's INFO (elevated payload: CPU/SoC temperature, CPU MHz, model, firmware, RAM, uptime, /user free).
         * Not running -> "info":null and the app starts it in the background (g_webui_want_bckscan). */
        char ip[64] = {0}, info[1800] = "null";
        pp_webui_local_ip(ip, sizeof(ip));
        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s >= 0)
        {
            struct sockaddr_in a; memset(&a, 0, sizeof a);
            a.sin_family = AF_INET; a.sin_port = htons(9022); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            struct timeval tv = {1, 500000};
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && send(s, "INFO\n", 5, 0) == 5)
            {
                char buf[1800]; size_t got = 0; ssize_t r;
                while (got < sizeof buf - 1 && (r = recv(s, buf + got, sizeof buf - 1 - got, 0)) > 0) got += (size_t)r;
                buf[got] = 0;
                while (got && (buf[got - 1] == '\n' || buf[got - 1] == '\r')) buf[--got] = 0;
                if (got && buf[0] == '{') snprintf(info, sizeof info, "%s", buf);
            }
            close(s);
        }
        if (info[0] == 'n') g_webui_want_bckscan = 1;
        char jb[2000];
        snprintf(jb, sizeof jb, "{\"psplay\":true,\"ip\":\"%s\",\"port\":%d,\"info\":%s}", ip[0] ? ip : pp_webui_ip, PP_WEBUI_PORT, info);
        reply(fd, "200 OK", "application/json", jb);
        goto cleanup;
    }
    if (strcmp(path, "/api/sysinfo") == 0 && !is_post) {
        char ip[64] = {0};
        pp_webui_local_ip(ip, sizeof(ip));
        char jb[512];
        snprintf(jb, sizeof jb,
            "{\"app\":\"PS PLAY 3.0\",\"model\":\"PS5\",\"ip\":\"%s\",\"port\":%d}",
            ip[0] ? ip : pp_webui_ip, PP_WEBUI_PORT);
        reply(fd, "200 OK", "application/json", jb);
        goto cleanup;
    }

    /* v101.98: /api/dlna_scan — avvia riscoperta server DLNA sulla console */
    if (strcmp(path, "/api/dlna_scan") == 0) {
        pp_webui_push_cmd(PP_WEBUI_CMD_DLNA_SCAN, "");
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }

    /* v101.98: /api/config — key-value store WebUI (accent colore ecc.)
     * GET -> oggetto JSON; POST k=<chiave>&v=<valore>. Persistente in
     * /data/ps_play/config/webui_config.txt (una riga k=v). */
    if (strcmp(path, "/api/config") == 0) {
        const char *cfgp = PS_PLAY_CFG "/webui_config.txt";
        if (is_post && body) {
            char k[64] = {0}, v[256] = {0};
            query_param(body, "k", k, sizeof(k));
            query_param(body, "v", v, sizeof(v));
            /* solo chiavi semplici alfanumeriche/_- */
            int kok = k[0] != 0;
            for (const char *p = k; *p; p++)
                if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') { kok = 0; break; }
            if (!kok) { reply(fd, "400 Bad Request", "text/plain", "bad key\n"); goto cleanup; }
            /* riscrivi il file sostituendo/aggiungendo la chiave */
            mkdir(PS_PLAY_CFG, 0777);
            FILE *in = fopen(cfgp, "r");
            FILE *out = fopen("/tmp/pp_webui_cfg.tmp", "w");
            if (!out) { if (in) fclose(in); reply(fd, "500 Error", "text/plain", "write fail\n"); goto cleanup; }
            int done = 0;
            if (in) {
                char line[400];
                while (fgets(line, sizeof line, in)) {
                    if (strncmp(line, k, strlen(k)) == 0 && line[strlen(k)] == '=') {
                        if (!done) { fprintf(out, "%s=%s\n", k, v); done = 1; }
                        continue;
                    }
                    fputs(line, out);
                }
                fclose(in);
            }
            if (!done) fprintf(out, "%s=%s\n", k, v);
            fclose(out);
            rename("/tmp/pp_webui_cfg.tmp", cfgp);
            /* v101.99: applica subito le chiavi runtime note */
            if (strcmp(k, "sponsorblock") == 0)
                g_sb_enabled = (v[0] == '1' || v[0] == 'o' || v[0] == 'O');
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
            goto cleanup;
        }
        /* GET: serializza in JSON */
        char *json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jl = snprintf(json, 65536, "{");
        FILE *f = fopen(cfgp, "r");
        int first = 1;
        if (f) {
            char line[400];
            while (fgets(line, sizeof line, f) && jl < 64000) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = 0;
                char *vv = eq + 1;
                size_t vl = strlen(vv);
                while (vl && (vv[vl-1] == '\n' || vv[vl-1] == '\r')) vv[--vl] = 0;
                /* escape minimo */
                char ke[80], ve[300]; int ki = 0, vi = 0;
                for (const char *p = line; *p && ki < 78; p++)
                    if (*p != '"' && *p != '\\' && *p != '\n' && *p != '\r') ke[ki++] = *p;
                ke[ki] = 0;
                for (const char *p = vv; *p && vi < 296; p++)
                    if (*p != '"' && *p != '\\') ve[vi++] = *p;
                ve[vi] = 0;
                if (!ke[0]) continue;
                jl += snprintf(json + jl, 65536 - jl, "%s\"%s\":\"%s\"",
                               first ? "" : ",", ke, ve);
                first = 0;
            }
            fclose(f);
        }
        jl += snprintf(json + jl, 65536 - jl, "}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* v101.98: /api/resolve_done?key=&url= — analisi post-bypass.
     * Dopo che l'utente ha superato challenge/captcha nel browser, la WebUI
     * richiama questa con l'URL pagina: riprova il resolver; se fallisce,
     * scarica la pagina ed estrae i link file (status=links). */
    if (strcmp(path, "/api/resolve_done") == 0 && !is_post) {
        char u[1600] = {0};
        if (query) query_param(query, "url", u, sizeof(u));
        if (!u[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
        /* 1) se il cfproxy ha catturato l'URL file finale, e' il risultato */
        const char *cap = pp_cfproxy_captured_url();
        if (cap && pp_cfproxy_state() == PP_CFP_DONE) {
            char jb[2400];
            snprintf(jb, sizeof jb, "{\"status\":\"ok\",\"direct\":\"%s\"}", cap);
            reply(fd, "200 OK", "application/json", jb);
            goto cleanup;
        }
        extern pp_res_t pp_resolve(const char*, char*, size_t, char*, size_t);
        char direct[2048] = {0}, rerr[160] = {0};
        pp_res_t rr = pp_resolve(u, direct, sizeof(direct), rerr, sizeof(rerr));
        if (rr == PP_RES_OK && direct[0]) {
            char jb[2400];
            snprintf(jb, sizeof jb, "{\"status\":\"ok\",\"direct\":\"%s\"}", direct);
            reply(fd, "200 OK", "application/json", jb);
            goto cleanup;
        }
        /* fallback: fetch pagina + estrazione link file */
        extern pp_res_t pp_fetch(const char*, char**, size_t*, char*, size_t);
        extern void pp_http_resolve_url(const char*, const char*, char*, size_t);
        char *pg = NULL; size_t pgl = 0; char ct[128] = {0};
        pp_res_t fr = pp_fetch(u, &pg, &pgl, ct, sizeof(ct));
        if (fr != PP_RES_OK || !pg) {
            reply(fd, "200 OK", "application/json", "{\"status\":\"error\"}");
            goto cleanup;
        }
        /* estrai href/src che puntano a file noti */
        static const char *fext[] = { ".zip", ".rar", ".7z", ".pkg", ".mp4",
            ".mkv", ".iso", ".bin", ".mp3", ".flac", NULL };
        char *lj = (char *)malloc(262144);
        if (!lj) { free(pg); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int ll = snprintf(lj, 262144, "{\"status\":\"links\",\"items\":[");
        int lf = 0;
        const char *p = pg;
        while (*p && ll < 250000) {
            const char *h = strcasestr(p, "href=\"");
            int adv = 6;
            if (!h) { h = strcasestr(p, "src=\""); adv = 5; }
            if (!h) break;
            h += adv;
            const char *e = strchr(h, '"');
            if (!e) break;
            size_t ul2 = (size_t)(e - h);
            if (ul2 > 8 && ul2 < 1900) {
                for (int ei = 0; fext[ei]; ei++) {
                    if (strcasestr(h, fext[ei])) {
                        char absu[2000];
                        pp_http_resolve_url(u, h, absu, sizeof(absu));
                        char esc[2100]; int xi = 0;
                        for (const char *xp = absu; *xp && xi < 2090; xp++)
                            if (*xp != '"' && *xp != '\\') esc[xi++] = *xp;
                        esc[xi] = 0;
                        ll += snprintf(lj + ll, 262144 - ll, "%s\"%s\"", lf ? "," : "", esc);
                        lf++;
                        break;
                    }
                }
            }
            p = e + 1;
        }
        ll += snprintf(lj + ll, 262144 - ll, "]}");
        free(pg);
        if (!lf) {
            reply(fd, "200 OK", "application/json", "{\"status\":\"empty\"}");
        } else {
            reply(fd, "200 OK", "application/json", lj);
        }
        free(lj);
        goto cleanup;
    }

    /* ---- FTP-like file manager: esplora il filesystem della console ---- */
    if (strcmp(path, "/api/fs") == 0 && !is_post && !is_put) {
        char dp[600] = {0};
        if (!query_param(query, "path", dp, sizeof(dp)) || !dp[0])
            snprintf(dp, sizeof(dp), "/data");
        if (dp[0] != '/') { reply(fd, "403 Forbidden", "text/plain", "absolute path only\n"); goto cleanup; }
        /* niente ".." per uscire */
        if (strstr(dp, "..")) { reply(fd, "403 Forbidden", "text/plain", "no ..\n"); goto cleanup; }
        DIR *d = opendir(dp);
        if (!d) { reply(fd, "404 Not Found", "text/plain", "cannot open dir\n"); goto cleanup; }
        struct pl_entry *ents = malloc(sizeof(struct pl_entry) * 1024);
        if (!ents) { closedir(d); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int ec = 0;
        struct dirent *e;
        while ((e = readdir(d)) != NULL && ec < 1024) {
            if (e->d_name[0] == '.') continue;
            snprintf(ents[ec].path, sizeof(ents[ec].path), "%s/%s", dp, e->d_name);
            /* v101.109: d_type su Orbis arriva spesso come DT_UNKNOWN anche
             * per le directory — le cartelle apparivano come file e il file
             * manager non navigava (mostrava solo /data). Rileva con stat(). */
            struct stat est;
            int isdir = (stat(ents[ec].path, &est) == 0) && S_ISDIR(est.st_mode);
            snprintf(ents[ec].name, sizeof(ents[ec].name), "%s%s",
                     e->d_name, isdir ? "/" : "");
            ec++;
        }
        closedir(d);
        qsort(ents, ec, sizeof(ents[0]), pl_sort_cmp);
        char *json = (char *)malloc(131072);
        if (!json) { free(ents); reply(fd, "500 Error", "text/plain", "oom\n"); goto cleanup; }
        int jlen = 0;
        jlen += snprintf(json+jlen, 131072-jlen, "{\"path\":\"%s\",\"items\":[", dp);
        for (int i = 0; i < ec && jlen < 128000; i++) {
            int isdir = 0;
            size_t nl = strlen(ents[i].name);
            char nm[300];
            snprintf(nm, sizeof(nm), "%s", ents[i].name);
            if (nl > 0 && nm[nl-1] == '/') { isdir = 1; nm[nl-1] = 0; }
            long sz = -1;
            if (!isdir) {
                struct stat st;
                if (stat(ents[i].path, &st) == 0) sz = (long)st.st_size;
            }
            char esc[300]; int eii = 0;
            for (size_t k = 0; nm[k] && eii < 290; k++) {
                if (nm[k] == '"' || nm[k] == '\\') esc[eii++] = ' ';
                else esc[eii++] = nm[k];
            }
            esc[eii] = 0;
            /* v101.112: il frontend (app.js fsLoad) usa it.path per
             * navigazione/selezione/azioni — senza questo campo ogni item
             * aveva path=undefined e il file manager non funzionava. */
            char pesc[700]; int pii = 0;
            for (size_t k = 0; ents[i].path[k] && pii < 690; k++) {
                char c0 = ents[i].path[k];
                pesc[pii++] = (c0 == '"' || c0 == '\\') ? ' ' : c0;
            }
            pesc[pii] = 0;
            jlen += snprintf(json+jlen, 131072-jlen,
                "%s{\"name\":\"%s\",\"path\":\"%s\",\"dir\":%s,\"size\":%ld}",
                i ? "," : "", esc, pesc, isdir ? "true" : "false", sz);
        }
        jlen += snprintf(json+jlen, 131072-jlen, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json); free(ents);
        goto cleanup;
    }

    /* GET /api/fs/get?path= — scarica un file dalla console */
    /* v8.49: SMB shares - list a folder (JSON) and stream a file (with Range) */
    if (strcmp(path, "/api/smb/list") == 0) {
        char su[1024] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "smb://", 6) != 0) {
            reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"err\":\"url\"}"); goto cleanup;
        }
        char *js = (char *)malloc(256 * 1024);
        if (!js) { reply(fd, "500 Error", "application/json", "{\"ok\":false}"); goto cleanup; }
        pp_smb_list(su, js, 256 * 1024);
        reply(fd, "200 OK", "application/json", js);
        free(js);
        goto cleanup;
    }
    if (strcmp(path, "/sftp") == 0 && !is_post && !is_put) { /* v8.53: SFTP file with Range */
        char su[1200] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "sftp://", 7) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "url\n"); goto cleanup;
        }
        long long fsz = -1;
        if (pp_sftp_size(su, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "sftp\n"); goto cleanup; }
        char rng[96] = {0};
        long long r0 = 0, r1 = fsz - 1;
        int partial = 0;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                long long a = rng[6] ? atoll(rng + 6) : -1, b = dash[1] ? atoll(dash + 1) : -1;
                if (a < 0 && b > 0) { a = fsz - b; b = fsz - 1; }
                if (b < 0 || b >= fsz) b = fsz - 1;
                if (a >= 0 && a <= b) { r0 = a; r1 = b; partial = 1; }
            }
        }
        char head[512], cr[96] = "";
        if (partial) snprintf(cr, sizeof(cr), "Content-Range: bytes %lld-%lld/%lld\r\n", r0, r1, fsz);
        snprintf(head, sizeof(head),
                 "HTTP/1.1 %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n%s"
                 "Content-Length: %lld\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 partial ? "206 Partial Content" : "200 OK", webui_mime(su), cr, r1 - r0 + 1);
        send_all(fd, head, strlen(head));
        pp_sftp_send(su, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/nfs") == 0 && !is_post && !is_put) { /* v8.52: NFS file with Range */
        char nroot[1024] = {0}, nrel[1024] = {0};
        if (!query || !query_param(query, "root", nroot, sizeof(nroot)) || strncmp(nroot, "nfs://", 6) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "root\n"); goto cleanup;
        }
        query_param(query, "path", nrel, sizeof(nrel));
        long long fsz = -1;
        if (pp_nfs_size(nroot, nrel, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "nfs\n"); goto cleanup; }
        char rng[96] = {0};
        long long r0 = 0, r1 = fsz - 1;
        int partial = 0;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                long long a = rng[6] ? atoll(rng + 6) : -1, b = dash[1] ? atoll(dash + 1) : -1;
                if (a < 0 && b > 0) { a = fsz - b; b = fsz - 1; }
                if (b < 0 || b >= fsz) b = fsz - 1;
                if (a >= 0 && a <= b) { r0 = a; r1 = b; partial = 1; }
            }
        }
        char head[512], cr[96] = "";
        if (partial) snprintf(cr, sizeof(cr), "Content-Range: bytes %lld-%lld/%lld\r\n", r0, r1, fsz);
        snprintf(head, sizeof(head),
                 "HTTP/1.1 %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n%s"
                 "Content-Length: %lld\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 partial ? "206 Partial Content" : "200 OK", webui_mime(nrel), cr, r1 - r0 + 1);
        send_all(fd, head, strlen(head));
        pp_nfs_send(nroot, nrel, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/smb") == 0 && !is_post && !is_put) {
        char su[1024] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "smb://", 6) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "url\n"); goto cleanup;
        }
        long long fsz = -1;
        if (pp_smb_size(su, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "smb\n"); goto cleanup; }
        char rng[96] = {0};
        long long r0 = 0, r1 = fsz - 1;
        int partial = 0;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                long long a = rng[6] ? atoll(rng + 6) : -1, b = dash[1] ? atoll(dash + 1) : -1;
                if (a < 0 && b > 0) { a = fsz - b; b = fsz - 1; }
                if (b < 0 || b >= fsz) b = fsz - 1;
                if (a >= 0 && a <= b) { r0 = a; r1 = b; partial = 1; }
            }
        }
        char head[512];
        snprintf(head, sizeof(head),
                 "HTTP/1.1 %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n%s%s%s"
                 "Content-Length: %lld\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 partial ? "206 Partial Content" : "200 OK", webui_mime(su), partial ? "Content-Range: bytes " : "",
                 "", "", r1 - r0 + 1);
        if (partial) {
            char cr[96];
            snprintf(cr, sizeof(cr), "Content-Range: bytes %lld-%lld/%lld\r\n", r0, r1, fsz);
            snprintf(head, sizeof(head),
                     "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n%s"
                     "Content-Length: %lld\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                     webui_mime(su), cr, r1 - r0 + 1);
        }
        send_all(fd, head, strlen(head));
        pp_smb_send(su, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/api/fs/get") == 0 && !is_post && !is_put) {
        char fp[600] = {0};
        if (!query_param(query, "path", fp, sizeof(fp)) || fp[0] != '/' ||
            strstr(fp, "..")) {
            reply(fd, "403 Forbidden", "text/plain", "bad path\n"); goto cleanup;
        }
        int ffd = open(fp, O_RDONLY);
        if (ffd < 0) { reply(fd, "404 Not Found", "text/plain", "not found\n"); goto cleanup; }
        struct stat st;
        fstat(ffd, &st);
        const char *bn = strrchr(fp, '/');
        bn = bn ? bn + 1 : fp;
        char head[1024];
        char inl[4] = {0};
        if (query) query_param(query, "inline", inl, sizeof(inl));
        /* v8.18: Range requests (players need them to seek) */
        char rng[96] = {0};
        long long r0 = -1, r1 = -1;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                r0 = rng[6] ? atoll(rng + 6) : -1;
                r1 = dash[1] ? atoll(dash + 1) : -1;
                if (r0 < 0 && r1 > 0) { r0 = st.st_size - r1; r1 = st.st_size - 1; } /* bytes=-N */
                if (r1 < 0 || r1 >= st.st_size) r1 = st.st_size - 1;
                if (r0 < 0 || r0 > r1) r0 = -1;
            }
        }
        if (r0 >= 0) {
            snprintf(head, sizeof(head),
                 "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n"
                 "Content-Range: bytes %lld-%lld/%lld\r\nContent-Length: %lld\r\n"
                 "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 webui_mime(fp), r0, r1, (long long)st.st_size, r1 - r0 + 1);
            send_all(fd, head, strlen(head));
            lseek(ffd, (off_t)r0, SEEK_SET);
            long long left = r1 - r0 + 1;
            char *cpy = (char *)malloc(262144); /* b52: 256 KB blocks */
            if (cpy) {
                while (left > 0) {
                    ssize_t r = read(ffd, cpy, left > 262144 ? 262144 : (size_t)left);
                    if (r <= 0) break;
                    size_t off = 0; /* stop as soon as the player hangs up (it often asks for the
                                       whole file and closes after a few seconds) */
                    while (off < (size_t)r) {
                        ssize_t sn = send(fd, cpy + off, (size_t)r - off, MSG_NOSIGNAL);
                        if (sn <= 0) { left = 0; break; }
                        off += (size_t)sn;
                    }
                    left -= r;
                }
                free(cpy);
            }
            close(ffd);
            goto cleanup;
        }
        if (inl[0] == '1') {
            /* inline=1: serve con mime reale, niente attachment (gallery, preview) */
            snprintf(head, sizeof(head),
                 "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n"
                 "Content-Length: %lld\r\n"
                 "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 webui_mime(fp), (long long)st.st_size);
        } else {
            snprintf(head, sizeof(head),
                 "HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\n"
                 "Content-Length: %lld\r\n"
                 "Content-Disposition: attachment; filename=\"%s\"\r\n"
                 "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                 (long long)st.st_size, bn);
        }
        send_all(fd, head, strlen(head));
        char *cpy = (char *)malloc(262144); /* b52: 256 KB blocks */
        if (cpy) {
            ssize_t r;
            while ((r = read(ffd, cpy, 262144)) > 0)
                send_all(fd, cpy, (size_t)r);
            free(cpy);
        }
        close(ffd);
        goto cleanup;
    }

    /* POST /api/fs/delete  (path=) — cancella file o cartella vuota */
    if (strcmp(path, "/api/fs/delete") == 0 && (is_post || is_put)) {
        char fp[600] = {0};
        const char *qs = (body && body[0]) ? body : query;
        if (!query_param(qs, "path", fp, sizeof(fp)) || fp[0] != '/' ||
            strstr(fp, "..")) {
            reply(fd, "403 Forbidden", "text/plain", "bad path\n"); goto cleanup;
        }
        /* protezione minima: niente delete fuori da /data e /mnt */
        if (strncmp(fp, "/data/", 6) != 0 && strncmp(fp, "/mnt/", 5) != 0) {
            reply(fd, "403 Forbidden", "text/plain", "only /data and /mnt\n"); goto cleanup;
        }
        if (remove(fp) == 0 || rmdir(fp) == 0)
            reply(fd, "200 OK", "text/plain", "deleted\n");
        else
            reply(fd, "500 Error", "text/plain", "delete failed (directory not empty?)\n");
        goto cleanup;
    }

    /* POST /api/fs/mkdir (path=) */
    if (strcmp(path, "/api/fs/mkdir") == 0 && (is_post || is_put)) {
        char fp[600] = {0};
        const char *qs = (body && body[0]) ? body : query;
        if (!query_param(qs, "path", fp, sizeof(fp)) || fp[0] != '/' ||
            strstr(fp, "..") ||
            (strncmp(fp, "/data/", 6) != 0 && strncmp(fp, "/mnt/", 5) != 0)) {
            reply(fd, "403 Forbidden", "text/plain", "bad path\n"); goto cleanup;
        }
        if (mkdir(fp, 0777) == 0) reply(fd, "200 OK", "text/plain", "created\n");
        else reply(fd, "500 Error", "text/plain", "mkdir failed\n");
        goto cleanup;
    }


    /* GET /api/stremio_addons — legge /data/ps_play/db/stremio_addons.txt */
    if (strcmp(path, "/api/stremio_addons") == 0 && !is_post && !is_put) {
        FILE *f = fopen(PS_PLAY_DB "/stremio_addons.txt", "r");
        if (f) {
            char buf[65536] = {0};
            fread(buf, 1, sizeof(buf)-1, f);
            fclose(f);
            reply(fd, "200 OK", "text/plain", buf);
        } else {
            reply(fd, "200 OK", "text/plain", "");
        }
        goto cleanup;
    }

    /* GET /api/iptv_list — lista file .m3u/.m3u8 noti all'app.
     * v101.98: prima leggeva solo config/iptv, mentre lo scanner carica da
     * /data/ps_play/iptv (dove finisce anche remote.m3u): path mismatch. */
    if (strcmp(path, "/api/iptv_list") == 0 && !is_post && !is_put) {
        static const char *pldirs[] = { "/data/ps_play/iptv", PS_PLAY_CFG "/iptv" };
        char json[32768]; int jlen = 0;
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "[");
        int first = 1;
        for (int di = 0; di < 2; di++) {
            DIR *d = opendir(pldirs[di]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL && jlen < (int)sizeof(json)-300) {
                size_t nl = strlen(e->d_name);
                if (nl < 5) continue;
                if (strcasecmp(e->d_name + nl - 4, ".m3u") != 0 &&
                    strcasecmp(e->d_name + nl - 5, ".m3u8") != 0) continue;
                jlen += snprintf(json+jlen, sizeof(json)-jlen,
                    "%s\"%s\"", first ? "" : ",", e->d_name);
                first = 0;
            }
            closedir(d);
        }
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "]");
        reply(fd, "200 OK", "application/json", json);
        goto cleanup;
    }

    /* GET /api/iptv_channels — canali reali caricati nell'app (v100.81) */
    if (strcmp(path, "/api/iptv_channels") == 0 && !is_post && !is_put) {
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        static char *ijson = NULL;
        if (!ijson) ijson = (char *)malloc(1 << 20);
        if (!ijson) { reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        { /* v10.02: the console publishes the channels when its IPTV loads them; nothing yet -> ask it to load once */
            static int asked = 0;
            if (g_iptv_count == 0 && !asked) { asked = 1; pp_webui_push_cmd(PP_WEBUI_CMD_RELOAD_IPTV, ""); }
            if (g_iptv_count > 0) asked = 0;
        }
        int o = snprintf(ijson, (1 << 20), "{\"count\":%d,\"items\":[", g_iptv_count);
        int lim = g_iptv_count > 800 ? 800 : g_iptv_count;
        for (int i = 0; i < lim && o < (1 << 20) - 1800; i++) {
            char n2[160], g2[96]; const char *src; int k;
            src = g_iptv[i].name; k = 0;
            for (int j = 0; src[j] && k < 158; j++) {
                if (src[j] == '"' || src[j] == '\\') n2[k++] = '\\';
                n2[k++] = src[j];
            }
            n2[k] = 0;
            src = g_iptv[i].group; k = 0;
            for (int j = 0; src[j] && k < 94; j++) {
                if (src[j] == '"' || src[j] == '\\') g2[k++] = '\\';
                g2[k++] = src[j];
            }
            g2[k] = 0;
            {
                char l2[520]; int li;
                src = g_iptv[i].logo; li = 0;
                for (int j = 0; src[j] && li < 516; j++) {
                    if (src[j] == '"' || src[j] == '\\') l2[li++] = '\\';
                    l2[li++] = src[j];
                }
                l2[li] = 0;
                o += snprintf(ijson + o, (1 << 20) - o, "%s{\"i\":%d,\"n\":\"%s\",\"g\":\"%s\",\"l\":\"%s\"}",
                              i ? "," : "", i, n2, g2, l2);
            }
        }
        o += snprintf(ijson + o, (1 << 20) - o, "]}");
        reply(fd, "200 OK", "application/json", ijson);
        goto cleanup;
    }

    /* GET /api/iptv_play?i=N[&console=1] — URL flusso (v100.81)
     * v101.98: path e' gia' privo di query (split a inizio router): il vecchio
     * parsing con strchr(path,'?') falliva SEMPRE -> 404. Usa query_param.
     * console=1: riproduci il canale sulla console via coda comandi. */
    if (strcmp(path, "/api/iptv_play") == 0 && !is_post && !is_put) {
        extern pp_iptv_channel g_iptv[];
        extern int g_iptv_count;
        char ib[12] = {0}, cb[4] = {0};
        if (query) { query_param(query, "i", ib, sizeof(ib));
                     query_param(query, "console", cb, sizeof(cb)); }
        int idx = atoi(ib);
        if (!ib[0] || idx < 0 || idx >= g_iptv_count) { reply(fd, "404 NF", "text/plain", "bad idx"); goto cleanup; }
        if (cb[0] == '1') {
            pp_webui_push_cmd(PP_WEBUI_CMD_PLAY, g_iptv[idx].url);
            reply(fd, "200 OK", "application/json", "{\"ok\":true,\"on\":\"console\"}");
            goto cleanup;
        }
        reply(fd, "200 OK", "text/plain", g_iptv[idx].url);
        goto cleanup;
    }

    /* POST /api/iptv_reload — riscansiona playlist (usb + remote.m3u) */
    if (strcmp(path, "/api/iptv_reload") == 0) { /* v10.02: GET too - the panel's Reload sent a GET and nothing happened */
        pp_webui_push_cmd(PP_WEBUI_CMD_RELOAD_IPTV, "");
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }

    /* GET /api/iptv_config — legge /data/ps_play/iptv/iptvconfig.txt */
    if (strcmp(path, "/api/iptv_config") == 0 && !is_post && !is_put) {
        FILE *f = fopen(PS_PLAY_CFG "/iptv/iptvconfig.txt", "r");
        if (f) {
            char buf[65536] = {0};
            fread(buf, 1, sizeof(buf)-1, f);
            fclose(f);
            reply(fd, "200 OK", "text/plain", buf);
        } else {
            reply(fd, "200 OK", "text/plain", "");
        }
        goto cleanup;
    }

    /* GET /api/payloads_recursive — scansione ricorsiva /data/* */
    if (strcmp(path, "/api/payloads_recursive") == 0 && !is_post && !is_put) {
        struct { char name[300]; char path[600]; } pl[512];
        int pl_count = 0;
        char dirs[512][600];
        int dir_count = 1;
        /* v101.109: il payload manager mostra solo gli .elf sotto
         * /data/ps_play (prima scansionava TUTTO /data). */
        snprintf(dirs[0], 600, "/data/ps_play");

        char qtype[16] = {0}, qsys[32] = {0};
        query_param(query, "type", qtype, sizeof(qtype));
        query_param(query, "sys", qsys, sizeof(qsys));
        int want_rom = (strcmp(qtype, "rom") == 0);
        if (want_rom) {
            /* ROM: solo sotto /data/ps_play/roms, filtro opzionale per sistema */
            dir_count = 0;
            const char *all_sys[] = {"gb","md","psx","nes","sms","a7800","misc",NULL};
            if (qsys[0]) {
                snprintf(dirs[dir_count], 600, "/data/ps_play/roms" "/%s", qsys);
                dir_count++;
            } else {
                for (int i = 0; all_sys[i] && dir_count < 512; i++) {
                    snprintf(dirs[dir_count], 600, "/data/ps_play/roms" "/%s", all_sys[i]);
                    dir_count++;
                }
            }
        }

        for (int di = 0; di < dir_count && di < 512; di++) {
            DIR *d = opendir(dirs[di]);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (e->d_name[0] == '.') continue;
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", dirs[di], e->d_name);
                /* v101.109: stat() invece di d_type (DT_UNKNOWN su Orbis
                 * impediva la discesa ricorsiva nelle sottocartelle) */
                struct stat fst;
                int fisdir = (stat(full, &fst) == 0) && S_ISDIR(fst.st_mode);
                if (fisdir && dir_count < 512) {
                    snprintf(dirs[dir_count], 600, "%s", full);
                    dir_count++;
                } else if (!fisdir) {
                    size_t nl = strlen(e->d_name);
                    const char *xe = (nl > 4) ? e->d_name + nl - 4 : NULL;
                    const char *xe5 = (nl > 5) ? e->d_name + nl - 5 : NULL;
                    int ok = 0;
                    if (want_rom) {
                        if (xe && (!strcasecmp(xe,".gb") || !strcasecmp(xe,".md") ||
                                   !strcasecmp(xe,".sms") || !strcasecmp(xe,".a78") ||
                                   !strcasecmp(xe,".nes") || !strcasecmp(xe,".cue") ||
                                   !strcasecmp(xe,".img") || !strcasecmp(xe,".pbp") ||
                                   !strcasecmp(xe,".chd") || !strcasecmp(xe,".iso") ||
                                   !strcasecmp(xe,".gen"))) ok = 1;
                        if (!ok && xe5 && !strcasecmp(xe5, ".gbc")) ok = 1;
                    } else {
                        /* v101.109: solo .elf — i .bin sono payload per i
                         * vecchi loader, i .pkg non si inviano alla 9021 */
                        if (xe && !strcasecmp(xe,".elf")) ok = 1;
                    }
                    if (!ok) continue;
                    if (pl_count >= 512) break;
                    snprintf(pl[pl_count].name, 300, "%s", e->d_name);
                    snprintf(pl[pl_count].path, 600, "%s", full);
                    pl_count++;
                }
            }
            closedir(d);
        }
        qsort(pl, pl_count, sizeof(pl[0]), pl_sort_cmp);

        char json[65536]; int jlen = 0;
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "[");
        int first = 1;
        for (int i = 0; i < pl_count && jlen < (int)sizeof(json)-300; i++) {
            char esc[300]; int ei=0;
            size_t nl = strlen(pl[i].name);
            for (size_t k=0; k<nl && ei<(int)sizeof(esc)-2; k++) {
                if (pl[i].name[k]=='"' || pl[i].name[k]=='\\') esc[ei++]='\\';
                esc[ei++] = pl[i].name[k];
            }
            esc[ei] = 0;
            struct stat pst;   /* b42: the panel showed "0 B" - the size was never sent */
            const long long psz = stat(pl[i].path, &pst) == 0 ? (long long)pst.st_size : 0;
            jlen += snprintf(json+jlen, sizeof(json)-jlen,
                "%s{\"name\":\"%s\",\"path\":\"%s\",\"size\":%lld}",
                first ? "" : ",", esc, pl[i].path, psz);
            first = 0;
        }
        jlen += snprintf(json+jlen, sizeof(json)-jlen, "]");
        reply(fd, "200 OK", "application/json", json);
        goto cleanup;
    }
    /* ==================== WebUI v2: API servizi streaming ==================== */

    /* GET /api/svc/list — servizi registrati + stato login */
    if (strcmp(path, "/api/svc/list") == 0 && !is_post && !is_put) {
        ppsvc_service **sl = NULL; int sn = 0;
        char json[4096]; int o = 0;
        ppsvc_registry(&sl, &sn);
        o += snprintf(json+o, sizeof(json)-(size_t)o, "[");
        for (int i = 0; i < sn; i++) {
            char sess[8] = {0}, sk[96];
            snprintf(sk, sizeof(sk), "%s_session", sl[i]->info.service_id);
            ppsvc_store_get(sk, sess, sizeof(sess));
            o += snprintf(json+o, sizeof(json)-(size_t)o,
                "%s{\"id\":\"%s\",\"name\":\"%s\",\"caps\":%u,\"login\":%d,\"logged\":%d}",
                i ? "," : "", sl[i]->info.service_id, sl[i]->info.display_name,
                sl[i]->info.caps, sl[i]->info.needs_login, sess[0]=='1' ? 1 : 0);
        }
        o += snprintf(json+o, sizeof(json)-(size_t)o, "]");
        reply(fd, "200 OK", "application/json", json);
        goto cleanup;
    }

    /* GET /api/svc/settings?svc=ID — schema campi + valori correnti */
    if (strcmp(path, "/api/svc/settings") == 0 && !is_post && !is_put) {
        char sid[48] = {0};
        ppsvc_service *s;
        int n = 0, i, o = 0;
        const ppsvc_setting_def *d;
        char *json;
        static const char *tnames[] = {"string","int","bool","choice","password","action"};
        if (query) query_param(query, "svc", sid, sizeof(sid));
        s = webui_svc_by_id(sid);
        if (!s) { reply(fd, "404 NF", "application/json", "{\"err\":\"unknown service\"}"); goto cleanup; }
        d = s->settings_defs ? s->settings_defs(&n) : NULL;
        json = (char *)malloc(65536);
        if (!json) { reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        o += snprintf(json+o, 65536-(size_t)o, "{\"svc\":\"%s\",\"name\":\"%s\",\"caps\":%u,\"defs\":[",
                      sid, s->info.display_name, s->info.caps);
        for (i = 0; i < n; i++) {
            char val[512] = {0}, ve[1200], le[300], ke[140];
            if (s->get_setting && d[i].type != PPSVC_SET_ACTION)
                s->get_setting(d[i].key, val, sizeof(val));
            if (!val[0] && d[i].def) snprintf(val, sizeof(val), "%s", d[i].def);
            webui_jesc(val, ve, sizeof(ve));
            webui_jesc(d[i].label ? d[i].label : d[i].key, le, sizeof(le));
            webui_jesc(d[i].key, ke, sizeof(ke));
            o += snprintf(json+o, 65536-(size_t)o,
                "%s{\"key\":\"%s\",\"label\":\"%s\",\"type\":\"%s\",\"login\":%d,\"value\":\"%s\"",
                i ? "," : "", ke, le,
                tnames[(d[i].type >= 0 && d[i].type <= 5) ? d[i].type : 0],
                d[i].in_login, ve);
            if (d[i].type == PPSVC_SET_CHOICE) {
                int ci;
                o += snprintf(json+o, 65536-(size_t)o, ",\"choices\":[");
                for (ci = 0; ci < d[i].n_choices; ci++)
                    o += snprintf(json+o, 65536-(size_t)o, "%s\"%s\"", ci ? "," : "",
                                  d[i].choices[ci] ? d[i].choices[ci] : "");
                o += snprintf(json+o, 65536-(size_t)o, "]");
            }
            o += snprintf(json+o, 65536-(size_t)o, "}");
        }
        o += snprintf(json+o, 65536-(size_t)o, "]}");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* POST /api/svc/set — svc=&key=&value= */
    if (strcmp(path, "/api/svc/set") == 0 && is_post && body) {
        char sid[48] = {0}, key[80] = {0}, val[1024] = {0};
        ppsvc_service *s;
        query_param(body, "svc", sid, sizeof(sid));
        query_param(body, "key", key, sizeof(key));
        query_param(body, "value", val, sizeof(val));
        s = webui_svc_by_id(sid);
        if (!s || !s->set_setting || !key[0]) {
            reply(fd, "404 NF", "application/json", "{\"ok\":false,\"err\":\"unknown service\"}");
            goto cleanup;
        }
        s->set_setting(key, val);
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }

    /* POST /api/svc/login — svc= + campi in_login come form fields */
    if (strcmp(path, "/api/svc/login") == 0 && is_post && body) {
        char sid[48] = {0}, creds[3000], err[200] = {0};
        ppsvc_service *s; psport_http http;
        int rc, o = 0, first = 1, n = 0, i;
        const ppsvc_setting_def *d;
        query_param(body, "svc", sid, sizeof(sid));
        s = webui_svc_by_id(sid);
        if (!s || !s->login) {
            reply(fd, "404 NF", "application/json", "{\"ok\":false,\"err\":\"servizio senza login\"}");
            goto cleanup;
        }
        d = s->settings_defs ? s->settings_defs(&n) : NULL;
        creds[o++] = '{'; creds[o] = 0;
        for (i = 0; i < n; i++) {
            char v[512] = {0}, ve[1100];
            if (!d[i].in_login) continue;
            query_param(body, d[i].key, v, sizeof(v));
            webui_jesc(v, ve, sizeof(ve));
            o += snprintf(creds+o, sizeof(creds)-(size_t)o, "%s\"%s\":\"%s\"",
                          first ? "" : ",", d[i].key, ve);
            first = 0;
        }
        snprintf(creds+o, sizeof(creds)-(size_t)o, "}");
        psport_http_psplay_init(&http);
        rc = s->login(s, &http, creds, err, sizeof(err));
        if (rc == PSPORT_OK) {
            char sk[96];
            snprintf(sk, sizeof(sk), "%s_session", sid);
            ppsvc_store_set(sk, "1");
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        } else {
            char ee[440], resp[700];
            webui_jesc(err[0] ? err : "login failed", ee, sizeof(ee));
            snprintf(resp, sizeof(resp), "{\"ok\":false,\"err\":\"%s\"}", ee);
            reply(fd, "200 OK", "application/json", resp);
        }
        goto cleanup;
    }

    /* POST /api/svc/logout — svc= */
    if (strcmp(path, "/api/svc/logout") == 0 && is_post && body) {
        char sid[48] = {0}, sk[96];
        ppsvc_service *s;
        query_param(body, "svc", sid, sizeof(sid));
        s = webui_svc_by_id(sid);
        if (s && s->logout) s->logout(s);
        snprintf(sk, sizeof(sk), "%s_session", sid);
        ppsvc_store_del(sk);
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }

    /* GET /api/svc/catalog?svc=&section=&parent=&search=&start=&limit= */
    if (strcmp(path, "/api/svc/catalog") == 0 && !is_post && !is_put) {
        char sid[48]={0}, section[24]="movies", parent[120]={0}, search[240]={0};
        char st[16]="0", lm[16]="40";
        ppsvc_service *s; psport_http http;
        ppsvc_item *items = NULL; int count = 0, has_more = 0, rc;
        char *json; int o = 0;
        if (query) {
            query_param(query, "svc", sid, sizeof(sid));
            query_param(query, "section", section, sizeof(section));
            query_param(query, "parent", parent, sizeof(parent));
            query_param(query, "search", search, sizeof(search));
            query_param(query, "start", st, sizeof(st));
            query_param(query, "limit", lm, sizeof(lm));
        }
        s = webui_svc_by_id(sid);
        if (!s || !s->list) { reply(fd, "404 NF", "application/json", "{\"err\":\"unknown service\"}"); goto cleanup; }
        psport_http_psplay_init(&http);
        rc = s->list(s, &http, section, parent[0] ? parent : NULL,
                     search[0] ? search : NULL, atoi(st), atoi(lm),
                     &items, &count, &has_more);
        if (rc != PSPORT_OK) {
            reply(fd, "200 OK", "application/json",
                  "{\"err\":\"fetch failed: check login/server\",\"items\":[],\"has_more\":0}");
            free(items);
            goto cleanup;
        }
        json = (char *)malloc(1 << 20);
        if (!json) { free(items); reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        o += snprintf(json+o, (1<<20)-(size_t)o, "{\"count\":%d,\"has_more\":%d,\"items\":[",
                      count, has_more);
        for (int i = 0; i < count && o < (1<<20) - 9000; i++) {
            char ide[200], te[600], pe[3300], se[600], de[2300];
            webui_jesc(items[i].id, ide, sizeof(ide));
            webui_jesc(items[i].title, te, sizeof(te));
            webui_jesc(items[i].poster_url, pe, sizeof(pe));
            webui_jesc(items[i].subtitle, se, sizeof(se));
            webui_jesc(items[i].description, de, sizeof(de));
            o += snprintf(json+o, (1<<20)-(size_t)o,
                "%s{\"id\":\"%s\",\"title\":\"%s\",\"poster\":\"%s\",\"sub\":\"%s\","
                "\"container\":%d,\"desc\":\"%s\",\"resume\":%lld,\"dur\":%lld}",
                i ? "," : "", ide, te, pe, se, items[i].is_container, de,
                items[i].resume_ms, items[i].duration_ms);
        }
        o += snprintf(json+o, (1<<20)-(size_t)o, "]}");
        free(items);
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* GET /api/svc/links?svc=&id=&title= — link riproducibili di un item */
    if (strcmp(path, "/api/svc/links") == 0 && !is_post && !is_put) {
        char sid[48]={0}, iid[96]={0}, title[300]={0};
        ppsvc_service *s; psport_http http;
        ppsvc_item it; ppsvc_link *lk = NULL;
        int n = 0, rc = PSPORT_ERR_ARG;
        char *json; int o = 0;
        if (query) {
            query_param(query, "svc", sid, sizeof(sid));
            query_param(query, "id", iid, sizeof(iid));
            query_param(query, "title", title, sizeof(title));
        }
        s = webui_svc_by_id(sid);
        if (!s) { reply(fd, "404 NF", "application/json", "{\"err\":\"unknown service\"}"); goto cleanup; }
        memset(&it, 0, sizeof(it));
        snprintf(it.id, sizeof(it.id), "%s", iid);
        snprintf(it.title, sizeof(it.title), "%s", title);
        psport_http_psplay_init(&http);
        if (s->list_links) rc = s->list_links(s, &http, &it, &lk, &n);
        if ((rc != PSPORT_OK || n <= 0) && s->stream_url) {
            free(lk);
            lk = (ppsvc_link *)calloc(1, sizeof(*lk));
            n = 0;
            if (lk) {
                int hls = 0;
                if (s->stream_url(s, &http, &it, lk[0].url, sizeof(lk[0].url), &hls) == PSPORT_OK) {
                    snprintf(lk[0].label, sizeof(lk[0].label), "%s", hls ? "HLS" : "Direct");
                    if (strstr(lk[0].url, "magnet:")) lk[0].is_torrent = 1;
                    n = 1;
                }
                rc = n > 0 ? PSPORT_OK : PSPORT_ERR_HTTP;
            }
        }
        json = (char *)malloc(262144);
        if (!json) { free(lk); reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        o += snprintf(json+o, 262144-(size_t)o, "{\"links\":[");
        for (int i = 0; i < n && o < 262144 - 9000; i++) {
            char le[600], ue[4400];
            webui_jesc(lk[i].label, le, sizeof(le));
            webui_jesc(lk[i].url, ue, sizeof(ue));
            o += snprintf(json+o, 262144-(size_t)o,
                "%s{\"label\":\"%s\",\"url\":\"%s\",\"torrent\":%d,\"cast\":%d}",
                i ? "," : "", le, ue, lk[i].is_torrent, lk[i].is_cast_only);
        }
        o += snprintf(json+o, 262144-(size_t)o, "]}");
        free(lk);
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* POST /api/svc/play — svc=&url= riproduci URL sulla console */
    if (strcmp(path, "/api/svc/play") == 0 && is_post && body) {
        char u[2100] = {0};
        query_param(body, "url", u, sizeof(u));
        if (!u[0]) { reply(fd, "400 Bad Request", "text/plain", "missing url\n"); goto cleanup; }
        if (strstr(u, "magnet:"))
            queue_push(PP_WEBUI_CMD_MAGNET, u);
        else
            queue_push(PP_WEBUI_CMD_PLAY, u);
        reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        goto cleanup;
    }

    /* ==================== WebUI v2: gestione playlist IPTV ==================== */

    /* GET /api/iptv_playlists — file playlist locali con dimensione */
    if (strcmp(path, "/api/iptv_playlists") == 0 && !is_post && !is_put) {
        char *json = (char *)malloc(65536);
        int o = 0, first = 1;
        if (!json) { reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        mkdir("/data/ps_play", 0777);
        mkdir("/data/ps_play/iptv", 0777);
        o += snprintf(json+o, 65536-(size_t)o, "[");
        {
            static const char *pldirs[] = { "/data/ps_play/iptv", PS_PLAY_CFG "/iptv" };
            for (int di = 0; di < 2; di++) {
                DIR *dd = opendir(pldirs[di]);
                struct dirent *e;
                if (!dd) continue;
                while ((e = readdir(dd)) != NULL && o < 65536 - 1400) {
                    size_t nl = strlen(e->d_name);
                    char fp[800], ne[400]; struct stat st;
                    if (nl < 5) continue;
                    if (strcasecmp(e->d_name + nl - 4, ".m3u") != 0 &&
                        strcasecmp(e->d_name + nl - 5, ".m3u8") != 0) continue;
                    snprintf(fp, sizeof(fp), "%s/%s", pldirs[di], e->d_name);
                    if (stat(fp, &st) != 0) continue;
                    webui_jesc(e->d_name, ne, sizeof(ne));
                    o += snprintf(json+o, 65536-(size_t)o,
                        "%s{\"name\":\"%s\",\"path\":\"%s\",\"size\":%lld}",
                        first ? "" : ",", ne, fp, (long long)st.st_size);
                    first = 0;
                }
                closedir(dd);
            }
        }
        o += snprintf(json+o, 65536-(size_t)o, "]");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    /* POST /api/iptv_playlists — op=add&name=&url= | op=del&name= */
    if (strcmp(path, "/api/iptv_playlists") == 0 && is_post && body) {
        char op[16] = {0}, name[200] = {0}, url[1200] = {0};
        query_param(body, "op", op, sizeof(op));
        query_param(body, "name", name, sizeof(name));
        query_param(body, "url", url, sizeof(url));
        /* sanitizza nome: niente path traversal */
        {
            int r = 0, w = 0;
            while (name[r] && w < 150) {
                char c = name[r++];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == ' ' || c == '.' ||
                    c == '_' || c == '-') name[w++] = c;
            }
            name[w] = 0;
            while (w > 0 && (name[w-1] == ' ' || name[w-1] == '.')) name[--w] = 0;
        }
        mkdir("/data/ps_play", 0777);
        mkdir("/data/ps_play/iptv", 0777);
        if (strcmp(op, "add") == 0) {
            char fp[600];
            size_t nl;
            if (!name[0] || !url[0] || strncasecmp(url, "http", 4) != 0) {
                reply(fd, "400 Bad Request", "application/json",
                      "{\"ok\":false,\"err\":\"nome o url mancanti/non validi\"}");
                goto cleanup;
            }
            snprintf(fp, sizeof(fp), "/data/ps_play/iptv/%s", name);
            nl = strlen(fp);
            if (nl < 5 || (strcasecmp(fp + nl - 4, ".m3u") != 0 &&
                           strcasecmp(fp + nl - 5, ".m3u8") != 0))
                snprintf(fp + nl, sizeof(fp) - nl, ".m3u");
            if (pp_http_download_file(url, fp, NULL, 0) != 0) {
                reply(fd, "502 Bad Gateway", "application/json",
                      "{\"ok\":false,\"err\":\"playlist download failed\"}");
                goto cleanup;
            }
            queue_push(PP_WEBUI_CMD_RELOAD_IPTV, "");
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
            goto cleanup;
        }
        if (strcmp(op, "del") == 0) {
            char fp[600];
            if (!name[0]) { reply(fd, "400 Bad Request", "application/json", "{\"ok\":false}"); goto cleanup; }
            snprintf(fp, sizeof(fp), "/data/ps_play/iptv/%s", name);
            remove(fp);
            snprintf(fp, sizeof(fp), PS_PLAY_CFG "/iptv/%s", name);
            remove(fp);
            queue_push(PP_WEBUI_CMD_RELOAD_IPTV, "");
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
            goto cleanup;
        }
        reply(fd, "400 Bad Request", "application/json", "{\"ok\":false,\"err\":\"op sconosciuta\"}");
        goto cleanup;
    }

    /* ==================== WebUI v2: installazione PKG ==================== */

    if (strcmp(path, "/api/pkg/install") == 0) {
        char pth[600] = {0};
        size_t nl;
        if (is_post && body) query_param(body, "path", pth, sizeof(pth));
        else if (query) query_param(query, "path", pth, sizeof(pth));
        nl = strlen(pth);
        if (!pth[0] || pth[0] != '/' || strstr(pth, "..") ||
            nl < 5 || strcasecmp(pth + nl - 4, ".pkg") != 0) {
            reply(fd, "403 Forbidden", "application/json", "{\"ok\":false,\"err\":\"path non valido\"}");
            goto cleanup;
        }
        if (g_pkg_installing) {
            char resp[200];
            snprintf(resp, sizeof(resp),
                     "{\"ok\":false,\"err\":\"install in progress\",\"progress\":%d}",
                     g_pkg_install_progress);
            reply(fd, "409 Conflict", "application/json", resp);
            goto cleanup;
        }
        if (pkg_install_start(pth) == 0)
            reply(fd, "200 OK", "application/json", "{\"ok\":true}");
        else
            reply(fd, "500 Error", "application/json", "{\"ok\":false,\"err\":\"start failed\"}");
        goto cleanup;
    }

    /* ==================== WebUI v2: album galleria ==================== */

    /* GET /api/gallery/albums — stessa logica della console: sottocartelle
     * di /data/ps_play, /mnt/usb0, /mnt/usb1, /user/av_contents con media */
    if (strcmp(path, "/api/gallery/av") == 0 && !is_post && !is_put) { /* v9.01: Screenshots / Screen recordings */
        char k[16] = {0};
        if (query) query_param(query, "k", k, sizeof k);
        int an = 0;
        wui_av_item *v = wui_av_list(strcmp(k, "video") == 0 ? 2 : 1, &an);
        char *json = (char *)malloc((size_t)an * 1300 + 64);
        if (!json) { free(v); reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        int o = snprintf(json, 64, "{\"items\":[");
        for (int i = 0; i < an; i++) {
            char pe[1100], ne[600];
            const char *slash = strrchr(v[i].path, '/');
            webui_jesc(v[i].path, pe, sizeof pe);
            webui_jesc(slash ? slash + 1 : v[i].path, ne, sizeof ne);
            o += snprintf(json + o, 1300, "%s{\"path\":\"%s\",\"name\":\"%s\",\"size\":%lld,\"mt\":%ld}", i ? "," : "", pe, ne, v[i].sz, v[i].mt);
        }
        snprintf(json + o, 8, "]}");
        free(v);
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }
    if (strcmp(path, "/api/gallery/albums") == 0 && !is_post && !is_put) {
        /* v101.109: su PS5 screenshot e clip di sistema stanno in
         * /user/av_contents/photo/<TITLEID>/ e .../video/<TITLEID>/
         * (due livelli): la scansione a un livello non trovava nulla. */
        static const char *roots[] = {
            "/data/ps_play", "/mnt/usb0", "/mnt/usb1",
            "/user/av_contents/photo", "/user/av_contents/video", NULL
        };
        char *json = (char *)malloc(131072);
        int o = 0, first = 1, ri;
        if (!json) { reply(fd, "500 Error", "text/plain", "oom"); goto cleanup; }
        o += snprintf(json+o, 131072-(size_t)o, "[");
        { /* v9.01: the console's captures as two albums (newest first), instead of one per game */
            static const struct { int kind; const char *name, *path; } av[] = {{1, "Screenshots", "av:photo"}, {2, "Screen recordings", "av:video"}};
            for (int k = 0; k < 2; k++) {
                int an = 0;
                wui_av_item *v = wui_av_list(av[k].kind, &an);
                if (v && an > 0) {
                    char ce[1100];
                    webui_jesc(av[k].kind == 1 ? v[0].path : "", ce, sizeof ce);
                    o += snprintf(json+o, 131072-(size_t)o, "%s{\"name\":\"%s\",\"path\":\"%s\",\"count\":%d,\"cover\":\"%s\"}",
                                  first ? "" : ",", av[k].name, av[k].path, an, ce);
                    first = 0;
                }
                free(v);
            }
        }
        for (ri = 0; roots[ri] && o < 131072 - 3000; ri++) {
            if (ri >= 3) continue; /* v9.01: av_contents is in the two albums above */
            DIR *rd = opendir(roots[ri]);
            struct dirent *e;
            if (!rd) continue;
            while ((e = readdir(rd)) != NULL && o < 131072 - 3000) {
                char dp[1024], cover[1200] = {0};
                int cnt = 0, is_sys = (ri >= 3);
                struct stat st;
                DIR *sd;
                struct dirent *f;
                if (e->d_name[0] == '.') continue;
                snprintf(dp, sizeof(dp), "%s/%s", roots[ri], e->d_name);
                if (stat(dp, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
                { char nm[1100]; snprintf(nm, sizeof nm, "%s/.nomedia", dp); if (access(nm, F_OK) == 0) continue; } /* v8.98 */
                sd = opendir(dp);
                if (!sd) continue;
                while ((f = readdir(sd)) != NULL) {
                    int m = webui_is_media(f->d_name, 1);
                    if (!m) continue;
                    cnt++;
                    if (!cover[0] && m == 1)
                        snprintf(cover, sizeof(cover), "%s/%s", dp, f->d_name);
                }
                closedir(sd);
                if (cnt > 0) {
                    char ne[300], pe[2200], ce[2500];
                    char alb[360];
                    if (ri == 3)      snprintf(alb, sizeof(alb), "Screenshots - %s", e->d_name);
                    else if (ri == 4) snprintf(alb, sizeof(alb), "Clip - %s", e->d_name);
                    else              snprintf(alb, sizeof(alb), "%s", e->d_name);
                    webui_jesc(alb, ne, sizeof(ne));
                    webui_jesc(dp, pe, sizeof(pe));
                    webui_jesc(cover, ce, sizeof(ce));
                    o += snprintf(json+o, 131072-(size_t)o,
                        "%s{\"name\":\"%s\",\"path\":\"%s\",\"count\":%d,\"cover\":\"%s\"}",
                        first ? "" : ",", ne, pe, cnt, ce);
                    first = 0;
                }
            }
            closedir(rd);
        }
        o += snprintf(json+o, 131072-(size_t)o, "]");
        reply(fd, "200 OK", "application/json", json);
        free(json);
        goto cleanup;
    }

    reply(fd, "404 Not Found", "text/plain", "not found\n");
cleanup:
    free(req);
}
/* v7.25: una connessione per thread ------------------------------------------- */
#include "pp_prio.h"
#define WEBUI_MAX_CONN 8 /* v8.05: prima 16; oltre si aspetta il turno */
static int g_health_port = 0;   /* b52: the panel port (health check, socket rebuild) */
static int g_conn_active = 0;                                  /* sotto g_conn_mtx */
static pthread_mutex_t g_conn_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_serial_mtx = PTHREAD_MUTEX_INITIALIZER; /* endpoint con statici */

static int webui_needs_serial(const char *p)
{
    return !strncmp(p, "/api/fs/op", 10) || !strncmp(p, "/api/torrent/search", 19) ||
           !strncmp(p, "/api/torrent/list", 17) || !strncmp(p, "/api/iptv_channels", 18);
}

static void *conn_main(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_thread_normal(); /* b52: default priority (was 760 = starved behind the UI) */
    int fd = (int)(intptr_t)arg;
    { int sb = 1 << 20; setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof sb); setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sb, sizeof sb); } /* b52 */
    char req_line[160] = "";
    char path0[500] = "";
    { /* v100.96: smistamento proxy PegasusDL con MSG_PEEK (nessun consumo)
       * v101.109: timeout breve PRIMA del peek (connessioni speculative mute) */
        extern int pp_proxy_should_take(const char *path, const char *ua);
        extern void pp_proxy_conn(int fd);
        struct timeval ptv;
        char pk[600]; ssize_t pkn;
        ptv.tv_sec = 5; ptv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &ptv, sizeof(ptv));
        pkn = recv(fd, pk, sizeof(pk)-1, MSG_PEEK);
        if (pkn <= 0) { close(fd); goto out; }   /* connessione muta: via */
        if (pkn >= 17 && !memcmp(pk, "GET /__pp_health", 16)) { /* b52: the panel's own health check - answered at once, not logged */
            char drain[600]; (void)recv(fd, drain, sizeof drain, 0);
            static const char ok[] = "HTTP/1.0 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
            send(fd, ok, sizeof ok - 1, MSG_NOSIGNAL);
            close(fd); goto out;
        }
        if (pkn > 4) { pk[pkn]=0; char m0[8]={0}, p0[500]={0};
            /* v101.114: User-Agent dal peek */
            char ua0[300] = {0};
            { char *uah = strcasestr(pk, "User-Agent:");
              if (uah) {
                  char *ue = strstr(uah, "\r\n");
                  if (ue) {
                      size_t ul2 = (size_t)(ue - (uah + 11));
                      if (ul2 > sizeof(ua0) - 1) ul2 = sizeof(ua0) - 1;
                      memcpy(ua0, uah + 11, ul2); ua0[ul2] = 0;
                      while (ua0[0] == ' ') memmove(ua0, ua0 + 1, strlen(ua0));
                  }
              } }
            if (sscanf(pk, "%7s %499s", m0, p0) == 2) {
                snprintf(req_line, sizeof req_line, "%s %.140s", m0, p0);
                snprintf(path0, sizeof path0, "%s", p0);
            }
            if (m0[0] && pp_proxy_should_take(p0, ua0)) {
                pp_proxy_conn(fd);
                goto out;
            }
        }
    }

    {
        /* Un client che apre e non parla non deve tenere fermo il server. */
        struct timeval tv;
        tv.tv_sec = 60;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        struct timespec t0, t1;
        const int serial = webui_needs_serial(path0);
        /* v10.02: the touch pad polls the picture ~25 times a second - those requests filled the log (log #61: 20k
         * lines in minutes) and slowed everything down; they are logged only when slow */
        /* v1.005 b38: "/status " (with a space) never matched - the phone panel sends "GET /status" with no HTTP version,
         * so every poll wrote 2 lines (build 36: 490 lines, 18% of the session log). The parsed path is compared now. */
        const int quiet = strstr(req_line, "/api/emu/frame") || strstr(req_line, "/api/pad") || strstr(req_line, "/status ") ||
                          strcmp(path0, "/status") == 0 || strncmp(path0, "/status?", 8) == 0;
        if (!quiet) pp_log_write("webui", "inizio", "%s", req_line[0] ? req_line : "?");
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (serial) pthread_mutex_lock(&g_serial_mtx);
        handle(fd);
        if (serial) pthread_mutex_unlock(&g_serial_mtx);
        close(fd);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        if (!quiet || ms > 2000) pp_log_write("webui", ms > 2000 ? "LENTA" : "fine", "%s (%ld ms)", req_line[0] ? req_line : "?", ms);
    }
out:
    pthread_mutex_lock(&g_conn_mtx);
    g_conn_active--;
    pthread_mutex_unlock(&g_conn_mtx);
    return NULL;
}

static void *server_thread(void *arg)
{
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_thread_server(); /* b52: wakes only on a connection (was 760: never ran behind a busy UI) */
    (void)arg;
    pp_log_write("webui", "server", "in ascolto su %s (fd %d, priorita' accept 600, richieste 700)", g_url, g_listen);

    while (1) {
        struct sockaddr_in cli;
        socklen_t clen = sizeof(cli);
        int fd, listen_fd;

        pthread_mutex_lock(&g_mtx);
        listen_fd = g_run ? g_listen : -1;
        pthread_mutex_unlock(&g_mtx);
        if (listen_fd < 0)
            break;

        fd = accept(listen_fd, (struct sockaddr *)&cli, &clen);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED || errno == EAGAIN)
                continue;
            /* b52: after rest mode / a network change the listening socket goes bad (errno 163 after hours of uptime) and
             * the panel used to stop for good. Rebuild it in place and keep serving. */
            const int e0 = errno;
            int stopped;
            pthread_mutex_lock(&g_mtx); stopped = !g_run || g_listen != listen_fd; pthread_mutex_unlock(&g_mtx);
            if (stopped) break;   /* pp_webui_stop or the health check closed it on purpose */
            pp_log_write("webui", "server", "accept fallita (errno %d): ricreo il socket in ascolto", e0);
            close(listen_fd);
            for (int tries = 1; ; ++tries) {
                sleep(tries < 5 ? 2 : 10);
                pthread_mutex_lock(&g_mtx); stopped = !g_run; pthread_mutex_unlock(&g_mtx);
                if (stopped) break;
                int nfd = socket(AF_INET, SOCK_STREAM, 0), yes2 = 1;
                if (nfd < 0) continue;
                setsockopt(nfd, SOL_SOCKET, SO_REUSEADDR, &yes2, sizeof yes2);
                struct sockaddr_in na; memset(&na, 0, sizeof na);
                na.sin_family = AF_INET; na.sin_addr.s_addr = htonl(INADDR_ANY); na.sin_port = htons((uint16_t)(g_health_port > 0 ? g_health_port : PP_WEBUI_PORT));
                if (bind(nfd, (struct sockaddr *)&na, sizeof na) != 0 || listen(nfd, 32) != 0) {
                    if (tries % 6 == 1) pp_log_write("webui", "server", "nuovo socket non ancora disponibile (errno %d, tentativo %d)", errno, tries);
                    close(nfd); continue;
                }
                char nip[64];
                pthread_mutex_lock(&g_mtx);
                g_listen = nfd;
                if (find_local_ip(nip, sizeof nip) == 0) { snprintf(pp_webui_ip, sizeof pp_webui_ip, "%s", nip);
                    snprintf(g_url, sizeof g_url, "http://%s:%d", nip, g_health_port > 0 ? g_health_port : PP_WEBUI_PORT); }
                pthread_mutex_unlock(&g_mtx);
                pp_log_write("webui", "server", "di nuovo in ascolto su %s (fd %d, tentativo %d)", g_url, nfd, tries);
                break;
            }
            continue;
        }
        {
            char ipb[32] = "?";
            inet_ntop(AF_INET, &cli.sin_addr, ipb, sizeof ipb);
            static char last_ip[32] = ""; /* v10.02: once per client, not per request */
            if (strcmp(ipb, "127.0.0.1") != 0 && strcmp(last_ip, ipb) != 0) { pp_log_write("webui", "conn", "connessione da %s", ipb); snprintf(last_ip, sizeof last_ip, "%s", ipb); }
        }

        int busy = 1;
        for (int waited = 0; waited <= 3000; waited += 50) { /* v8.05: attesa del turno (max 3 s) */
            pthread_mutex_lock(&g_conn_mtx);
            busy = g_conn_active >= WEBUI_MAX_CONN;
            if (!busy) g_conn_active++;
            pthread_mutex_unlock(&g_conn_mtx);
            if (!busy) break;
            usleep(50 * 1000);
        }
        if (busy) {
            static const char k503[] = "HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(fd, k503, sizeof(k503) - 1, MSG_NOSIGNAL);
            close(fd);
            pp_log_write("webui", "conn", "troppe connessioni contemporanee: 503");
            continue;
        }
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 2 * 1024 * 1024); /* resolve/fetch fanno TLS */
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        const int rc = pthread_create(&t, &at, conn_main, (void *)(intptr_t)fd);
        pthread_attr_destroy(&at);
        if (rc != 0) {
            pthread_mutex_lock(&g_conn_mtx);
            g_conn_active--;
            pthread_mutex_unlock(&g_conn_mtx);
            pp_log_write("webui", "conn", "thread non creato (%d): connessione chiusa", rc);
            close(fd);
        }
    }

    pthread_mutex_lock(&g_mtx);
    if (g_listen >= 0) {
        close(g_listen);
        g_listen = -1;
    }
    g_run = 0;
    g_started = 0;
    g_url[0] = 0;
    pthread_mutex_unlock(&g_mtx);
    return NULL;
}


/* b52: health check - every 20 s the panel connects to itself on 127.0.0.1 and asks /__pp_health (answered in conn_main
 * without logging). Two misses in a row = the listening socket is not served: log why and rebuild it. The TCP handshake
 * completes in the kernel even when accept() never runs, so a starved or broken accept loop shows up as a read timeout. */
static int health_once(int port) {
    int c = socket(AF_INET, SOCK_STREAM, 0);
    if (c < 0) return -1;
    struct timeval tv = {3, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7f000001);
    int ok = -2;
    if (connect(c, (struct sockaddr *)&a, sizeof a) == 0) {
        static const char q[] = "GET /__pp_health HTTP/1.0\r\n\r\n";
        char r[256]; ssize_t n = 0, t = 0;
        if (send(c, q, sizeof q - 1, MSG_NOSIGNAL) == (ssize_t)(sizeof q - 1)) {
            while (t < (ssize_t)sizeof r - 1 && (n = recv(c, r + t, sizeof r - 1 - t, 0)) > 0) t += n;
            r[t > 0 ? t : 0] = 0;
            ok = (t > 0 && strstr(r, "\r\n\r\nok")) ? 0 : -3;
        } else ok = -4;
    }
    close(c);
    return ok;
}
static void *health_thread(void *arg) {
    extern void pp_log_write(const char*, const char*, const char*, ...);
    (void)arg;
    pp_thread_server();
    int misses = 0, restarts = 0;
    sleep(10);
    for (;;) {
        sleep(20);
        int started, lfd;
        pthread_mutex_lock(&g_mtx); started = g_started; lfd = g_listen; pthread_mutex_unlock(&g_mtx);
        if (!started || g_health_port <= 0) continue;
        const int r = health_once(g_health_port);
        if (r == 0) { if (misses) pp_log_write("webui", "health", "the panel answers again"); misses = 0; continue; }
        ++misses;
        struct stat st; const int fs = fstat(lfd, &st);
        struct sockaddr_in sa; socklen_t sl = sizeof sa; memset(&sa, 0, sizeof sa);
        const int gs = getsockname(lfd, (struct sockaddr *)&sa, &sl);
        pp_log_write("webui", "health", "no answer from the panel (result %d, errno %d): listen fd %d, fstat %d socket %d, port %d, active connections %d",
                     r, errno, lfd, fs, fs == 0 ? (int)S_ISSOCK(st.st_mode) : -1, gs == 0 ? (int)ntohs(sa.sin_port) : -1, g_conn_active);
        if (misses < 2) continue;
        if (restarts >= 5) { if (misses == 2) pp_log_write("webui", "health", "the panel still does not answer after 5 rebuilds - giving up"); continue; }
        ++restarts; misses = 0;
        pp_log_write("webui", "health", "rebuilding the listening socket (%d)", restarts);
        pthread_mutex_lock(&g_mtx);
        int fd = g_listen; g_run = 0; g_listen = -1; g_started = 0;
        pthread_mutex_unlock(&g_mtx);
        if (fd >= 0) { shutdown(fd, SHUT_RDWR); close(fd); }
        sleep(1);
        const int rc = pp_webui_start(g_health_port);
        pp_log_write("webui", "health", "panel restarted: %s", rc == 0 ? "ok" : "failed");
    }
    return NULL;
}

int pp_webui_start(int port)
{
    struct sockaddr_in addr;
    pthread_t t;
    char ip[64];
    int fd, yes = 1;

    pthread_mutex_lock(&g_mtx);
    if (g_started) {
        pthread_mutex_unlock(&g_mtx);
        return 0;
    }
    pthread_mutex_unlock(&g_mtx);

    mkdir(PS_PLAY_DATA, 0777);
    mkdir(PS_PLAY_PAY, 0777);
    mkdir(PS_PLAY_IPTV, 0777);
    mkdir(PS_PLAY_CFG, 0777);
    mkdir(PS_PLAY_CFG "/backgrounds", 0777);
    mkdir(PS_PLAY_DATA "/torrents", 0777);

    signal(SIGPIPE, SIG_IGN);

    if (port <= 0)
        port = PP_WEBUI_PORT;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(fd, 32) != 0) {
        /* v101.97: NON scrivere pp_webui_ip con l'indirizzo di un socket
         * non bindato (0.0.0.0): i QR deep-link leggono quel globale. */
        { FILE *lf = fopen("/data/ps_play/logs/webui_error.log", "a");
          if (lf) { fputs("[WEBUI] bind failed su 2124 (porta occupata?)\n", lf); fclose(lf); } }
        { extern void pp_log_write(const char*, const char*, const char*, ...);
          pp_log_write("webui", "server", "bind sulla porta %d fallita (errno %d): WebUI non disponibile", port, errno); }
        close(fd);
        return -1;
    }

    if (find_local_ip(ip, sizeof(ip)) != 0)
        snprintf(ip, sizeof(ip), "0.0.0.0");
    else
        snprintf(pp_webui_ip, sizeof(pp_webui_ip), "%s", ip);

    pthread_mutex_lock(&g_mtx);
    g_listen = fd;
    g_run = 1;
    g_started = 1;
    g_qhead = g_qtail = 0;
    snprintf(g_url, sizeof(g_url), "http://%s:%d", ip, port);
    pthread_mutex_unlock(&g_mtx);

    /* v101.107: stack 2MB — /api/resolve + /api/resolve_done chiamano
     * pp_resolve/pp_fetch (handshake mbedTLS): con lo stack di default
     * andava in overflow -> kernel panic (nota analoga in pp_dl_engine.c). */
    pthread_attr_t sattr; pthread_attr_init(&sattr);
    pthread_attr_setstacksize(&sattr, 2 * 1024 * 1024);
    int pcr = pthread_create(&t, &sattr, server_thread, NULL);
    pthread_attr_destroy(&sattr);
    if (pcr != 0) {
        pthread_mutex_lock(&g_mtx);
        close(fd);
        g_listen = -1;
        g_run = 0;
        g_started = 0;
        g_url[0] = 0;
        pthread_mutex_unlock(&g_mtx);
        return -1;
    }
    pthread_detach(t);
    g_health_port = port;
    { static int health_started = 0; /* b52 */
      if (!health_started) { pthread_t ht; pthread_attr_t ha; pthread_attr_init(&ha); pthread_attr_setstacksize(&ha, 256 * 1024);
        if (pthread_create(&ht, &ha, health_thread, NULL) == 0) { pthread_detach(ht); health_started = 1; } pthread_attr_destroy(&ha); } }
    return 0;
}

void pp_webui_stop(void)
{
    int fd;

    pthread_mutex_lock(&g_mtx);
    g_run = 0;
    fd = g_listen;
    g_listen = -1;
    g_started = 0;
    g_url[0] = 0;
    pthread_mutex_unlock(&g_mtx);

    /* chiudere il socket in ascolto sblocca accept() nel thread */
    if (fd >= 0)
        close(fd);
}

int pp_webui_running(void)
{
    int r;
    pthread_mutex_lock(&g_mtx);
    r = g_started;
    pthread_mutex_unlock(&g_mtx);
    return r;
}

const char *pp_webui_url(void)
{
    /* v101.104: IP stale dal boot (rete non pronta)? Ritenta adesso. */
    if (!g_url[0] || !strncmp(g_url, "http://0.0.0.0", 14))
        pp_webui_refresh_ip();
    return g_url;
}
