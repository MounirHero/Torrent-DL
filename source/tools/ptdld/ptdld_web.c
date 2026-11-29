/* ptdld - Torrent & DL's web panel (port 7777), PIN, settings and search.
 *
 * The panel lives in the background ELF, not in the app: phones and PCs add and follow downloads even with the app
 * closed. Every /api/ call needs the PIN shown on the PS5 (cookie "ptdlpin", or ?pin= in the QR's link).
 *   GET  /                 the panel (web/index.html, embedded at build time)
 *   GET  /api/state        the queue (direct links and torrents), settings, free space
 *   POST /api/add          url=<link or magnet>&dir=<folder>   no folder: magnets -> the torrents' default folder
 *                          (/data/torrent), the rest -> the links' default (/data/download); any file type
 *   POST /api/torrent      body = a .torrent file (X-Filename header, percent-encoded; X-Dir = the folder, optional)
 *   POST /api/upload       body = any file, any size (X-Filename, X-Dir): streamed to the folder, listed as finished
 *   GET  /api/dirs         path=<folder>: its folders; no path: the places to start from and the recent folders
 *   POST /api/mkdir        parent=<folder>&name=<new folder>
 *   POST /api/cmd          verb=pause|resume|cancel|remove|clear&id=<n or t<slot>>
 *   POST /api/settings     max_dl, max_tr, cap (kB/s, 0 = none), prowlarr[_key], jackett[_key], src_* on/off, prowlarr_on,
 *                          jackett_on, ask_dir (the app asks for a folder each time), dir_dl, dir_tr (the default folders)
 *   POST /api/sources      action=add|del|toggle with name,url,key,on  (manage custom Torznab sources)
 *   GET  /api/search       q=<text>   (every enabled source: the integrated free ones + any Torznab you add)
 * The app uses the control port (7778) for the same things: PIN, NEWPIN, SETTINGS, SET, SRCLIST, SRCADD, SRCDEL,
 * SRCTOGGLE, SEARCH, ADD2, ADD2P, ADD3 / ADD3P (to a chosen folder), DIRS, MKDIR. Folders are the console's /data and
 * its USB and extended-storage drives, nothing else (ptdl_dir_ok). Search ships with Torrents-CSV, The Pirate Bay, YTS, EZTV and NYAA built in. */
#include "pp_dl_engine.h"
#include "pp_bt_download.h"
#include "ptdld_sources.h"
#include "ptdld_cloud.h"
#include <arpa/inet.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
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
/* Search uses the integrated free providers (Torrents-CSV, The Pirate Bay, YTS, EZTV, NYAA)
 * out of the box; Prowlarr, Jackett and any user-added Torznab sources are optional extras.
 * Each source carries an on/off flag so it can be enabled or disabled from the panel or the app. */
/* Where downloads go: the default folder for links and the one for torrents, whether the app asks every time, and the
 * folders chosen last (newest first), offered again by the app and the panel. */
#define PTDL_RECENT_MAX 6
typedef struct
{
    int max_dl, max_tr, cap;
    ptdl_srccfg src;
    int ask_dir;
    int conns, dns;   /* connections per download by link (1-16); DNS: 0 the network's, 1 Cloudflare, 2 Google, 3 Quad9 */
    int cloud_tr, cloud_links;   /* torrents through a connected cloud account; hosters' links unlocked by it */
    int pick_files, seq;         /* a new torrent waits for its files to be chosen; its pieces come in order */
    char dir_dl[256], dir_tr[256];
    char recent[PTDL_RECENT_MAX][256];
    int recent_n;
} ptdl_cfg;
static ptdl_cfg g_cfg = {.max_dl = 3, .max_tr = 3, .cap = 0,
                         .src = {.tcsv = 1, .tpb = 1, .yts = 1, .eztv = 1, .nyaa = 1, .prowlarr_on = 1, .jackett_on = 1},
                         .ask_dir = 1, .conns = 8, .dns = 1, .cloud_tr = 1, .cloud_links = 1, .pick_files = 0, .seq = 0,
                         .dir_dl = DIR_DL, .dir_tr = DIR_TR};
static char g_pin[8] = "";
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

static void cfg_save(void)
{
    FILE *f = fopen(PPDL_DIR "/settings.txt", "wb");
    if (!f) return;
    const ptdl_srccfg *s = &g_cfg.src;
    fprintf(f, "max_dl=%d\nmax_tr=%d\ncap=%d\nprowlarr=%s\nprowlarr_key=%s\njackett=%s\njackett_key=%s\n", g_cfg.max_dl, g_cfg.max_tr,
            g_cfg.cap, s->prowlarr, s->prowlarr_key, s->jackett, s->jackett_key);
    fprintf(f, "src_tcsv=%d\nsrc_tpb=%d\nsrc_yts=%d\nsrc_eztv=%d\nsrc_nyaa=%d\nprowlarr_on=%d\njackett_on=%d\n",
            s->tcsv, s->tpb, s->yts, s->eztv, s->nyaa, s->prowlarr_on, s->jackett_on);
    for (int i = 0; i < s->custom_n && i < PTDL_CUSTOM_MAX; ++i)   /* one line per custom source: name|url|key|on */
        fprintf(f, "custom=%s|%s|%s|%d\n", s->custom[i].name, s->custom[i].url, s->custom[i].key, s->custom[i].on);
    fprintf(f, "ask_dir=%d\ndir_dl=%s\ndir_tr=%s\nconns=%d\ndns=%d\n", g_cfg.ask_dir, g_cfg.dir_dl, g_cfg.dir_tr, g_cfg.conns, g_cfg.dns);
    fprintf(f, "cloud_tr=%d\ncloud_links=%d\npick_files=%d\nseq=%d\n", g_cfg.cloud_tr, g_cfg.cloud_links, g_cfg.pick_files, g_cfg.seq);
    for (int i = g_cfg.recent_n - 1; i >= 0; --i)   /* oldest first: loading puts each one in front again */
        fprintf(f, "recent=%s\n", g_cfg.recent[i]);
    fclose(f);
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void cfg_apply(void)
{
    pp_dl_set_max_active(g_cfg.max_dl);
    pp_dl_set_speed_cap(g_cfg.cap);
    pp_dl_set_connections(g_cfg.conns);
    extern void ptdl_dns_set(int which);
    ptdl_dns_set(g_cfg.dns);
    ptdl_cloud_set_opts(g_cfg.cloud_tr, g_cfg.cloud_links);
    pp_bt_dl_set_defaults(g_cfg.seq, g_cfg.pick_files);
}
/* append a custom source from a "name|url|key|on" record (used by load and by the add endpoint) */
static int custom_add(const char *name, const char *url, const char *key, int on)
{
    ptdl_srccfg *s = &g_cfg.src;
    if (!url || !*url) return -1;
    for (int i = 0; i < s->custom_n; ++i)             /* same name updates the existing one */
        if (!strcasecmp(s->custom[i].name, name ? name : ""))
        {
            snprintf(s->custom[i].url, sizeof s->custom[i].url, "%s", url);
            snprintf(s->custom[i].key, sizeof s->custom[i].key, "%s", key ? key : "");
            s->custom[i].on = on;
            return i;
        }
    if (s->custom_n >= PTDL_CUSTOM_MAX) return -1;
    ptdl_custom *c = &s->custom[s->custom_n];
    snprintf(c->name, sizeof c->name, "%s", name && *name ? name : "Custom");
    snprintf(c->url, sizeof c->url, "%s", url);
    snprintf(c->key, sizeof c->key, "%s", key ? key : "");
    c->on = on;
    return s->custom_n++;
}
/* ------------------------------------------------------------------ folders a download may go to */
/* Only the console's own storage and its external drives, and only a plain absolute path: no "." or ".." part, no
 * empty part, nothing exFAT refuses. The panel sends paths from a browser: a path is never taken on trust. */
static int dir_root_len(const char *p)
{   /* the length of the drive part: "/data", "/mnt/usb0".."/mnt/usb7", "/mnt/ext0".."/mnt/ext1"; 0 = not a drive */
    if (!strncmp(p, "/data", 5) && (p[5] == 0 || p[5] == '/')) return 5;
    if ((!strncmp(p, "/mnt/usb", 8) && p[8] >= '0' && p[8] <= '7') || (!strncmp(p, "/mnt/ext", 8) && p[8] >= '0' && p[8] <= '1'))
        return p[9] == 0 || p[9] == '/' ? 9 : 0;
    return 0;
}
int ptdl_dir_ok(const char *p)
{
    if (!p || !dir_root_len(p) || strlen(p) >= 240) return 0;
    for (const char *c = p; *c; ++c)
    {
        const unsigned char u = (unsigned char)*c;
        if (u < 32 || strchr("\\<>:\"|?*", u)) return 0;
        if (u == '/')
        {
            if (c[1] == 0 || c[1] == '/') return 0;                                    /* "a/" or "a//b" */
            if (c[1] == '.' && (c[2] == 0 || c[2] == '/' || (c[2] == '.' && (c[3] == 0 || c[3] == '/')))) return 0;
        }
    }
    return 1;
}
/* the folder a download goes to: the one asked for when it is allowed, the default otherwise */
static void dir_pick(const char *asked, int torrent, char *out, size_t cap)
{
    if (asked && *asked && ptdl_dir_ok(asked)) snprintf(out, cap, "%s", asked);
    else snprintf(out, cap, "%s", torrent ? g_cfg.dir_tr : g_cfg.dir_dl);
}
/* a folder just used goes to the front of the recent ones */
static void recent_note(const char *dir)
{
    if (!ptdl_dir_ok(dir)) return;
    int at = -1;
    for (int i = 0; i < g_cfg.recent_n; ++i) if (!strcmp(g_cfg.recent[i], dir)) { at = i; break; }
    if (at == 0) return;
    if (at < 0) at = g_cfg.recent_n < PTDL_RECENT_MAX ? g_cfg.recent_n++ : PTDL_RECENT_MAX - 1;
    for (int i = at; i > 0; --i) memcpy(g_cfg.recent[i], g_cfg.recent[i - 1], sizeof g_cfg.recent[i]);
    snprintf(g_cfg.recent[0], sizeof g_cfg.recent[0], "%s", dir);
}
static long long dir_free(const char *dir)
{
    struct statvfs vs;
    return statvfs(dir, &vs) == 0 ? (long long)vs.f_bavail * (long long)(vs.f_frsize ? vs.f_frsize : vs.f_bsize) : -1;
}
/* is an external drive there? Its mount point exists without a drive too: mounted = another device than /mnt */
static int drive_mounted(const char *mp)
{
    struct stat a, b;
    return stat(mp, &a) == 0 && S_ISDIR(a.st_mode) && stat("/mnt", &b) == 0 && a.st_dev != b.st_dev;
}
static int name_cmp(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
/* The places to start from (path ""), or the folders inside one path. Each line goes to emit():
 *   place \t <path> \t <label> \t <free bytes>      recent \t <path>
 *   ok \t <path> \t <free bytes>   then   dir \t <name>   (sorted, hidden ones left out)      err \t <why>
 * Shared by the control port (the app) and /api/dirs (the panel). */
static void dirs_list(const char *path, void (*emit)(void *, const char *), void *ctx)
{
    char ln[700];
    if (!path || !*path)
    {
        char dl[256], tr[256];
        pthread_mutex_lock(&g_mx); snprintf(dl, sizeof dl, "%s", g_cfg.dir_dl); snprintf(tr, sizeof tr, "%s", g_cfg.dir_tr); pthread_mutex_unlock(&g_mx);
        /* free space where the default folder is (a default on a USB drive counts that drive), or /data before it exists */
        const long long fdl = dir_free(dl), ftr = dir_free(tr);
        snprintf(ln, sizeof ln, "place\t%s\tDownloads (links)\t%lld", dl, fdl >= 0 ? fdl : dir_free("/data")); emit(ctx, ln);
        snprintf(ln, sizeof ln, "place\t%s\tTorrents\t%lld", tr, ftr >= 0 ? ftr : dir_free("/data")); emit(ctx, ln);
        snprintf(ln, sizeof ln, "place\t/data\tConsole storage (/data)\t%lld", dir_free("/data")); emit(ctx, ln);
        for (int k = 0; k < 10; ++k)
        {
            char mp[16]; snprintf(mp, sizeof mp, k < 8 ? "/mnt/usb%d" : "/mnt/ext%d", k < 8 ? k : k - 8);
            if (!drive_mounted(mp)) continue;
            snprintf(ln, sizeof ln, "place\t%s\t%s %d (%s)\t%lld", mp, k < 8 ? "USB drive" : "Extended storage", (k < 8 ? k : k - 8) + 1, mp, dir_free(mp));
            emit(ctx, ln);
        }
        pthread_mutex_lock(&g_mx);
        for (int i = 0; i < g_cfg.recent_n; ++i) { snprintf(ln, sizeof ln, "recent\t%s", g_cfg.recent[i]); emit(ctx, ln); }
        pthread_mutex_unlock(&g_mx);
        return;
    }
    if (!ptdl_dir_ok(path)) { emit(ctx, "err\tthis folder cannot be used"); return; }
    DIR *d = opendir(path);
    if (!d)
    {   /* a default folder that was never created yet: it is made when the first download goes there */
        struct stat st;
        if (stat(path, &st) != 0) { snprintf(ln, sizeof ln, "ok\t%s\t%lld", path, dir_free(dir_root_len(path) == 5 ? "/data" : path)); emit(ctx, ln); return; }
        emit(ctx, "err\tthe folder cannot be opened"); return;
    }
    snprintf(ln, sizeof ln, "ok\t%s\t%lld", path, dir_free(path)); emit(ctx, ln);
    enum { kMax = 400 };
    char (*names)[256] = malloc(sizeof(*names) * kMax); int n = 0;
    for (struct dirent *e; names && n < kMax && (e = readdir(d));)
    {
        if (e->d_name[0] == '.') continue;
        char full[600]; struct stat st;
        snprintf(full, sizeof full, "%s/%s", path, e->d_name);
        const int isdir = e->d_type == DT_DIR || (e->d_type == DT_UNKNOWN && stat(full, &st) == 0 && S_ISDIR(st.st_mode));
        if (isdir && strlen(e->d_name) < 256) snprintf(names[n++], 256, "%s", e->d_name);
    }
    closedir(d);
    if (names)
    {
        qsort(names, (size_t)n, sizeof(*names), name_cmp);
        for (int i = 0; i < n; ++i) { snprintf(ln, sizeof ln, "dir\t%s", names[i]); emit(ctx, ln); }
        free(names);
    }
}
/* a new folder inside one that can be used; its name is a plain name */
static int dir_make(const char *parent, const char *name, char *out, size_t cap)
{
    if (!ptdl_dir_ok(parent) || !name || !*name || strlen(name) > 120 || name[0] == '.' || strchr(name, '/')) return -1;
    snprintf(out, cap, "%s/%s", parent, name);
    if (!ptdl_dir_ok(out)) return -1;
    pp_mkdir_p(out);
    struct stat st;
    return stat(out, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

static void cfg_set(const char *k, const char *v)
{
    ptdl_srccfg *s = &g_cfg.src;
    if (!strcmp(k, "max_dl")) g_cfg.max_dl = clampi(atoi(v), 1, 5);
    else if (!strcmp(k, "max_tr")) g_cfg.max_tr = clampi(atoi(v), 1, PP_BT_SLOTS);   /* the torrent engine has PP_BT_SLOTS slots */
    else if (!strcmp(k, "cap")) g_cfg.cap = clampi(atoi(v), 0, 1000000);
    else if (!strcmp(k, "prowlarr")) snprintf(s->prowlarr, sizeof s->prowlarr, "%s", v);
    else if (!strcmp(k, "prowlarr_key")) snprintf(s->prowlarr_key, sizeof s->prowlarr_key, "%s", v);
    else if (!strcmp(k, "jackett")) snprintf(s->jackett, sizeof s->jackett, "%s", v);
    else if (!strcmp(k, "jackett_key")) snprintf(s->jackett_key, sizeof s->jackett_key, "%s", v);
    else if (!strcmp(k, "src_tcsv")) s->tcsv = atoi(v) != 0;
    else if (!strcmp(k, "src_tpb")) s->tpb = atoi(v) != 0;
    else if (!strcmp(k, "src_yts")) s->yts = atoi(v) != 0;
    else if (!strcmp(k, "src_eztv")) s->eztv = atoi(v) != 0;
    else if (!strcmp(k, "src_nyaa")) s->nyaa = atoi(v) != 0;
    else if (!strcmp(k, "prowlarr_on")) s->prowlarr_on = atoi(v) != 0;
    else if (!strcmp(k, "jackett_on")) s->jackett_on = atoi(v) != 0;
    else if (!strcmp(k, "ask_dir")) g_cfg.ask_dir = atoi(v) != 0;
    else if (!strcmp(k, "conns")) g_cfg.conns = clampi(atoi(v), 1, 16);
    else if (!strcmp(k, "dns")) g_cfg.dns = clampi(atoi(v), 0, 3);
    else if (!strcmp(k, "cloud_tr")) g_cfg.cloud_tr = atoi(v) != 0;
    else if (!strcmp(k, "cloud_links")) g_cfg.cloud_links = atoi(v) != 0;
    else if (!strcmp(k, "pick_files")) g_cfg.pick_files = atoi(v) != 0;
    else if (!strcmp(k, "seq")) g_cfg.seq = atoi(v) != 0;
    else if (!strcmp(k, "dir_dl")) { if (ptdl_dir_ok(v)) snprintf(g_cfg.dir_dl, sizeof g_cfg.dir_dl, "%s", v); }
    else if (!strcmp(k, "dir_tr")) { if (ptdl_dir_ok(v)) snprintf(g_cfg.dir_tr, sizeof g_cfg.dir_tr, "%s", v); }
    else if (!strcmp(k, "recent")) recent_note(v);
    else if (!strcmp(k, "custom"))
    {   /* "name|url|key|on" */
        char tmp[800]; snprintf(tmp, sizeof tmp, "%s", v);
        char *p1 = strchr(tmp, '|'), *p2 = p1 ? strchr(p1 + 1, '|') : NULL, *p3 = p2 ? strchr(p2 + 1, '|') : NULL;
        if (p1 && p2) { *p1 = *p2 = 0; if (p3) *p3 = 0; custom_add(tmp, p1 + 1, p2 + 1, p3 ? atoi(p3 + 1) != 0 : 1); }
    }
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
static const char *dl_state(int st)
{   /* pp_dl_engine's states, as words */
    static const char *k[] = {"queued", "active", "paused", "done", "error", "canceled"};
    return st >= 0 && st < 6 ? k[st] : "unknown";
}

/* ------------------------------------------------------------------ adding: >= 1000 = a torrent slot (1000 + slot) */
/* ------------------------------------------------------------------ links to .torrent files */
/* A link to a .torrent file (or to an indexer's download address, which answers with one, or sends to a magnet) is a
 * torrent to start, not a file to keep: it used to be downloaded as a plain file and nothing else happened. */
static int str_ends_ci(const char *s, size_t n, const char *end)
{
    const size_t m = strlen(end);
    return n >= m && !strncasecmp(s + n - m, end, m);
}
static int looks_like_torrent_link(const char *url)
{
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) return 0;
    const size_t path_n = strcspn(url, "?#");
    if (str_ends_ci(url, path_n, ".torrent")) return 1;
    if (strstr(url, "jackett_apikey=")) return 1;                                   /* Jackett's /dl/ links */
    if (strcasestr(url, "/download") && strcasestr(url, "apikey=")) return 1;      /* Prowlarr's download links */
    return strcasestr(url + path_n, ".torrent") != NULL;                             /* ...?file=name.torrent */
}
typedef struct { char *p; size_t n, cap; int too_big; } tbuf;
static size_t tbuf_write(void *ptr, size_t sz, size_t nm, void *ud)
{
    tbuf *b = ud; const size_t k = sz * nm;
    if (b->n + k > (16u << 20)) { b->too_big = 1; return 0; }                       /* no .torrent is this big */
    if (b->n + k + 1 > b->cap) { size_t c = b->cap ? b->cap * 2 : 65536; while (c < b->n + k + 1) c *= 2; char *q = realloc(b->p, c); if (!q) return 0; b->p = q; b->cap = c; }
    memcpy(b->p + b->n, ptr, k); b->n += k; b->p[b->n] = 0;
    return k;
}
/* Fetches a link that should be a torrent. 1 = a .torrent, in *out (*on), 2 = a magnet, in magnet, 0 = something
 * else (it is then downloaded as a plain file). Redirects are followed by hand: an indexer may send to a magnet. */
static int fetch_torrent_link(const char *url_in, tbuf *out, char *magnet, size_t mcap, char *ctype, size_t ccap)
{
    char url[4096]; snprintf(url, sizeof url, "%s", url_in);
    ctype[0] = 0;
    for (int hop = 0; hop < 6; ++hop)
    {
        CURL *c = curl_easy_init();
        if (!c) return 0;
        tbuf b = {0};
        curl_easy_setopt(c, CURLOPT_URL, url);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, tbuf_write);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 40L);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
        curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (PlayStation 5; TorrentDL/1.0)");
        const CURLcode rc = curl_easy_perform(c);
        long code = 0; char *loc = NULL, *ct = NULL;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &loc);
        curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &ct);
        char next[4096] = "";
        if (loc) snprintf(next, sizeof next, "%s", loc);
        if (ct) snprintf(ctype, ccap, "%s", ct);
        curl_easy_cleanup(c);
        if (rc == CURLE_OK && code >= 300 && code < 400 && next[0])
        {
            free(b.p);
            if (!strncasecmp(next, "magnet:", 7)) { snprintf(magnet, mcap, "%s", next); return 2; }
            snprintf(url, sizeof url, "%s", next);
            continue;
        }
        /* a torrent is a bencoded dictionary with an "info" dictionary in it */
        int has_info = 0;
        for (size_t i = 0; b.p && i + 7 <= b.n && !has_info; ++i) has_info = !memcmp(b.p + i, "4:infod", 7);
        if (rc == CURLE_OK && code == 200 && b.n > 10 && b.p[0] == 'd' && has_info) { *out = b; return 1; }
        ppdl_log("web: %s did not give a torrent (curl %d, HTTP %ld, %zu bytes%s, %s)", url, (int)rc, code, b.n, b.too_big ? ", too big" : "", ctype[0] ? ctype : "no type");
        free(b.p);
        return 0;
    }
    return 0;
}
/* A .torrent on disk: to the cloud when a connected account takes torrents (its magnet, the file kept for the way back
 * to the torrent engine), otherwise to the torrent engine. A slot (>= 0), 2000 + a cloud job, or -1. */
static int torrent_file_start(const char *path, const char *dir, const char *label, int paused)
{
    FILE *f = fopen(path, "rb");
    if (f)
    {
        static unsigned char buf[16 << 20]; static pthread_mutex_t bm = PTHREAD_MUTEX_INITIALIZER;
        pthread_mutex_lock(&bm);
        const size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        char mag[2048];
        const int ok = ptdl_cloud_magnet_of(buf, n, mag, sizeof mag) == 0;
        pthread_mutex_unlock(&bm);
        if (ok) { const int j = ptdl_cloud_try(mag, path, dir, label, paused); if (j >= 0) return 2000 + j; }
    }
    const int sl = pp_bt_dl_start_torrent_file(path, dir);
    if (sl >= 0 && paused) pp_bt_dl_slot_pause(sl, 1);
    return sl;
}
typedef struct { char url[4096], label[256], dir[256]; int paused, chosen; } tlink;
static void *torrent_link_thread(void *arg)
{
    tlink *t = arg;
    tbuf b = {0}; char magnet[4096] = "", ct[128];
    const int r = fetch_torrent_link(t->url, &b, magnet, sizeof magnet, ct, sizeof ct);
    int sl = -1;
    char err[200] = "";
    if (r == 2) { const int j = ptdl_cloud_try(magnet, NULL, t->dir, t->label, t->paused); sl = j >= 0 ? 2000 + j : pp_bt_dl_start_magnet(magnet, t->dir); }
    else if (r == 1)
    {   /* kept in incoming/, like a .torrent sent from the panel: the torrent engine reads it from a file */
        static int seq; char path[400];
        pthread_mutex_lock(&g_mx); const int mine = ++seq; pthread_mutex_unlock(&g_mx);
        pp_mkdir_p(PPDL_DIR "/incoming");
        snprintf(path, sizeof path, PPDL_DIR "/incoming/link-%ld-%d.torrent", (long)time(NULL), mine);
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(b.p, 1, b.n, f); fclose(f); sl = torrent_file_start(path, t->dir, t->label, t->paused); }
    }
    free(b.p);
    if (r && sl < 0) pp_bt_dl_last_error(err, sizeof err);
    if (r == 2 && sl >= 0 && sl < 2000 && t->paused) pp_bt_dl_slot_pause(sl, 1);
    ppdl_log("web: torrent link -> %s (%s)%s%s", r == 2 ? "magnet" : r == 1 ? ".torrent" : "not a torrent: plain download", t->dir,
             sl >= 0 ? "" : r ? ", not started: " : "", sl >= 0 ? "" : err);
    if (!r)
    {   /* not a torrent after all: a file like any other */
        char d[256];   /* the torrents' folder was only a guess: with no folder chosen, a plain file goes with the links */
        pthread_mutex_lock(&g_mx); snprintf(d, sizeof d, "%s", t->chosen ? t->dir : g_cfg.dir_dl); pthread_mutex_unlock(&g_mx);
        pp_mkdir_p(d);
        const int id = pp_dl_add_ex(t->url, d, NULL, t->label, "PHONE", 1);
        if (id >= 0 && t->paused) pp_dl_pause(id);
    }
    free(t);
    return NULL;
}

/* dir: the folder chosen for it ("" = the default one for its kind); a chosen folder joins the recent ones.
 * paused: added paused ("Later" in the app). Answers an id (>= 1000: a torrent's slot + 1000), 0 for a link to a
 * torrent that is being fetched, -1 on failure. */
int ptdl_add_full(const char *url, const char *label, const char *dir, int paused)
{
    if (!url || !*url) return -1;
    const int tlinkish = looks_like_torrent_link(url);
    const int torrent = !strncasecmp(url, "magnet:", 7) || tlinkish;
    char d[256];
    pthread_mutex_lock(&g_mx);
    dir_pick(dir, torrent, d, sizeof d);
    if (dir && *dir && !strcmp(d, dir)) { recent_note(d); cfg_save(); }
    pthread_mutex_unlock(&g_mx);
    pp_mkdir_p(d);
    if (tlinkish)
    {   /* fetched away from the caller: the panel and the app are not kept waiting on a slow indexer */
        tlink *t = calloc(1, sizeof *t);
        if (!t) return -1;
        snprintf(t->url, sizeof t->url, "%s", url); snprintf(t->label, sizeof t->label, "%s", label ? label : ""); snprintf(t->dir, sizeof t->dir, "%s", d);
        t->paused = paused; t->chosen = dir && *dir && !strcmp(d, dir);
        pthread_t th;
        if (pthread_create(&th, NULL, torrent_link_thread, t) != 0) { free(t); return -1; }
        pthread_detach(th);
        ppdl_log("web: link to a torrent, fetching it (%s)", d);
        return 0;
    }
    if (torrent)
    {   /* a connected cloud account takes it first (ptdld_cloud.c); otherwise the torrent engine */
        const int cj = ptdl_cloud_try(url, NULL, d, label, paused);
        if (cj >= 0) { ppdl_log("web: magnet -> cloud job %d (%s)", cj, d); return 2000 + cj; }
        const int sl = pp_bt_dl_start_magnet(url, d);
        ppdl_log("web: magnet -> slot %d (%s)", sl, d);
        if (sl >= 0 && paused) pp_bt_dl_slot_pause(sl, 1);
        return sl < 0 ? -1 : 1000 + sl;
    }
    const int id = pp_dl_add_ex(url, d, NULL, label && *label ? label : "", "PHONE", 1);
    ppdl_log("web: link -> id %d (%s)", id, d);
    if (id >= 0 && paused) pp_dl_pause(id);
    return id;
}
int ptdl_add_to(const char *url, const char *label, const char *dir) { return ptdl_add_full(url, label, dir, 0); }
int ptdl_add(const char *url, const char *label) { return ptdl_add_to(url, label, ""); }

/* ------------------------------------------------------------------ the queue as JSON */
static void state_json(sbuf *b)
{
    static pp_dl_info items[64];
    const int n = pp_dl_list(items, 64);
    struct statvfs vs; long long free_b = statvfs("/data", &vs) == 0 ? (long long)vs.f_bavail * (long long)(vs.f_frsize ? vs.f_frsize : vs.f_bsize) : -1;
    const ptdl_srccfg *s = &g_cfg.src;
    {   /* whether the torrent port is open on the router (ptdld_portmap.c) */
        extern void ptdl_portmap_status(char *out, size_t cap);
        char pm[160]; ptdl_portmap_status(pm, sizeof pm);
        sb_printf(b, "{\"portmap\":");
        sb_json_str(b, pm);
        sb_printf(b, ",");
    }
    sb_printf(b, "\"pin_ok\":1,\"free\":%lld,\"settings\":{\"max_dl\":%d,\"max_tr\":%d,\"cap\":%d,\"prowlarr\":", free_b, g_cfg.max_dl, g_cfg.max_tr, g_cfg.cap);
    sb_json_str(b, s->prowlarr); sb_puts(b, ",\"jackett\":"); sb_json_str(b, s->jackett);
    sb_printf(b, ",\"prowlarr_key\":%d,\"jackett_key\":%d,\"ask_dir\":%d,\"conns\":%d,\"dns\":%d,\"cloud_tr\":%d,\"cloud_links\":%d,\"pick_files\":%d,\"seq\":%d,\"dir_dl\":",
              s->prowlarr_key[0] != 0, s->jackett_key[0] != 0, g_cfg.ask_dir, g_cfg.conns, g_cfg.dns, g_cfg.cloud_tr, g_cfg.cloud_links, g_cfg.pick_files, g_cfg.seq);
    sb_json_str(b, g_cfg.dir_dl); sb_puts(b, ",\"dir_tr\":"); sb_json_str(b, g_cfg.dir_tr); sb_puts(b, ",\"recent\":[");
    for (int i = 0; i < g_cfg.recent_n; ++i) { if (i) sb_puts(b, ","); sb_json_str(b, g_cfg.recent[i]); }
    sb_puts(b, "]},");
    /* the search sources, each with its on/off flag: built-ins, Prowlarr, Jackett, then the user's custom ones */
    sb_printf(b, "\"sources\":{\"tcsv\":%d,\"tpb\":%d,\"yts\":%d,\"eztv\":%d,\"nyaa\":%d,\"prowlarr_on\":%d,\"jackett_on\":%d,\"custom\":[",
              s->tcsv, s->tpb, s->yts, s->eztv, s->nyaa, s->prowlarr_on, s->jackett_on);
    for (int i = 0; i < s->custom_n && i < PTDL_CUSTOM_MAX; ++i)
    {
        sb_printf(b, "%s{\"name\":", i ? "," : ""); sb_json_str(b, s->custom[i].name);
        sb_puts(b, ",\"url\":"); sb_json_str(b, s->custom[i].url);
        sb_printf(b, ",\"key\":%d,\"on\":%d}", s->custom[i].key[0] != 0, s->custom[i].on);
    }
    sb_puts(b, "]},\"items\":[");
    int first = 1;
    for (int i = 0; i < n; ++i)
    {
        sb_printf(b, "%s{\"id\":\"%d\",\"kind\":\"dl\",\"state\":\"%s\",\"have\":%ld,\"total\":%ld,\"kbps\":%.0f,\"label\":", first ? "" : ",", items[i].id,
                  dl_state(items[i].state), items[i].have, items[i].total, (double)items[i].kbps);
        sb_json_str(b, items[i].label[0] ? items[i].label : items[i].url); sb_puts(b, ",\"dest\":"); sb_json_str(b, items[i].dest);
        sb_puts(b, ",\"src\":"); sb_json_str(b, items[i].source); sb_puts(b, ",\"err\":"); sb_json_str(b, items[i].err); sb_puts(b, "}");
        first = 0;
    }
    for (int sl = 0; sl < PP_BT_SLOTS; ++sl)
    {
        pp_bt_dl_status st; memset(&st, 0, sizeof st);
        if (pp_bt_dl_slot_status(sl, &st) != 0 || st.status == 0) continue;
        const char *s = st.paused ? "paused" : st.status == 5 ? "error" : st.status == 4 ? "seeding" : "active";
        sb_printf(b, "%s{\"id\":\"t%d\",\"kind\":\"bt\",\"state\":\"%s\",\"progress\":%d,\"peers\":%d,\"pieces\":%d,\"pieces_total\":%d,\"kbps\":%.0f,\"await\":%d,\"seq\":%d,\"label\":", first ? "" : ",",
                  sl, s, st.progress, st.peers_connected, st.pieces_done, st.pieces_total, (double)st.down_speed_kbps, st.await_pick, st.seq);
        const char *sp = pp_bt_dl_slot_stream_path(sl);   /* the torrent's file where it is being written, once known */
        sb_json_str(b, st.name[0] ? st.name : "torrent"); sb_puts(b, ",\"dest\":"); sb_json_str(b, sp && *sp ? sp : g_cfg.dir_tr);
        sb_puts(b, ",\"err\":"); sb_json_str(b, st.error_msg); sb_puts(b, "}");
        first = 0;
    }
    {   /* torrents the cloud is downloading (ptdld_cloud.c): ",{...},{...}" */
        char *cj = ptdl_cloud_jobs_json();
        if (cj && cj[0]) sb_puts(b, first ? cj + 1 : cj);
        free(cj);
    }
    sb_puts(b, "]}");
}

/* ------------------------------------------------------------------ search: integrated sources (+ optional Torznab) */
/* The providers and their JSON/RSS parsing live in ptdld_sources.c; this just
 * snapshots the current source settings and runs the shared engine over them. */
int ptdl_search(const char *q, ptdl_hit *out, int max)
{
    ptdl_srccfg s;
    pthread_mutex_lock(&g_mx); s = g_cfg.src; pthread_mutex_unlock(&g_mx);
    const int n = ptdl_sources_search(q, &s, out, max);
    ptdl_cloud_mark_cached(out, n);   /* what a connected cloud account already has: ready at once */
    ppdl_log("search: %d results for \"%s\"", n, q ? q : "");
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
        for (int sl = 0; sl < PP_BT_SLOTS; ++sl)
        {
            pp_bt_dl_status st; memset(&st, 0, sizeof st);
            if (pp_bt_dl_slot_status(sl, &st) != 0 || st.status == 0 || st.paused || st.status >= 4) continue;
            if (++active > g_cfg.max_tr) { pp_bt_dl_slot_pause(sl, 1); ppdl_log("torrents: slot %d paused (max %d at once)", sl, g_cfg.max_tr); }
        }
    }
    return NULL;
}

/* dirs_list() lines turned into JSON for the panel:
 *   places: {"places":[{"path","label","free"}...],"recent":[...]}     a folder: {"ok":1,"path","free","dirs":[...]} */
typedef struct { sbuf *b; int any, open, n; } dirs_json_ctx;
static void dirs_json_emit(void *vc, const char *ln)
{
    dirs_json_ctx *c = vc; sbuf *b = c->b;
    char tmp[700]; snprintf(tmp, sizeof tmp, "%s", ln);
    char *f[4] = {tmp, 0, 0, 0};
    for (int i = 1; i < 4; ++i) { char *t = f[i - 1] ? strchr(f[i - 1], '\t') : NULL; if (t) { *t = 0; f[i] = t + 1; } }
    const char *kind = f[0];
    if (!strcmp(kind, "err")) { sb_puts(b, c->any ? "," : ""); sb_puts(b, "\"ok\":0,\"err\":"); sb_json_str(b, f[1] ? f[1] : ""); c->any = 1; return; }
    if (!strcmp(kind, "ok")) { sb_puts(b, "\"ok\":1,\"path\":"); sb_json_str(b, f[1] ? f[1] : ""); sb_printf(b, ",\"free\":%lld,\"dirs\":[", f[2] ? atoll(f[2]) : -1LL); c->any = 1; c->open = 1; c->n = 0; return; }
    if (!strcmp(kind, "dir")) { sb_puts(b, c->n++ ? "," : ""); sb_json_str(b, f[1] ? f[1] : ""); return; }
    if (!strcmp(kind, "place"))
    {
        if (!c->any) { sb_puts(b, "\"ok\":1,\"path\":\"\",\"places\":["); c->any = 1; c->open = 1; c->n = 0; }
        sb_puts(b, c->n++ ? ",{\"path\":" : "{\"path\":"); sb_json_str(b, f[1] ? f[1] : ""); sb_puts(b, ",\"label\":"); sb_json_str(b, f[2] ? f[2] : "");
        sb_printf(b, ",\"free\":%lld}", f[3] ? atoll(f[3]) : -1LL); return;
    }
    if (!strcmp(kind, "recent"))
    {
        if (c->open == 1) { sb_puts(b, "],\"recent\":["); c->open = 2; c->n = 0; }
        sb_puts(b, c->n++ ? "," : ""); sb_json_str(b, f[1] ? f[1] : ""); return;
    }
}
static void dirs_reply_emit(void *vc, const char *ln)
{   /* the control port: one line each */
    void **c = vc; void (*reply)(int, const char *) = (void (*)(int, const char *))c[1];
    char row[720]; snprintf(row, sizeof row, "%s\n", ln); reply(*(int *)c[0], row);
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

/* ------------------------------------------------------------------ files sent from the panel: any type, any size */
/* The name comes in the X-Filename header, percent-encoded by the panel (a header cannot carry every character).
 * It is decoded and kept a plain file name: no folders, nothing exFAT refuses, and its extension survives a cut. */
static void upload_name(const char *req, char *out, size_t cap, const char *fallback)
{
    char raw[900] = "", dec[600]; size_t o = 0;
    const char *xf = strcasestr(req, "\r\nX-Filename:");
    if (xf) sscanf(xf + 13, " %899[^\r\n]", raw);
    for (size_t i = 0; raw[i] && o + 1 < sizeof dec; ++i)
    {
        if (raw[i] == '%' && hexv(raw[i + 1]) >= 0 && hexv(raw[i + 2]) >= 0) { dec[o++] = (char)(hexv(raw[i + 1]) * 16 + hexv(raw[i + 2])); i += 2; }
        else dec[o++] = raw[i];
    }
    while (o > 0 && (dec[o - 1] == ' ' || dec[o - 1] == '.')) --o;   /* exFAT: no name ends with a dot or a space */
    dec[o] = 0;
    for (char *c = dec; *c; ++c)
        if (*c == '/' || *c == '\\' || *c == '<' || *c == '>' || *c == ':' || *c == '"' || *c == '|' || *c == '?' || *c == '*' || (unsigned char)*c < 32) *c = '_';
    const size_t max = cap - 1 < 200 ? cap - 1 : 200;   /* room for " (N)" in front of the extension, under the 255 of a name */
    if (o > max)
    {   /* too long: cut the middle, on a UTF-8 boundary, and keep the extension */
        char ext[20] = ""; const char *dot = strrchr(dec, '.');
        if (dot && dot != dec && strlen(dot) < sizeof ext) snprintf(ext, sizeof ext, "%s", dot);
        size_t keep = max - strlen(ext);
        while (keep > 0 && ((unsigned char)dec[keep] & 0xC0) == 0x80) --keep;
        dec[keep] = 0;
        snprintf(out, cap, "%s%s", dec, ext);
    }
    else snprintf(out, cap, "%s", dec);
    if (!out[0]) snprintf(out, cap, "%s", fallback);
}
/* dir/name, or dir/"name (N).ext" when that name is taken: a file sent twice never overwrites the first */
static void unique_path(const char *dir, const char *name, char *out, size_t cap)
{
    struct stat st;
    snprintf(out, cap, "%s/%s", dir, name);
    if (stat(out, &st) != 0) return;
    const char *dot = strrchr(name, '.'); if (dot == name) dot = NULL;
    const int bl = dot ? (int)(dot - name) : (int)strlen(name);
    for (int k = 1; k < 1000; ++k)
    {
        snprintf(out, cap, "%s/%.*s (%d)%s", dir, bl, name, k, dot ? dot : "");
        if (stat(out, &st) != 0) return;
    }
}
/* POST /api/upload: the body is the file. It goes from the socket to /data/download as it arrives - never through
 * memory, so its size does not matter - under a temporary name, and takes its own name only once it is complete. */
/* the folder the panel chose for a file (X-Dir header, percent-encoded like the name), or the default for its kind;
 * a folder that was really chosen joins the recent ones */
static void upload_dir(const char *req, int torrent, char *out, size_t cap)
{
    char raw[600] = "", dec[300]; size_t o = 0;
    const char *xd = strcasestr(req, "\r\nX-Dir:");
    if (xd) sscanf(xd + 8, " %599[^\r\n]", raw);
    for (size_t i = 0; raw[i] && o + 1 < sizeof dec; ++i)
    {
        if (raw[i] == '%' && hexv(raw[i + 1]) >= 0 && hexv(raw[i + 2]) >= 0) { dec[o++] = (char)(hexv(raw[i + 1]) * 16 + hexv(raw[i + 2])); i += 2; }
        else dec[o++] = raw[i];
    }
    dec[o] = 0;
    pthread_mutex_lock(&g_mx);
    dir_pick(dec, torrent, out, cap);
    if (dec[0] && !strcmp(out, dec)) { recent_note(out); cfg_save(); }
    pthread_mutex_unlock(&g_mx);
}
static void web_upload(int fd, const char *req, const char *first, size_t first_n, long long total)
{
    char name[256]; upload_name(req, name, sizeof name, "upload.bin");
    if (total <= 0) { json_reply(fd, "{\"ok\":0,\"err\":\"the file is empty\"}"); return; }
    /* a .torrent starts as a torrent: kept in incoming/, its download going to the folder chosen for torrents */
    const int is_torrent = str_ends_ci(name, strlen(name), ".torrent") && total <= (16LL << 20);
    char dir[256]; upload_dir(req, is_torrent, dir, sizeof dir);
    pp_mkdir_p(dir);
    char tdir[256]; snprintf(tdir, sizeof tdir, "%s", dir);
    if (is_torrent) { snprintf(dir, sizeof dir, "%s", PPDL_DIR "/incoming"); pp_mkdir_p(dir); }
    struct statvfs vs;
    if (statvfs(dir, &vs) == 0)
    {
        const long long fr = (long long)vs.f_bavail * (long long)(vs.f_frsize ? vs.f_frsize : vs.f_bsize);
        if (fr < total + (64LL << 20))
        { ppdl_log("web: file %s refused: %lld bytes, %lld free", name, total, fr); json_reply(fd, "{\"ok\":0,\"err\":\"not enough free space on the PS5\"}"); return; }
    }
    static int seq; int mine;
    pthread_mutex_lock(&g_mx); mine = ++seq; pthread_mutex_unlock(&g_mx);
    /* the temporary copy sits in the folder the file goes to: a rename moves nothing only on the same drive */
    char part[400]; snprintf(part, sizeof part, "%s/.ptdl-upload-%d.part", dir, mine);
    FILE *f = fopen(part, "wb");
    if (!f) { ppdl_log("web: file %s: cannot write %s (errno %d)", name, part, errno); json_reply(fd, "{\"ok\":0,\"err\":\"the PS5 could not create the file\"}"); return; }
    struct timeval tv = {120, 0}; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);   /* a stalled sender does not hold the file open for ever */
    const size_t cap = 256 * 1024; char *buf = malloc(cap);
    long long got = 0; int werr = buf ? 0 : 1;
    if (!werr && first_n)
    {
        const size_t n = (long long)first_n > total ? (size_t)total : first_n;
        if (fwrite(first, 1, n, f) != n) werr = 1;
        got = (long long)n;
    }
    while (!werr && got < total)
    {
        const size_t want = total - got > (long long)cap ? cap : (size_t)(total - got);
        const ssize_t r = recv(fd, buf, want, 0);
        if (r <= 0) break;
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { werr = 1; break; }
        got += r;
    }
    free(buf);
    if (fclose(f) != 0) werr = 1;
    if (werr || got != total)
    {
        remove(part);
        ppdl_log("web: file %s not received (%lld of %lld bytes%s)", name, got, total, werr ? ", write error" : "");
        if (werr) json_reply(fd, "{\"ok\":0,\"err\":\"the PS5 could not write the file (is the disk full?)\"}");
        return;   /* the sender went away: there is nobody to answer */
    }
    char final[600];
    pthread_mutex_lock(&g_mx);
    unique_path(dir, name, final, sizeof final);
    const int rr = rename(part, final);
    pthread_mutex_unlock(&g_mx);
    if (rr != 0) { remove(part); ppdl_log("web: file %s: rename failed (errno %d)", name, errno); json_reply(fd, "{\"ok\":0,\"err\":\"the PS5 could not save the file\"}"); return; }
    const char *shown = strrchr(final, '/') + 1;
    if (is_torrent)
    {
        const int sl = torrent_file_start(final, tdir, "", 0);
        char err[200] = ""; if (sl < 0) pp_bt_dl_last_error(err, sizeof err);
        ppdl_log("web: .torrent %s -> slot %d (%s)%s%s", name, sl, tdir, sl < 0 ? ": " : "", err);
        sbuf b = {0}; sb_printf(&b, "{\"ok\":%d,\"torrent\":1,\"slot\":%d,\"name\":", sl >= 0, sl); sb_json_str(&b, name);
        sb_puts(&b, ",\"dir\":"); sb_json_str(&b, tdir); sb_puts(&b, ",\"err\":"); sb_json_str(&b, err[0] ? err : "the torrent did not start"); sb_puts(&b, "}");
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
        return;
    }
    pp_dl_add_finished(final, shown, "UPLOAD");   /* listed with the finished downloads, on the console and in the panel */
    ppdl_log("web: file %s (%lld bytes) -> %s", name, total, final);
    sbuf b = {0}; sb_puts(&b, "{\"ok\":1,\"name\":"); sb_json_str(&b, shown); sb_puts(&b, ",\"dir\":"); sb_json_str(&b, dir); sb_printf(&b, ",\"size\":%lld}", total);
    respond(fd, 200, "application/json", b.p ? b.p : "{\"ok\":1}", b.p ? b.n : 8, NULL); free(b.p);
}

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
    long long clen_raw = 0; const char *cl = strcasestr(req, "\r\nContent-Length:"); if (cl) clen_raw = atoll(cl + 17);
    /* a file sent from the panel is streamed to disk further down (web_upload): its body is not read into memory here */
    const int is_upload = !strcmp(method, "POST") && !strcmp(target, "/api/upload");
    long clen = is_upload ? 0 : (long)clen_raw;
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
    else if (is_upload) web_upload(fd, req, body0, got_body, clen_raw);
    else if (!strcmp(target, "/api/state"))
    { sbuf b = {0}; state_json(&b); respond(fd, 200, "application/json", b.p ? b.p : "{}", b.p ? b.n : 2, setck); free(b.p); }
    else if (!strcmp(target, "/api/add") && !strcmp(method, "POST"))
    {
        char url[4096], label[256], dir[256];
        form_get(body ? body : "", "url", url, sizeof url); form_get(body ? body : "", "label", label, sizeof label); form_get(body ? body : "", "dir", dir, sizeof dir);
        const int id = ptdl_add_to(url, label, dir);
        char r[64]; snprintf(r, sizeof r, "{\"ok\":%d,\"id\":%d}", id >= 0, id); json_reply(fd, r);
    }
    else if (!strcmp(target, "/api/torrent") && !strcmp(method, "POST") && body && bn > 0)
    {
        char name[200]; upload_name(req, name, sizeof name, "upload.torrent");
        char path[400]; pp_mkdir_p(PPDL_DIR "/incoming"); snprintf(path, sizeof path, PPDL_DIR "/incoming/%s", name);
        FILE *f = fopen(path, "wb"); int sl = -1;
        char dir[256]; upload_dir(req, 1, dir, sizeof dir);
        if (f) { fwrite(body, 1, bn, f); fclose(f); pp_mkdir_p(dir); sl = torrent_file_start(path, dir, "", 0); }
        ppdl_log("web: .torrent %s -> slot %d (%s)", name, sl, dir);
        char err[200] = ""; if (sl < 0) pp_bt_dl_last_error(err, sizeof err);
        sbuf b = {0}; sb_printf(&b, "{\"ok\":%d,\"slot\":%d,\"err\":", sl >= 0, sl); sb_json_str(&b, err); sb_puts(&b, "}");
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
    }
    else if (!strcmp(target, "/api/cmd") && !strcmp(method, "POST"))
    {
        char verb[16], id[16]; form_get(body ? body : "", "verb", verb, sizeof verb); form_get(body ? body : "", "id", id, sizeof id);
        if (id[0] == 'c') ptdl_cloud_job_cmd(verb, atoi(id + 1));
        else if (id[0] == 't')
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
        static const char *keys[] = {"max_dl", "max_tr", "cap", "prowlarr", "prowlarr_key", "jackett", "jackett_key",
                                     "src_tcsv", "src_tpb", "src_yts", "src_eztv", "src_nyaa", "prowlarr_on", "jackett_on",
                                     "ask_dir", "dir_dl", "dir_tr", "conns", "dns", "cloud_tr", "cloud_links", "pick_files", "seq"};
        pthread_mutex_lock(&g_mx);
        for (int i = 0; i < (int)(sizeof keys / sizeof keys[0]); ++i) { char v[300]; if (form_get(body ? body : "", keys[i], v, sizeof v)) cfg_set(keys[i], v); }
        cfg_save(); cfg_apply(); pthread_mutex_unlock(&g_mx);
        json_reply(fd, "{\"ok\":1}");
    }
    else if (!strcmp(target, "/api/sources") && !strcmp(method, "POST"))
    {   /* manage custom search sources: action=add (name,url,key) | del (name) | toggle (name,on) */
        char act[16], nm[64], url[512], key[96], on[8];
        form_get(body ? body : "", "action", act, sizeof act);
        form_get(body ? body : "", "name", nm, sizeof nm);
        form_get(body ? body : "", "url", url, sizeof url);
        form_get(body ? body : "", "key", key, sizeof key);
        form_get(body ? body : "", "on", on, sizeof on);
        int ok = 0;
        pthread_mutex_lock(&g_mx);
        ptdl_srccfg *s = &g_cfg.src;
        if (!strcmp(act, "add")) { ok = custom_add(nm, url, key, 1) >= 0; }
        else if (!strcmp(act, "del"))
        {
            for (int i = 0; i < s->custom_n; ++i)
                if (!strcasecmp(s->custom[i].name, nm))
                {
                    for (int j = i; j + 1 < s->custom_n; ++j) s->custom[j] = s->custom[j + 1];
                    s->custom_n--; ok = 1; break;
                }
        }
        else if (!strcmp(act, "toggle"))
        {
            for (int i = 0; i < s->custom_n; ++i)
                if (!strcasecmp(s->custom[i].name, nm)) { s->custom[i].on = on[0] ? atoi(on) != 0 : !s->custom[i].on; ok = 1; break; }
        }
        if (ok) cfg_save();
        pthread_mutex_unlock(&g_mx);
        json_reply(fd, ok ? "{\"ok\":1}" : "{\"ok\":0}");
    }
    else if (!strcmp(target, "/api/dirs"))
    {   /* ?path= : the places (empty) or the folders inside one, as JSON */
        char path[300]; form_get(query, "path", path, sizeof path);
        sbuf b = {0}; dirs_json_ctx c = {&b, 0, 0, 0};
        sb_puts(&b, "{");
        dirs_list(path, dirs_json_emit, &c);
        if (c.open) sb_puts(&b, "]");
        if (!c.any) sb_puts(&b, "\"ok\":0,\"err\":\"nothing to show\"");
        sb_puts(&b, "}");
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
    }
    else if (!strcmp(target, "/api/mkdir") && !strcmp(method, "POST"))
    {
        char parent[300], name[200], made[400];
        form_get(body ? body : "", "parent", parent, sizeof parent); form_get(body ? body : "", "name", name, sizeof name);
        const int r = dir_make(parent, name, made, sizeof made);
        sbuf b = {0}; sb_printf(&b, "{\"ok\":%d,\"path\":", r == 0); sb_json_str(&b, r == 0 ? made : ""); sb_puts(&b, "}");
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
    }
    else if (!strcmp(target, "/api/search"))
    {
        char q[300]; form_get(query, "q", q, sizeof q);
        static ptdl_hit hits[80]; static pthread_mutex_t smx = PTHREAD_MUTEX_INITIALIZER;
        pthread_mutex_lock(&smx);
        const int nh = q[0] ? ptdl_search(q, hits, 80) : 0;
        sbuf b = {0}; sb_printf(&b, "{\"ok\":1,\"configured\":1,\"results\":[");
        for (int i = 0; i < nh; ++i)
        {
            sb_printf(&b, "%s{\"size\":%lld,\"seeds\":%d,\"peers\":%d,\"title\":", i ? "," : "", hits[i].size, hits[i].seeds, hits[i].peers);
            sb_json_str(&b, hits[i].title); sb_puts(&b, ",\"link\":"); sb_json_str(&b, hits[i].link); sb_puts(&b, ",\"source\":"); sb_json_str(&b, hits[i].source);
            sb_puts(&b, ",\"cloud\":"); sb_json_str(&b, hits[i].cloud); sb_puts(&b, "}");
        }
        sb_puts(&b, "]}");
        pthread_mutex_unlock(&smx);
        respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
    }
    else if (!strcmp(target, "/api/accounts"))
    {   /* the cloud accounts and any sign-in in progress */
        char *j = ptdl_cloud_accounts_json(); json_reply(fd, j ? j : "{}"); free(j);
    }
    else if (!strcmp(target, "/api/account") && !strcmp(method, "POST"))
    {   /* id=<service>&action=login|key|off|use|cancel&value=<the key, or 0/1> */
        char id[16], act[16], val[600];
        form_get(body ? body : "", "id", id, sizeof id); form_get(body ? body : "", "action", act, sizeof act); form_get(body ? body : "", "value", val, sizeof val);
        char *j = ptdl_cloud_account_action(id, act, val); json_reply(fd, j ? j : "{\"ok\":0}"); free(j);
    }
    else if (!strcmp(target, "/api/cloud"))
    {   /* ?id=<service>&parent=<folder or torrent>: what is in the service's cloud */
        char id[16], parent[1100]; form_get(query, "id", id, sizeof id); form_get(query, "parent", parent, sizeof parent);
        char *j = ptdl_cloud_list_json(id, parent); json_reply(fd, j ? j : "{\"ok\":0}"); free(j);
    }
    else if (!strcmp(target, "/api/cloudget") && !strcmp(method, "POST"))
    {   /* id, kind (d|f), item, dir: files from the cloud to the PS5 */
        char id[16], kind[4], item[1100], dir[256];
        form_get(body ? body : "", "id", id, sizeof id); form_get(body ? body : "", "kind", kind, sizeof kind);
        form_get(body ? body : "", "item", item, sizeof item); form_get(body ? body : "", "dir", dir, sizeof dir);
        char d[256]; pthread_mutex_lock(&g_mx); dir_pick(dir, 0, d, sizeof d); pthread_mutex_unlock(&g_mx);
        const int q = ptdl_cloud_get(id, kind, item, d, 0);
        char r[80]; snprintf(r, sizeof r, "{\"ok\":%d,\"files\":%d}", q > 0, q); json_reply(fd, r);
    }
    else if (!strcmp(target, "/api/files"))
    {   /* GET ?id=t<slot>: every file of a torrent. POST id, i (-1 = all), mode (0 skip .. 3 high) | seq=0/1 | start=1 */
        char id[16]; form_get(!strcmp(method, "POST") && body ? body : query, "id", id, sizeof id);
        const int sl = id[0] == 't' ? atoi(id + 1) : -1;
        if (!strcmp(method, "POST"))
        {
            char iv[16] = "", mv[8] = "", sq[8] = "", go[8] = "";
            form_get(body ? body : "", "i", iv, sizeof iv); form_get(body ? body : "", "mode", mv, sizeof mv);
            form_get(body ? body : "", "seq", sq, sizeof sq); form_get(body ? body : "", "start", go, sizeof go);
            if (mv[0]) pp_bt_dl_slot_file_set(sl, iv[0] ? atoi(iv) : -1, atoi(mv));
            if (sq[0]) pp_bt_dl_slot_seq(sl, atoi(sq));
            if (go[0]) pp_bt_dl_slot_pause(sl, 0);
            json_reply(fd, "{\"ok\":1}");
        }
        else
        {
            static pp_bt_dl_file fl[600]; static pthread_mutex_t fm = PTHREAD_MUTEX_INITIALIZER;
            pthread_mutex_lock(&fm);
            const int nf = pp_bt_dl_slot_files(sl, fl, 600);
            pp_bt_dl_status st; memset(&st, 0, sizeof st); pp_bt_dl_slot_status(sl, &st);
            sbuf b = {0}; sb_printf(&b, "{\"ok\":%d,\"await\":%d,\"seq\":%d,\"name\":", nf >= 0, st.await_pick, st.seq); sb_json_str(&b, st.name); sb_puts(&b, ",\"files\":[");
            for (int i = 0; i < nf; ++i)
            {
                sb_printf(&b, "%s{\"i\":%d,\"w\":%d,\"p\":%d,\"size\":%lld,\"pct\":%d,\"name\":", i ? "," : "", fl[i].index, fl[i].wanted, fl[i].priority, fl[i].size, fl[i].pct);
                sb_json_str(&b, fl[i].name); sb_puts(&b, "}");
            }
            sb_puts(&b, "]}");
            pthread_mutex_unlock(&fm);
            respond(fd, 200, "application/json", b.p, b.n, NULL); free(b.p);
        }
    }
    else respond(fd, 404, "application/json", "{\"ok\":0}", 8, NULL);
    free(body); free(req); close(fd);
    return NULL;
}
/* The console's address on the network now: the source address a UDP socket would use towards the outside (no packet is
 * sent). Empty when there is no network. */
static void local_ip(char *out, size_t cap)
{
    out[0] = 0;
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
    struct sockaddr_in to; memset(&to, 0, sizeof to); to.sin_family = AF_INET; to.sin_port = htons(53); to.sin_addr.s_addr = htonl(0x08080808);
    struct sockaddr_in me; socklen_t ml = sizeof me;
    if (connect(s, (struct sockaddr *)&to, sizeof to) == 0 && getsockname(s, (struct sockaddr *)&me, &ml) == 0 && me.sin_addr.s_addr)
        inet_ntop(AF_INET, &me.sin_addr, out, (socklen_t)cap);
    close(s);
}
/* Does the panel still answer? A connection to its own port, from the console itself. */
static int web_answers(void)
{
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return 1; /* cannot tell: assume it does */
    struct timeval tv = {2, 0};
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(WEB_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int ok = connect(s, (struct sockaddr *)&a, sizeof a) == 0;
    close(s);
    return ok;
}
/* The panel's listening socket. wait_s: how long to wait for a port another process still holds. -1 = not available. */
static int web_listen(int wait_s)
{
    const int ls = socket(AF_INET, SOCK_STREAM, 0); const int one = 1;
    if (ls < 0) return -1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(WEB_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    int bound = bind(ls, (struct sockaddr *)&a, sizeof a) == 0;
    for (int i = 0; !bound && i < wait_s / 2; ++i)
    {
        if (i == 0) ppdl_log("web panel: port %d busy (errno %d), waiting for it", WEB_PORT, errno);
        sleep(2);
        bound = bind(ls, (struct sockaddr *)&a, sizeof a) == 0;
    }
    if (!bound || listen(ls, 16) != 0) { ppdl_log("web panel: port %d not available (errno %d)", WEB_PORT, errno); close(ls); return -1; }
    return ls;
}
/* The panel. A service that is being replaced holds the port until its process ends, a moment after the new one
 * starts: at start the port is waited for (giving up at the first refusal left the new service without its panel).
 * The listening socket is then watched: when the console changes network (from Wi-Fi to a phone's hotspot, say) the
 * panel was found refusing connections on the new address while the service went on running. Every 5 s the service
 * checks the console's address and whether its own port still answers; on a new address, an unanswered port, or
 * accept() failing again and again, the socket is closed and opened again. */
static void *web_main(void *arg)
{
    (void)arg;
    int ls = web_listen(180);
    if (ls < 0) return NULL;
    char ip[64]; local_ip(ip, sizeof ip);
    ppdl_log("web panel on port %d (%s)", WEB_PORT, ip[0] ? ip : "no network yet");
    int fails = 0;
    time_t checked = time(NULL);
    for (;;)
    {
        int reopen = 0;
        fd_set rd; FD_ZERO(&rd); FD_SET(ls, &rd);
        struct timeval tv = {1, 0};
        const int r = select(ls + 1, &rd, NULL, NULL, &tv);
        if (r > 0)
        {
            const int fd = accept(ls, NULL, NULL);
            if (fd < 0)
            {
                if (errno != EINTR && errno != EAGAIN && errno != ECONNABORTED && ++fails >= 20) { ppdl_log("web panel: accept keeps failing (errno %d)", errno); reopen = 1; }
                else usleep(100000);
            }
            else
            {
                fails = 0;
                conn *c = malloc(sizeof *c);
                pthread_t t;
                if (!c) close(fd);
                else { c->fd = fd; if (pthread_create(&t, NULL, serve, c) == 0) pthread_detach(t); else { close(fd); free(c); } }
            }
        }
        else if (r < 0 && errno != EINTR && ++fails >= 20) { ppdl_log("web panel: the socket stopped working (errno %d)", errno); reopen = 1; }
        const time_t now = time(NULL);
        if (!reopen && now - checked >= 5)
        {
            checked = now;
            char now_ip[64]; local_ip(now_ip, sizeof now_ip);
            if (strcmp(now_ip, ip))
            {
                ppdl_log("network changed: %s -> %s", ip[0] ? ip : "none", now_ip[0] ? now_ip : "none");
                snprintf(ip, sizeof ip, "%s", now_ip);
                reopen = now_ip[0] != 0; /* with no network there is nothing to listen on yet */
            }
            else if (!web_answers()) { ppdl_log("web panel: its port stopped answering"); reopen = 1; }
        }
        if (reopen)
        {
            close(ls);
            ls = -1;
            for (int i = 0; ls < 0; ++i)
            {   /* the port can stay taken for a moment after the close; keep trying, the service has nothing better to do here */
                ls = web_listen(10);
                if (ls < 0) sleep(i < 10 ? 2 : 10);
            }
            fails = 0;
            ppdl_log("web panel open again on port %d (%s)", WEB_PORT, ip[0] ? ip : "no network");
        }
    }
    return NULL;
}
/* The service this one replaces holds the panel's port from its first moment to its last: while the port is taken, that
 * service is still there - closing, with the queue file in its hands. main() waits here before it reads the queue, so
 * two services never work on it together. The port is free at once on an ordinary start. */
void ptdl_web_wait_port(void)
{
    for (int i = 0; i < 80; ++i)   /* 20 s at most: a port someone else took for good does not keep the downloads from starting */
    {
        const int s = socket(AF_INET, SOCK_STREAM, 0); const int one = 1;
        if (s < 0) return;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(WEB_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
        const int is_free = bind(s, (struct sockaddr *)&a, sizeof a) == 0;
        close(s);
        if (is_free) return;
        if (i == 0) ppdl_log("the service before this one is still closing: waiting for it");
        usleep(250 * 1000);
    }
    ppdl_log("port %d is still taken: going on without waiting for it", WEB_PORT);
}
/* A file that was still arriving when the service last stopped (the console went off, the service was replaced) left
 * its temporary copy behind: hidden, and as big as what had arrived. Nothing can be using one when the service starts. */
static void upload_sweep_in(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    char gone[16][64]; int n = 0;   /* collected first: the folder is not changed while it is being read */
    for (struct dirent *e; n < 16 && (e = readdir(d));)
    {
        const size_t len = strlen(e->d_name);
        if (len > 18 && len < sizeof gone[0] && !strncmp(e->d_name, ".ptdl-upload-", 13) && !strcmp(e->d_name + len - 5, ".part"))
            snprintf(gone[n++], sizeof gone[0], "%s", e->d_name);
    }
    closedir(d);
    for (int i = 0; i < n; ++i)
    {
        char p[400]; snprintf(p, sizeof p, "%s/%s", dir, gone[i]);
        if (remove(p) == 0) ppdl_log("web: removed what was left of an unfinished upload (%s)", gone[i]);
    }
}
/* where files from the panel may have been arriving: the default folder for links, and the folders chosen lately */
static void upload_sweep(void)
{
    upload_sweep_in(DIR_DL);
    upload_sweep_in(PPDL_DIR "/incoming");
    if (strcmp(g_cfg.dir_dl, DIR_DL)) upload_sweep_in(g_cfg.dir_dl);
    for (int i = 0; i < g_cfg.recent_n; ++i) upload_sweep_in(g_cfg.recent[i]);
}
void ptdl_web_start(void)
{
    pp_mkdir_p(PPDL_DIR); mkdir(DIR_DL, 0777); mkdir(DIR_TR, 0777);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    pp_dl_set_accept_any(1);   /* Torrent & DL downloads every link, whatever the file's name or type (pp_dl_engine.h) */
    cfg_load(); pin_load();
    ptdl_cloud_start();   /* the cloud accounts (ptdld_cloud.c), after the settings: they say whether it is used */
    upload_sweep();
    pthread_t t;
    if (pthread_create(&t, NULL, web_main, NULL) == 0) pthread_detach(t);
    if (pthread_create(&t, NULL, torrent_guard, NULL) == 0) pthread_detach(t);
}

/* ------------------------------------------------------------------ the control port's extra commands (for the app) */
int ptdl_control(int fd, const char *line, void (*reply)(int, const char *))
{
    char out[1024];
    if (ptdl_cloud_control(fd, line, reply)) return 1;   /* ACC*, CLOUD*, CJOB* */
    if (!strcmp(line, "PIN")) { snprintf(out, sizeof out, "%s\n", g_pin); reply(fd, out); return 1; }
    if (!strcmp(line, "NEWPIN")) { ptdl_pin_new(); snprintf(out, sizeof out, "%s\n", g_pin); reply(fd, out); return 1; }
    if (!strcmp(line, "SETTINGS"))
    {   /* max_dl max_tr cap prowlarr jackett prowlarr_key? jackett_key? ask_dir dir_dl dir_tr conns dns cloud_tr cloud_links pick_files seq */
        snprintf(out, sizeof out, "%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\n", g_cfg.max_dl, g_cfg.max_tr, g_cfg.cap, g_cfg.src.prowlarr, g_cfg.src.jackett,
                 g_cfg.src.prowlarr_key[0] != 0, g_cfg.src.jackett_key[0] != 0, g_cfg.ask_dir, g_cfg.dir_dl, g_cfg.dir_tr, g_cfg.conns, g_cfg.dns,
                 g_cfg.cloud_tr, g_cfg.cloud_links, g_cfg.pick_files, g_cfg.seq);
        reply(fd, out); return 1;
    }
    if (!strncmp(line, "DIRS\t", 5) || !strcmp(line, "DIRS"))
    {   /* DIRS\t<path>: the places ("" ) or the folders in <path> - see dirs_list() - then "." */
        int f0 = fd; void *c[2] = {&f0, (void *)reply};
        dirs_list(line[4] ? line + 5 : "", dirs_reply_emit, c);
        reply(fd, ".\n"); return 1;
    }
    if (!strncmp(line, "MKDIR\t", 6))
    {   /* MKDIR\t<parent>\t<name>: OK <path> | ERR */
        char parent[300] = "", name[200] = "", made[400];
        sscanf(line + 6, "%299[^\t]\t%199[^\n]", parent, name);
        if (dir_make(parent, name, made, sizeof made) == 0) { snprintf(out, sizeof out, "OK %s\n", made); reply(fd, out); }
        else reply(fd, "ERR\n");
        return 1;
    }
    if (!strncmp(line, "ADD3\t", 5) || !strncmp(line, "ADD3P\t", 6))
    {   /* ADD3\t<folder>\t<link> (ADD3P: added paused) - the folder the user chose for it */
        const int paused = line[4] == 'P';
        char dir[256] = ""; const char *p = line + (paused ? 6 : 5); const char *t = strchr(p, '\t');
        if (!t) { reply(fd, "ERR\n"); return 1; }
        snprintf(dir, sizeof dir, "%.*s", (int)(t - p), p);
        const int id = ptdl_add_full(t + 1, "", dir, paused);
        snprintf(out, sizeof out, id >= 0 ? "OK %d\n" : "ERR\n", id); reply(fd, out); return 1;
    }
    if (!strcmp(line, "SRCLIST"))
    {   /* the search sources for the app's Settings: kind \t key/name \t detail \t on, then "." */
        const ptdl_srccfg *s = &g_cfg.src;
        struct { const char *key, *name; int on; } bi[] = {
            {"src_tcsv", "Torrents-CSV", s->tcsv}, {"src_tpb", "The Pirate Bay", s->tpb}, {"src_yts", "YTS", s->yts},
            {"src_eztv", "EZTV", s->eztv}, {"src_nyaa", "NYAA", s->nyaa},
            {"prowlarr_on", "Prowlarr", s->prowlarr_on && s->prowlarr[0]}, {"jackett_on", "Jackett", s->jackett_on && s->jackett[0]},
        };
        for (size_t i = 0; i < sizeof bi / sizeof bi[0]; ++i)
        {   /* the two Torznab rows show whether an address is set, so the app can grey them out */
            const char *det = i < 5 ? "builtin" : (i == 5 ? (s->prowlarr[0] ? "set" : "unset") : (s->jackett[0] ? "set" : "unset"));
            snprintf(out, sizeof out, "builtin\t%s\t%s\t%s\t%d\n", bi[i].key, bi[i].name, det, bi[i].on); reply(fd, out);
        }
        for (int i = 0; i < s->custom_n && i < PTDL_CUSTOM_MAX; ++i)
        { snprintf(out, sizeof out, "custom\t%s\t%s\t%d\n", s->custom[i].name, s->custom[i].url[0] ? "set" : "unset", s->custom[i].on); reply(fd, out); }
        reply(fd, ".\n"); return 1;
    }
    if (!strncmp(line, "SRCADD\t", 7))
    {   /* SRCADD\t<name>\t<url>\t<key> */
        char nm[64] = "", url[512] = "", key[96] = ""; sscanf(line + 7, "%63[^\t]\t%511[^\t]\t%95[^\n]", nm, url, key);
        pthread_mutex_lock(&g_mx); const int r = custom_add(nm, url, key, 1); if (r >= 0) cfg_save(); pthread_mutex_unlock(&g_mx);
        reply(fd, r >= 0 ? "OK\n" : "ERR\n"); return 1;
    }
    if (!strncmp(line, "SRCDEL\t", 7))
    {   /* SRCDEL\t<name> */
        int ok = 0; pthread_mutex_lock(&g_mx); ptdl_srccfg *s = &g_cfg.src;
        for (int i = 0; i < s->custom_n; ++i) if (!strcasecmp(s->custom[i].name, line + 7))
        { for (int j = i; j + 1 < s->custom_n; ++j) s->custom[j] = s->custom[j + 1]; s->custom_n--; ok = 1; break; }
        if (ok) cfg_save();
        pthread_mutex_unlock(&g_mx);
        reply(fd, ok ? "OK\n" : "ERR\n"); return 1;
    }
    if (!strncmp(line, "SRCTOGGLE\t", 10))
    {   /* SRCTOGGLE\t<custom name> - flips a custom source on/off */
        int ok = 0; pthread_mutex_lock(&g_mx); ptdl_srccfg *s = &g_cfg.src;
        for (int i = 0; i < s->custom_n; ++i) if (!strcasecmp(s->custom[i].name, line + 10)) { s->custom[i].on = !s->custom[i].on; ok = 1; break; }
        if (ok) cfg_save();
        pthread_mutex_unlock(&g_mx);
        reply(fd, ok ? "OK\n" : "ERR\n"); return 1;
    }
    if (!strncmp(line, "SET\t", 4))
    {   /* SET\t<key>\t<value> - also toggles built-in sources, e.g. SET\tsrc_tpb\t0 */
        char k[32] = "", v[300] = ""; sscanf(line + 4, "%31[^\t]\t%299[^\n]", k, v);
        pthread_mutex_lock(&g_mx); cfg_set(k, v); cfg_save(); cfg_apply(); pthread_mutex_unlock(&g_mx);
        reply(fd, "OK\n"); return 1;
    }
    if (!strncmp(line, "ADD2P\t", 6))
    {   /* added paused: "Later" in the app's search */
        const int id = ptdl_add_full(line + 6, "", "", 1);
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
            char row[2700]; snprintf(row, sizeof row, "%lld\t%d\t%d\t%s\t%s\t%s\t%s\n", hits[i].size, hits[i].seeds, hits[i].peers, hits[i].source, hits[i].title, hits[i].link, hits[i].cloud);
            reply(fd, row);
        }
        reply(fd, ".\n"); return 1;
    }
    return 0;
}
