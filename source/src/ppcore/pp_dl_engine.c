/*
 * pp_dl_engine.c — Motore download in background unificato (PSPlay 3.0)
 *
 * HTTP/HTTPS streaming su file con pausa/resume (Range), cancellazione,
 * persistenza coda e eventi di completamento. Girara su un thread worker
 * dedicato: mai nel thread UI (niente lag).
 */
#include "pp_dl_engine.h"
/* v7.53: traccia del passo in corso nei thread di download. Il gestore dei crash la stampa,
 * cosi' un salto all'indirizzo 0 dice subito in quale fase e' successo. */
extern void pp_crumb(const char *s);
#define DL_STEP(s) pp_crumb("dl:" s)

#include "pp_resolver.h"   /* v101.97: pp_resolve() per le pagine hosting */
#include "pp_paths.h"      /* v101.102: layout filesystem canonico */
#include "pp_log.h"         /* v101.102: log strutturato */

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <netdb.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>   /* v101.70: TCP_NODELAY */
#include <arpa/inet.h>

#include <mbedtls/ssl.h>
/* TLS condiviso con pp_http.c */
extern int  pp_tls_handshake(int *fdp, mbedtls_ssl_context *ssl, const char *host);
extern int  pp_tls_last_error(void);
extern void pp_tls_end(mbedtls_ssl_context *ssl);

/* NOTA CONCORRENZA: pp_tls_send/recv usano un contesto globale condiviso con
 * pp_http.c (thread UI). Qui ogni download usa il PROPRIO contesto ssl
 * esplicito: niente stato globale, niente corruzione incrociata. */
typedef struct { int fd; mbedtls_ssl_context *ssl; } dl_conn;

#define PP_DL_CONNECT_TIMEOUT_MS 8000
#define PP_DL_IO_TIMEOUT_MS      10000
#define PP_DL_BUF                (1024 * 1024)   /* v101.70 */
#ifndef PP_DL_QUEUE_FILE /* v7.78: il servizio ppdl usa una coda sua */
#define PP_DL_QUEUE_FILE         "/data/ps_play/logs/queue.db"
#endif

typedef struct {
    int   used;
    int   id;
    volatile int state;
    volatile int pause_req;
    volatile int cancel_req;
    char  url[1024];
    char  dest[512];
    char  label[128];
    long  total;
    volatile long have;
    volatile float kbps;
    char  err[96];
    char  source[16];      /* badge sorgente (STORE/CATALOG/TORRENT/...) */
    int   resolve_page;    /* 1 = risolvere pagina hosting -> link diretto */
    volatile int sched_paused; /* v8.13: paused by the download hours, resumes on its own */
    /* Torrent & DL: a download the network let down waits and tries again by itself instead of ending in an error */
    long long retry_at_ms;     /* not before this (monotonic ms); 0 = whenever there is room */
    long long fail_since_ms;   /* first failure of this run of them; 0 = going fine */
    int   net_wait;            /* 1 = the console has no network: it goes as soon as the network is back */
    long long elapsed_ms;      /* time spent downloading it (saved with the queue: it adds up over restarts) */
} pp_dl_slot;

static long long dl_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
/* Is there a network at all? A UDP "connect" sends nothing: it only asks the system for a route. Without a network
 * (cable out, Wi-Fi gone, hotspot switched off) there is none, and waiting is better than failing. */
static int dl_net_up(void)
{
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_DGRAM, 0), ok = 0;
    if (fd < 0) return 1;   /* cannot tell: assume yes */
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(53); a.sin_addr.s_addr = htonl(0x08080808u);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) {
        struct sockaddr_in me; socklen_t ml = sizeof me;
        ok = getsockname(fd, (struct sockaddr *)&me, &ml) == 0 && me.sin_addr.s_addr != 0;
    }
    close(fd);
    return ok;
}

static pp_dl_slot   g_slots[PP_DL_MAX_ITEMS];
static int          g_next_id = 1;
/* v100.67: download paralleli - 3 worker concorrenti */
#define PP_DL_WORKERS 6   /* v101.70 */
static pthread_t    g_thread[PP_DL_WORKERS];
static volatile int g_thread_run = 0;
static volatile int g_dl_speed_cap_kbps = 0;
static volatile int g_dl_max_active = PP_DL_WORKERS;
void pp_dl_set_speed_cap(int kbps) { g_dl_speed_cap_kbps = kbps > 0 ? kbps : 0; }
/* Torrent & DL (ptdld turns it on): every link is a download, whatever its name or type. What a link is, is decided
 * by what the server answers and not by the extension in the URL; a page nobody can turn into a file is saved as the
 * page it is; and a full list drops its oldest finished entry instead of refusing a new one.
 * Off (the default, PS Play) the engine behaves exactly as before. */
static volatile int g_dl_accept_any = 0;
void pp_dl_set_accept_any(int on) { g_dl_accept_any = on ? 1 : 0; }

/* ---- v8.13: download hours + speed limit from /data/ps_play/config/dl_schedule.txt ---- */
static volatile int g_sched_open = 1;
static time_t g_sched_read = 0;
static void dl_sched_tick(void)
{
    const time_t now = time(NULL);
    if (now - g_sched_read < 30 && g_sched_read) return;
    g_sched_read = now;
    int a = 0, b = 0, kbps = 0;
    FILE *f = fopen(PP_DIR_CONFIG "/dl_schedule.txt", "r");
    if (f) { if (fscanf(f, "%d %d %d", &a, &b, &kbps) < 2) { a = b = 0; } fclose(f); }
    g_dl_speed_cap_kbps = kbps > 0 ? kbps : 0;
    if (a == b) { g_sched_open = 1; return; }
    struct tm tmv; localtime_r(&now, &tmv);
    const int h = tmv.tm_hour;
    g_sched_open = a < b ? (h >= a && h < b) : (h >= a || h < b);
}
void pp_dl_set_max_active(int n) { g_dl_max_active = (n >= 1 && n <= PP_DL_WORKERS) ? n : PP_DL_WORKERS; }

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* ring buffer eventi */
#define PP_DL_EV_MAX 8
static char g_events[PP_DL_EV_MAX][160];
static int  g_ev_head = 0, g_ev_tail = 0;

static void ev_push(const char *prefix, const char *label, const char *err) {
    pthread_mutex_lock(&g_lock);
    int n = (g_ev_head + 1) % PP_DL_EV_MAX;
    if (err && *err)
        snprintf(g_events[g_ev_head], 160, "%s: %s (%s)", prefix, label, err);
    else
        snprintf(g_events[g_ev_head], 160, "%s: %s", prefix, label);
    g_ev_head = n;
    if (g_ev_head == g_ev_tail) g_ev_tail = (g_ev_tail + 1) % PP_DL_EV_MAX;
    pthread_mutex_unlock(&g_lock);
}

int pp_dl_poll_event(char *msg, size_t msg_sz) {
    pthread_mutex_lock(&g_lock);
    if (g_ev_tail == g_ev_head) { pthread_mutex_unlock(&g_lock); return 0; }
    snprintf(msg, msg_sz, "%s", g_events[g_ev_tail]);
    g_ev_tail = (g_ev_tail + 1) % PP_DL_EV_MAX;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

static char g_dl_default_dir[256] = PP_DIR_DOWNLOADS;
const char *pp_dl_default_dir(void) { return g_dl_default_dir; }
/* v101.102: il browser puo' spostare la cartella download (impostazioni) */
void pp_dl_set_default_dir(const char *d) {
    if (d && d[0]) {
        /* v101.102: mappa il default legacy (singolare) sul path canonico */
        if (!strcmp(d, "/data/ps_play/download")) d = PP_DIR_DOWNLOADS;
        snprintf(g_dl_default_dir, sizeof(g_dl_default_dir), "%s", d);
    }
}

/* ---------------------------------------------------------------- persist */
/* Torrent & DL: the service keeps its queue in a file of its own (pp_dl_set_queue_file). Its engine is compiled with
 * the app's flags, so it used PP_DL_QUEUE_FILE - PS Play's own queue file - and the two shared one list. */
static char g_queue_file[256] = PP_DL_QUEUE_FILE;
static char g_queue_import[256];   /* read once, its own downloads only, while g_queue_file does not exist yet */
void pp_dl_set_queue_file(const char *path, const char *import_from) {
    if (path && *path) snprintf(g_queue_file, sizeof g_queue_file, "%s", path);
    snprintf(g_queue_import, sizeof g_queue_import, "%s", import_from ? import_from : "");
}
static void queue_save_locked(void);
static void queue_save(void) {
    /* one writer at a time: several downloads save it (every minute, see download_slot) on their own threads */
    static pthread_mutex_t save_mx = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&save_mx);
    queue_save_locked();
    pthread_mutex_unlock(&save_mx);
}
static void queue_save_locked(void) {
    /* written beside, then renamed over: switched off half-way, the console keeps the old list, not half of one */
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", g_queue_file);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        pp_dl_slot *s = &g_slots[i];
        if (!s->used) continue;
        if (s->state == PP_DL_DONE || s->state == PP_DL_CANCELED) continue;
        /* Torrent & DL: the state as it is, so that after a restart (the service, the app, the console) what was
         * going goes on by itself, what the user paused stays paused and an error stays an error. ACTIVE and the
         * ones waiting for the network or for the download hours are saved as QUEUED. Field 8 = 3 marks this
         * format; field 9 is the time spent downloading (ms), field 10 the error (format 2: field 9 the error). Before, everything came back paused ("paused at restart: X to resume"). */
        int st = s->state;
        if (st == PP_DL_ACTIVE || (st == PP_DL_PAUSED && s->sched_paused)) st = PP_DL_QUEUED;
        char e[96]; snprintf(e, sizeof e, "%s", st == PP_DL_ERROR ? s->err : "");
        for (char *c = e; *c; c++) if (*c == '|' || *c == '\n' || *c == '\r') *c = ' ';
        fprintf(f, "%d|%s|%s|%s|%ld|%s|%d|3|%lld|%s\n", st, s->url, s->dest, s->label,
                s->total, s->source, s->resolve_page, s->elapsed_ms, e);
    }
    fflush(f); fsync(fileno(f));
    fclose(f);
    rename(tmp, g_queue_file);
}

static void queue_load(void) {
    FILE *f = fopen(g_queue_file, "r");
    int importing = 0;
    if (!f && g_queue_import[0] && (f = fopen(g_queue_import, "r")) != NULL) importing = 1;
    if (!f) return;
    char line[2400];
    while (fgets(line, sizeof(line), f)) {
        int st; char url[1024], dest[512], label[128], source[16], err[96]; long total; int resolve, fmt;
        url[0] = dest[0] = label[0] = source[0] = err[0] = 0;
        total = -1; resolve = 0; fmt = 0;
        long long elapsed = 0;
        int nf = sscanf(line, "%d|%1023[^|]|%511[^|]|%127[^|]|%ld|%15[^|]|%d|%d|%95[^\n]",
                        &st, url, dest, label, &total, source, &resolve, &fmt, err);
        if (fmt == 3) {   /* "elapsed|error" after the marker */
            char rest[96]; snprintf(rest, sizeof rest, "%s", err);
            char *bar = strchr(rest, '|');
            elapsed = atoll(rest);
            snprintf(err, sizeof err, "%s", bar ? bar + 1 : "");
            fmt = 2;
        }
        if (nf < 4) continue;
        if (!url[0] || !dest[0]) continue;
        if (importing && strcmp(source, "PHONE") && strcmp(source, "PSPLAY")) continue;   /* PS Play's, not ours */
        char *nl;
        if ((nl = strchr(label, '\n'))) *nl = 0;
        if ((nl = strchr(source, '\n'))) *nl = 0;
        for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
            if (g_slots[i].used) continue;
            pp_dl_slot *s = &g_slots[i];
            memset(s, 0, sizeof(*s));
            s->used = 1; s->id = g_next_id++;
            /* Torrent & DL: back as it was (see queue_save). A file of the older format had every unfinished
             * download saved as paused, the ones the user paused among them: those all go on. */
            s->elapsed_ms = elapsed;
            if (fmt == 2) {
                s->state = st == PP_DL_PAUSED ? PP_DL_PAUSED : st == PP_DL_ERROR ? PP_DL_ERROR : PP_DL_QUEUED;
                if (s->state == PP_DL_ERROR) snprintf(s->err, sizeof(s->err), "%s", err[0] ? err : "failed");
            } else
                s->state = PP_DL_QUEUED;
            snprintf(s->url, sizeof(s->url), "%s", url);
            snprintf(s->dest, sizeof(s->dest), "%s", dest);
            snprintf(s->label, sizeof(s->label), "%s", label[0] ? label : "download");
            snprintf(s->source, sizeof(s->source), "%s", source);
            s->resolve_page = resolve;
            s->total = total;
            struct stat stt;
            if (stat(s->dest, &stt) == 0) s->have = stt.st_size;
            break;
        }
    }
    fclose(f);
}

/* ------------------------------------------------------------------ http */
static int parse_url(const char *url, char *host, size_t hs, int *port,
                     char *path, size_t ps, int *use_tls) {
    const char *p = url;
    *use_tls = 0;
    if (strncmp(p, "http://", 7) == 0) p += 7;
    else if (strncmp(p, "https://", 8) == 0) { *use_tls = 1; p += 8; }
    else return -1;
    const char *slash = strchr(p, '/');
    const char *hostend = slash ? slash : p + strlen(p);
    const char *colon = NULL;
    for (const char *c = p; c < hostend; c++) if (*c == ':') colon = c;
    size_t hl = colon ? (size_t)(colon - p) : (size_t)(hostend - p);
    if (!hl || hl >= hs) return -1;
    memcpy(host, p, hl); host[hl] = 0;
    *port = *use_tls ? 443 : 80;
    if (colon) { *port = atoi(colon + 1); if (*port <= 0 || *port > 65535) *port = *use_tls ? 443 : 80; }
    snprintf(path, ps, "%s", slash ? slash : "/");
    return 0;
}

static int tcp_connect(const char *host, int port, int use_tls) {
    DL_STEP("connect");
    struct addrinfo hints, *res = NULL, *rp;
    char ps[16]; int fd = -1;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) return -1;
    for (rp = res; rp; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) continue;
        int fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int rc = connect(fd, rp->ai_addr, rp->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            struct pollfd pfd = { fd, POLLOUT, 0 };
            rc = poll(&pfd, 1, PP_DL_CONNECT_TIMEOUT_MS);
            if (rc > 0) {
                int se = 0; socklen_t sl = sizeof(se);
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &se, &sl);
                if (se == 0) {
                    /* v101.70: tuning bandwidth — buffer RX grande (BDP alto
                     * su WiFi) + NODELAY */
                    int rb = 4 * 1024 * 1024;
                    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof(rb));
                    int one = 1;
                    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                    fcntl(fd, F_SETFL, fl); break;
                }
            }
            close(fd); fd = -1; continue;
        } else if (rc == 0) {
            /* v101.70: tuning anche sul connect istantaneo */
            int rb = 4 * 1024 * 1024;
            setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof(rb));
            int one = 1;
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            fcntl(fd, F_SETFL, fl); break;
        }
        close(fd); fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static ssize_t dl_send(dl_conn *c, const void *buf, size_t len) {
    if (!c->ssl) return send(c->fd, buf, len, 0);
    int r = mbedtls_ssl_write(c->ssl, (const unsigned char *)buf, len);
    return r < 0 ? -1 : r;
}
static ssize_t dl_recv(dl_conn *c, void *buf, size_t len) {
    if (!c->ssl) return recv(c->fd, buf, len, 0);
    int r = mbedtls_ssl_read(c->ssl, (unsigned char *)buf, len);
    return r < 0 ? -1 : r;
}

static int send_all(dl_conn *c, const char *b, size_t l) {
    size_t o = 0;
    while (o < l) {
        struct pollfd p = { c->fd, POLLOUT, 0 };
        if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) return -1;
        ssize_t n = dl_send(c, b + o, l - o);
        if (n <= 0) return -1;
        o += (size_t)n;
    }
    return 0;
}

static int read_line(dl_conn *c, char *buf, size_t cap) {
    size_t n = 0;
    while (n + 1 < cap) {
        char ch;
        struct pollfd p = { c->fd, POLLIN, 0 };
        if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) return -1;
        ssize_t r = dl_recv(c, &ch, 1);
        if (r <= 0) return -1;
        if (ch == '\n') { if (n > 0 && buf[n-1] == '\r') n--; buf[n] = 0; return (int)n; }
        buf[n++] = ch;
    }
    buf[n] = 0; return (int)n;
}

/* forward decl: definite piu' sotto */
static void url_filename(const char *url, char *out, size_t osz);
static void pp_dl_elog(const char *fmt, ...);

/* ============================================================ resolver ====
 * v71: i link del catalogo possono puntare a una PAGINA di hosting invece
 * che al file finale. Qui scarichiamo la pagina (seguendo i redirect) ed
 * estraiamo il primo URL assoluto che punta a un file con estensione nota.
 * ========================================================================== */
static int dl_is_file_ext(const char *name) {
    /* v101.118: lista estesa — ogni URL che finisce con una di queste
     * estensioni e' un FILE da scaricare direttamente, non una pagina da
     * passare al resolver (prima un .srt/.m3u8/.zip incollato in /send
     * veniva trattato come pagina hosting e il download falliva). */
    static const char *exts[] = {
        /* giochi / homebrew / payload */
        ".pkg", ".exfat", ".lz4", ".phu", ".iso", ".img", ".bin", ".elf",
        ".chd", ".cue", ".gdi", ".pbp", ".apk", ".vpk",
        /* archivi */
        ".zip", ".rar", ".7z", ".gz", ".tar", ".xz", ".zst", ".bz2",
        /* video */
        ".mp4", ".mkv", ".avi", ".webm", ".mov", ".wmv", ".flv",
        ".ts", ".m2ts", ".m4v", ".3gp", ".mpg", ".mpeg",
        /* audio */
        ".mp3", ".flac", ".ogg", ".opus", ".aac", ".wav", ".wma",
        ".m4a", ".mka",
        /* sottotitoli / playlist */
        ".srt", ".ass", ".ssa", ".vtt", ".sub", ".idx",
        ".m3u", ".m3u8", ".pls",
        /* documenti / dati */
        ".json", ".txt", ".nfo", ".md", ".xml", ".pdf", ".csv", ".ini",
        /* immagini / font */
        ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".svg", ".avif",
        ".ttf", ".otf", ".woff", ".woff2",
        /* torrent */
        ".torrent",
        /* PS5 images, installers and packages of other systems, ROMs, books and office files: all plain files
         * (the list is only a shortcut - with accept-any on, an extension that is not here asks the server) */
        ".ffpkg", ".ffpfsc", ".ffufsc", ".self", ".sprx", ".prx",
        ".exe", ".msi", ".dmg", ".deb", ".rpm", ".jar", ".ipa", ".appimage", ".cab", ".tgz", ".tbz2", ".txz",
        ".nsp", ".xci", ".nro", ".cia", ".3ds", ".nds", ".gba", ".gbc", ".nes", ".sfc", ".n64", ".z64",
        ".wad", ".rom", ".cso", ".wbfs", ".rvz",
        ".epub", ".mobi", ".cbz", ".cbr", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx", ".odt", ".rtf",
        NULL
    };
    if (!name) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    char e[16]; size_t el = strlen(dot);
    if (el >= sizeof(e)) return 0;
    for (size_t i = 0; i <= el; i++) e[i] = (char)tolower((unsigned char)dot[i]);
    for (int i = 0; exts[i]; i++) if (strcmp(e, exts[i]) == 0) return 1;
    return 0;
}

/* accept-any: on a web page, the link worth following is the file the page offers (an archive, a disc image, a
 * video), never the page's own furniture. Its pictures, fonts, feeds and manifests come first in the HTML, so
 * without this a page with no file on it "resolved" into its own logo. */
static int dl_is_page_asset_ext(const char *name) {
    static const char *exts[] = {
        ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".svg", ".avif",
        ".ttf", ".otf", ".woff", ".woff2",
        ".json", ".xml", ".txt", ".md", ".csv", ".ini", ".nfo",
        ".srt", ".ass", ".ssa", ".vtt", ".sub", ".idx",
        NULL
    };
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (!dot) return 0;
    for (int i = 0; exts[i]; i++) if (strcasecmp(dot, exts[i]) == 0) return 1;
    return 0;
}

/* accept-any: 1 if the answer is a web page to look at, not a file to keep */
static int dl_ctype_is_page(const char *ctype) {
    return ctype && (!strncasecmp(ctype, "text/html", 9) || !strncasecmp(ctype, "application/xhtml", 17));
}

/* v101.118: 1 se il nome di destinazione e' "sintetico" (nessuna info
 * reale dal server): senza estensione, placeholder .bin/.exfat aggiunto
 * dal motore, o nomi generici. In questi casi il Content-Disposition e
 * il Content-Type del server hanno priorita' sul nome. */
static int dl_placeholder_name(const char *base) {
    if (!base || !base[0]) return 1;
    const char *dot = strrchr(base, '.');
    if (!dot) return 1;
    if (!strcasecmp(dot, ".bin") || !strcasecmp(dot, ".exfat") ||
        !strcasecmp(dot, ".download")) return 1;
    if (!strncasecmp(base, "download", 8)) return 1;
    return 0;
}

/* v101.118: Content-Type -> estensione file. Mappa estesa: prima solo 14
 * tipi erano coperti, tutto il resto finiva invariabilmente in ".bin". */
static const char *dl_ext_for_ctype(const char *ctype) {
    static const struct { const char *ct; const char *ext; } map[] = {
        /* pagine / dati (la pagina HTML si SALVA come .html, mai .bin) */
        { "text/html", ".html" }, { "application/xhtml", ".html" },
        { "application/json", ".json" }, { "text/json", ".json" },
        { "text/plain", ".txt" }, { "text/xml", ".xml" },
        { "application/xml", ".xml" }, { "application/pdf", ".pdf" },
        { "text/csv", ".csv" }, { "text/markdown", ".md" },
        /* video */
        { "video/mp4", ".mp4" }, { "video/x-matroska", ".mkv" },
        { "video/webm", ".webm" }, { "video/x-msvideo", ".avi" },
        { "video/quicktime", ".mov" }, { "video/x-ms-wmv", ".wmv" },
        { "video/x-flv", ".flv" }, { "video/mp2t", ".ts" },
        { "video/mpeg", ".mpg" }, { "video/3gpp", ".3gp" },
        /* audio */
        { "audio/mpeg", ".mp3" }, { "audio/flac", ".flac" },
        { "audio/x-flac", ".flac" }, { "audio/ogg", ".ogg" },
        { "audio/opus", ".opus" }, { "audio/mp4", ".m4a" },
        { "audio/aac", ".aac" }, { "audio/wav", ".wav" },
        { "audio/x-wav", ".wav" }, { "audio/x-ms-wma", ".wma" },
        /* playlist / sottotitoli */
        { "application/vnd.apple.mpegurl", ".m3u8" },
        { "application/x-mpegurl", ".m3u8" }, { "audio/x-mpegurl", ".m3u" },
        { "application/x-subrip", ".srt" }, { "text/vtt", ".vtt" },
        /* archivi / immagini disco */
        { "application/zip", ".zip" }, { "application/x-zip", ".zip" },
        { "application/x-rar", ".rar" }, { "application/vnd.rar", ".rar" },
        { "application/x-7z", ".7z" }, { "application/gzip", ".gz" },
        { "application/x-xz", ".xz" }, { "application/zstd", ".zst" },
        { "application/x-bzip2", ".bz2" }, { "application/x-tar", ".tar" },
        { "application/x-iso9660", ".iso" }, { "application/x-chd", ".chd" },
        /* immagini */
        { "image/jpeg", ".jpg" }, { "image/png", ".png" },
        { "image/gif", ".gif" }, { "image/webp", ".webp" },
        { "image/bmp", ".bmp" }, { "image/svg", ".svg" },
        { "image/avif", ".avif" }, { "image/tiff", ".tiff" },
        /* torrent */
        { "application/x-bittorrent", ".torrent" },
        /* installers and packages, books, office files, web files, fonts: a file the URL does not name still
         * gets the right extension instead of ".bin" */
        { "application/vnd.android.package-archive", ".apk" },
        { "application/x-msdownload", ".exe" }, { "application/x-msdos-program", ".exe" },
        { "application/vnd.microsoft.portable-executable", ".exe" }, { "application/x-msi", ".msi" },
        { "application/x-apple-diskimage", ".dmg" }, { "application/java-archive", ".jar" },
        { "application/vnd.debian.binary-package", ".deb" }, { "application/x-debian-package", ".deb" },
        { "application/x-rpm", ".rpm" }, { "application/x-redhat-package-manager", ".rpm" },
        { "application/vnd.ms-cab-compressed", ".cab" }, { "application/x-gzip", ".gz" },
        { "application/x-lz4", ".lz4" },
        { "application/epub+zip", ".epub" }, { "application/x-mobipocket-ebook", ".mobi" },
        { "application/msword", ".doc" }, { "application/vnd.ms-excel", ".xls" },
        { "application/vnd.ms-powerpoint", ".ppt" }, { "application/rtf", ".rtf" }, { "text/rtf", ".rtf" },
        { "application/vnd.openxmlformats-officedocument.wordprocessingml", ".docx" },
        { "application/vnd.openxmlformats-officedocument.spreadsheetml", ".xlsx" },
        { "application/vnd.openxmlformats-officedocument.presentationml", ".pptx" },
        { "application/vnd.oasis.opendocument.text", ".odt" },
        { "text/css", ".css" }, { "text/javascript", ".js" }, { "application/javascript", ".js" },
        { "application/x-javascript", ".js" }, { "application/wasm", ".wasm" },
        { "image/x-icon", ".ico" }, { "image/vnd.microsoft.icon", ".ico" }, { "image/heic", ".heic" },
        { "font/ttf", ".ttf" }, { "font/otf", ".otf" }, { "font/woff2", ".woff2" }, { "font/woff", ".woff" },
        { "audio/x-m4a", ".m4a" }, { "audio/midi", ".mid" }, { "video/x-m4v", ".m4v" }, { "video/ogg", ".ogv" },
        { NULL, NULL }
    };
    if (!ctype) return NULL;
    for (int i = 0; map[i].ct; i++) {
        size_t l = strlen(map[i].ct);
        if (!strncasecmp(ctype, map[i].ct, l)) return map[i].ext;
    }
    return NULL;
}

/* v101.118: 1 se la QUERY dell'URL contiene un nome file con estensione
 * nota (pattern "?f=video.mp4" / "&name=gioco.pkg"): in quel caso l'URL e'
 * un file da scaricare, non una pagina da risolvere. */
static int dl_url_query_file_ext(const char *url) {
    const char *q = strchr(url, '?');
    if (!q) return 0;
    for (const char *pp = q; *pp; pp++) {
        if (*pp != '.') continue;
        char ext[12]; int ei = 0;
        const char *e = pp;
        while (*e && *e != '=' && *e != '&' && *e != '#' && ei < 11)
            ext[ei++] = (char)tolower((unsigned char)*e++);
        ext[ei] = 0;
        /* deve chiudere col valore: fine query, & o # (mai "." spezzato) */
        if (ei < 2) continue;
        if (dl_is_file_ext(ext)) return 1;
    }
    return 0;
}

/* Scarica una pagina web (max ~1.5MB) in memoria. Ritorna la lunghezza
 * oppure -1. Segue fino a 5 redirect. Supporta risposte chunked.
 * v75: header browser completi (UA Chrome), Accept e Referer opzionali —
 * necessari per i provider di hosting (AkiraBox ecc.). */
static long dl_fetch_page(const char *url_in, const char *accept,
                          const char *referer, char **out_buf) {
    char url[1024];
    snprintf(url, sizeof(url), "%s", url_in);
    int redirects = 0;
fetch_redirect:;
    char host[256], path[2048];
    int port, use_tls;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0)
        return -1;
    int fd = tcp_connect(host, port, use_tls);
    if (fd < 0) return -1;
    dl_conn conn; conn.fd = fd; conn.ssl = NULL;
    if (use_tls) {
        conn.ssl = calloc(1, sizeof(mbedtls_ssl_context));
        if (!conn.ssl || pp_tls_handshake(&conn.fd, conn.ssl, host) != 0) {
            free(conn.ssl); close(fd); return -1;
        }
    }
    char req[2800];
    int rl = snprintf(req, sizeof(req),
        "GET %s HTTP/1.1\r\nHost: %s\r\n"
        "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36\r\n"
        "Accept: %s\r\n"
        "%s%s%s"
        "Accept-Language: en-US,en;q=0.9\r\n"
        "Upgrade-Insecure-Requests: 1\r\n"
        "Connection: close\r\n\r\n",
        path, host,
        accept ? accept : "text/html,application/xhtml+xml,*/*",
        referer ? "Referer: " : "", referer ? referer : "",
        referer ? "\r\n" : "");
    if (send_all(&conn, req, rl) != 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    char line[1024];
    if (read_line(&conn, line, sizeof(line)) <= 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    int status = 0; sscanf(line, "HTTP/%*s %d", &status);
    long content_len = -1; int chunked = 0;
    char location[1024]; location[0] = 0;
    for (;;) {
        int l = read_line(&conn, line, sizeof(line));
        if (l <= 0) break;
        if (strncasecmp(line, "Content-Length:", 15) == 0)
            content_len = atol(line + 15);
        else if (strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
                 strstr(line + 18, "chunked")) chunked = 1;
        else if (strncasecmp(line, "Location:", 9) == 0) {
            const char *v = line + 9; while (*v == ' ') v++;
            snprintf(location, sizeof(location), "%s", v);
        }
    }
    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308)
        && location[0] && redirects < 5) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        if (strncmp(location, "http", 4) == 0)
            snprintf(url, sizeof(url), "%s", location);
        else if (location[0] == '/')
            snprintf(url, sizeof(url), "%s://%s%s",
                     use_tls ? "https" : "http", host, location);
        else return -1;
        redirects++;
        goto fetch_redirect;
    }
    if (status != 200) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    long cap = (content_len > 0 && content_len < 1500 * 1024) ? content_len : 1500 * 1024;
    char *buf = malloc(cap + 1);
    if (!buf) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    long got = 0;
    for (;;) {
        if (chunked) {
            char cl[64];
            if (read_line(&conn, cl, sizeof(cl)) < 0) break;
            unsigned long csz = strtoul(cl, NULL, 16);
            if (csz == 0) { char t[256]; while (read_line(&conn, t, sizeof(t)) > 0) {} break; }
            while (csz > 0) {
                struct pollfd p = { fd, POLLIN, 0 };
                if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) { csz = 0; got = -1; break; }
                size_t want = csz > (unsigned long)(cap - got) ? (size_t)(cap - got) : (size_t)csz;
                if (want == 0) want = 1; /* scarta l'eccesso */
                char tmp[2048];
                if (want > sizeof(tmp)) want = sizeof(tmp);
                ssize_t r = dl_recv(&conn, tmp, want);
                if (r <= 0) { csz = 0; got = -1; break; }
                if (got >= 0 && got + r <= cap) { memcpy(buf + got, tmp, r); got += r; }
                csz -= (unsigned long)r;
            }
            if (got < 0) break;
            char crlf[2]; struct pollfd p = { fd, POLLIN, 0 };
            if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) > 0) dl_recv(&conn, crlf, 2);
            if (got >= cap) break;
        } else {
            struct pollfd p = { fd, POLLIN, 0 };
            if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) break;
            ssize_t r = dl_recv(&conn, buf + got, (size_t)(cap - got));
            if (r <= 0) break;
            got += r;
            if (got >= cap) break;
        }
    }
    if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
    close(fd);
    if (got <= 0) { free(buf); return -1; }
    buf[got] = 0;
    *out_buf = buf;
    return got;
}

/* Cerca nella pagina il primo URL assoluto (http/https) il cui path termina
 * con un'estensione di file nota. Ritorna 0 e riempie out se trovato. */
static int dl_extract_direct(const char *html, long len, char *out, size_t osz) {
    for (long i = 0; i + 8 < len; i++) {
        if (strncmp(html + i, "http://", 7) != 0 && strncmp(html + i, "https://", 8) != 0)
            continue;
        long j = i;
        char cand[1024]; size_t cl = 0;
        while (j < len && cl + 1 < sizeof(cand)) {
            char c = html[j];
            if (c==' ' || c=='"' || c=='\'' || c=='<' || c=='>' || c==')' ||
                c=='\r' || c=='\n' || c=='\\') break;
            cand[cl++] = c; j++;
        }
        cand[cl] = 0;
        /* ripulisci entita' html comuni */
        char *amp;
        while ((amp = strstr(cand, "&amp;")) != NULL)
            memmove(amp + 1, amp + 5, strlen(amp + 5) + 1);
        /* estensione sul path (prima di ? o #) */
        char pathpart[1024];
        snprintf(pathpart, sizeof(pathpart), "%s", cand);
        char *q = strchr(pathpart, '?'); if (q) *q = 0;
        q = strchr(pathpart, '#'); if (q) *q = 0;
        if (dl_is_file_ext(pathpart) && !(g_dl_accept_any && dl_is_page_asset_ext(pathpart))) {
            snprintf(out, osz, "%s", cand);
            return 0;
        }
        i = j;
    }
    return -1;
}

/* ===================== v75: resolver per provider =====================
 * AkiraBox/VikingFile/Filek usano Cloudflare: la risoluzione diretta puo'
 * fallire (challenge JS non eseguibile in C). Per questi esiste la via
 * TorBox (API key in /data/ps_play/torbox.key, resolver lato server,
 * nessun PC). BuzzHeavier/DataNodes/MediaFire hanno flussi HTTP puri.
 * ===================================================================== */

static int dl_str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (strncasecmp(p, needle, nl) == 0) return 1;
    return 0;
}

/* Codifica URL (percent-encoding) per form body. */
static void dl_url_encode(const char *in, char *out, size_t osz) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && o + 4 < osz; p++) {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
            *p == '.' || *p == '~') {
            out[o++] = (char)*p;
        } else {
            out[o++] = '%'; out[o++] = hex[*p >> 4]; out[o++] = hex[*p & 15];
        }
    }
    out[o] = 0;
}

/* Estrae il primo URL http(s) dal valore di una chiave JSON
 * ("download_url", "url", ...). 0 = ok. */
static int dl_json_pick_url(const char *js, const char *key,
                            char *out, size_t osz) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return -1;
    p += strlen(pat);
    p = strchr(p, '"');
    if (!p) return -1;
    p++;
    size_t i = 0;
    while (p[i] && p[i] != '"' && i + 1 < osz) {
        if (p[i] == '\\' && p[i + 1] == '/') { out[i] = '/'; i++; p++; }
        else out[i] = p[i];
        i++;
    }
    out[i] = 0;
    return strncmp(out, "http", 4) == 0 ? 0 : -1;
}

/* Segue i redirect di url (max 8) e ritorna l'URL finale effettivo.
 * Utile per gli endpoint download che rispondono 302 all'URL storage.
 * Ritorna -1 se la destinazione e' una pagina HTML (non un file). */
static int dl_fetch_final_url(const char *url_in, const char *referer,
                              char *final, size_t fsz) {
    char url[1024];
    snprintf(url, sizeof(url), "%s", url_in);
    int redirects = 0;
next_url:;
    char host[256], path[2048];
    int port, use_tls;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0)
        return -1;
    int fd = tcp_connect(host, port, use_tls);
    if (fd < 0) return -1;
    dl_conn conn; conn.fd = fd; conn.ssl = NULL;
    if (use_tls) {
        conn.ssl = calloc(1, sizeof(mbedtls_ssl_context));
        if (!conn.ssl || pp_tls_handshake(&conn.fd, conn.ssl, host) != 0) {
            free(conn.ssl); close(fd); return -1;
        }
    }
    char req[2900];
    int rl = snprintf(req, sizeof(req),
        "GET %s HTTP/1.1\r\nHost: %s\r\n"
        "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36\r\n"
        "Accept: */*\r\n"
        "%s%s%s"
        "Range: bytes=0-0\r\nConnection: close\r\n\r\n",
        path, host,
        referer ? "Referer: " : "", referer ? referer : "",
        referer ? "\r\n" : "");
    if (send_all(&conn, req, rl) != 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    char line[1024];
    if (read_line(&conn, line, sizeof(line)) <= 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    int status = 0; sscanf(line, "HTTP/%*s %d", &status);
    char location[1024]; location[0] = 0;
    char ctype[256]; ctype[0] = 0;
    for (;;) {
        int l = read_line(&conn, line, sizeof(line));
        if (l <= 0) break;
        if (strncasecmp(line, "Location:", 9) == 0) {
            const char *v = line + 9; while (*v == ' ') v++;
            snprintf(location, sizeof(location), "%s", v);
        } else if (strncasecmp(line, "Content-Type:", 13) == 0) {
            snprintf(ctype, sizeof(ctype), "%s", line + 13);
        }
    }
    if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
    close(fd);
    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308)
        && location[0] && redirects < 8) {
        if (strncmp(location, "http", 4) == 0)
            snprintf(url, sizeof(url), "%s", location);
        else if (location[0] == '/')
            snprintf(url, sizeof(url), "%s://%s%s",
                     use_tls ? "https" : "http", host, location);
        else return -1;
        redirects++;
        goto next_url;
    }
    if (status >= 200 && status < 400) {
        if (ctype[0] && dl_str_contains_ci(ctype, "html")) return -1;
        snprintf(final, fsz, "%s", url);
        return 0;
    }
    return -1;
}

/* POST form (application/x-www-form-urlencoded) e leggi la risposta
 * (max 64KB, body non chunked). 0 = ok. */
static int dl_post_read(const char *url, const char *body, const char *authz,
                        char **out_buf) {
    char host[256], path[2048];
    int port, use_tls;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0)
        return -1;
    int fd = tcp_connect(host, port, use_tls);
    if (fd < 0) return -1;
    dl_conn conn; conn.fd = fd; conn.ssl = NULL;
    if (use_tls) {
        conn.ssl = calloc(1, sizeof(mbedtls_ssl_context));
        if (!conn.ssl || pp_tls_handshake(&conn.fd, conn.ssl, host) != 0) {
            free(conn.ssl); close(fd); return -1;
        }
    }
    char req[3600];
    int rl = snprintf(req, sizeof(req),
        "POST %s HTTP/1.1\r\nHost: %s\r\n"
        "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36\r\n"
        "%s%s%s"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: %zu\r\n"
        "Accept: application/json\r\nConnection: close\r\n\r\n%s",
        path, host,
        authz ? "Authorization: " : "", authz ? authz : "",
        authz ? "\r\n" : "",
        strlen(body), body);
    if (send_all(&conn, req, (size_t)rl) != 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    char line[1024];
    if (read_line(&conn, line, sizeof(line)) <= 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    int status = 0; sscanf(line, "HTTP/%*s %d", &status);
    long content_len = 64 * 1024;
    for (;;) {
        int l = read_line(&conn, line, sizeof(line));
        if (l <= 0) break;
        if (strncasecmp(line, "Content-Length:", 15) == 0) {
            long v = atol(line + 15);
            if (v > 0 && v < content_len) content_len = v;
        }
    }
    char *buf = malloc((size_t)content_len + 1);
    if (!buf) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd); return -1;
    }
    long got = 0;
    while (got < content_len) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) break;
        ssize_t r = dl_recv(&conn, buf + got, (size_t)(content_len - got));
        if (r <= 0) break;
        got += r;
    }
    if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
    close(fd);
    if (got <= 0) { free(buf); return -1; }
    buf[got] = 0;
    *out_buf = buf;
    (void)status;
    return 0;
}

/* ---- TorBox: API key salvata in /data/ps_play/torbox.key ---- */
static int dl_torbox_key(char *out, size_t osz) {
    FILE *f = fopen(PP_DIR_CONFIG "/torbox.key", "r");
    if (!f) return -1;
    if (!fgets(out, (int)osz, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    while (out[0] == ' ') memmove(out, out + 1, strlen(out));
    return out[0] ? 0 : -1;
}

/* TorBox webdl: risolve un link hosting protetto lato server. */
static int dl_resolve_torbox(const char *link, char *out, size_t osz) {
    char key[128];
    if (dl_torbox_key(key, sizeof(key)) != 0) return -1;
    char enc[1100];
    dl_url_encode(link, enc, sizeof(enc));
    char body[1200];
    snprintf(body, sizeof(body), "link=%s", enc);
    char auth[200];
    snprintf(auth, sizeof(auth), "Bearer %s", key);
    char *js = NULL;
    if (dl_post_read("https://api.torbox.app/v1/api/webdl/create",
                     body, auth, &js) != 0 || !js)
        return -1;
    int rc = dl_json_pick_url(js, "download_url", out, osz);
    if (rc != 0) rc = dl_json_pick_url(js, "url", out, osz);
    free(js);
    return rc;
}

/* ---- Real-Debrid: API key salvata in /data/ps_play/config/realdebrid.key ---- */
static int dl_rd_key(char *out, size_t osz) {
    FILE *f = fopen(PP_DIR_CONFIG "/realdebrid.key", "r");
    if (!f) return -1;
    if (!fgets(out, (int)osz, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    while (out[0] == ' ') memmove(out, out + 1, strlen(out));
    return out[0] ? 0 : -1;
}

/* Real-Debrid unrestrict: risolve un link hosting protetto lato server.
 * POST /rest/1.0/unrestrict/link -> JSON { "download": "https://..." } */
static int dl_resolve_rd(const char *link, char *out, size_t osz) {
    char key[160];
    if (dl_rd_key(key, sizeof(key)) != 0) return -1;
    char enc[1100];
    dl_url_encode(link, enc, sizeof(enc));
    char body[1200];
    snprintf(body, sizeof(body), "link=%s", enc);
    char auth[200];
    snprintf(auth, sizeof(auth), "Bearer %s", key);
    char *js = NULL;
    if (dl_post_read("https://api.real-debrid.com/rest/1.0/unrestrict/link",
                     body, auth, &js) != 0 || !js)
        return -1;
    int rc = dl_json_pick_url(js, "download", out, osz);
    free(js);
    return rc;
}

/* ---- v8.13: AllDebrid and Premiumize (keys in /data/ps_play/config) ---- */
static int dl_key_file(const char *name, char *out, size_t osz) {
    char path[256];
    snprintf(path, sizeof(path), PP_DIR_CONFIG "/%s", name);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)osz, f)) { fclose(f); return -1; }
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
    while (out[0] == ' ') memmove(out, out + 1, strlen(out));
    return out[0] ? 0 : -1;
}
/* GET /v4/link/unlock -> {"status":"success","data":{"link":"https://..."}} */
static int dl_resolve_alldebrid(const char *link, char *out, size_t osz) {
    char key[160];
    if (dl_key_file("alldebrid.key", key, sizeof(key)) != 0) return -1;
    char enc[1100], url[1500];
    dl_url_encode(link, enc, sizeof(enc));
    snprintf(url, sizeof(url), "https://api.alldebrid.com/v4/link/unlock?agent=psplay&apikey=%s&link=%s", key, enc);
    char *js = NULL;
    long jl = dl_fetch_page(url, "application/json,*/*", NULL, &js);
    if (jl <= 0 || !js) { free(js); return -1; }
    int rc = strstr(js, "\"success\"") ? dl_json_pick_url(js, "link", out, osz) : -1;
    free(js);
    return rc;
}
/* POST /api/transfer/directdl -> {"status":"success","content":[{"link":"https://..."}]} */
static int dl_resolve_premiumize(const char *link, char *out, size_t osz) {
    char key[160];
    if (dl_key_file("premiumize.key", key, sizeof(key)) != 0) return -1;
    char enc[1100], body[1400];
    dl_url_encode(link, enc, sizeof(enc));
    snprintf(body, sizeof(body), "apikey=%s&src=%s", key, enc);
    char *js = NULL;
    if (dl_post_read("https://www.premiumize.me/api/transfer/directdl", body, NULL, &js) != 0 || !js)
        return -1;
    int rc = strstr(js, "\"success\"") ? dl_json_pick_url(js, "link", out, osz) : -1;
    free(js);
    return rc;
}

/* AkiraBox: pagina -> href download-button -> redirect finale. */
static int dl_resolve_akirabox(const char *page_url, char *out, size_t osz) {
    /* info API (validazione nome/size; il link diretto non e' inclusa) */
    char api[1500];
    char enc[1000];
    dl_url_encode(page_url, enc, sizeof(enc));
    snprintf(api, sizeof(api), "https://akirabox.com/api/files?url=%s", enc);
    char *js = NULL;
    long jl = dl_fetch_page(api, "application/json,*/*", NULL, &js);
    free(js); (void)jl;

    char *html = NULL;
    long len = dl_fetch_page(page_url,
        "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
        NULL, &html);
    if (len <= 0 || !html) return -1;

    int rc = -1;
    /* 1) href vicino a "download-button" */
    char *p = strstr(html, "download-button");
    if (!p) p = strstr(html, "downloadButton");
    if (!p) p = strstr(html, "download_btn");
    if (p) {
        char *h = strstr(p, "href=");
        if (h) {
            char quote = h[5];
            const char *u = h + 6;
            if (quote == '\'' || quote == '"') {
                char cand[1024]; size_t ci = 0;
                while (u[ci] && u[ci] != quote && ci + 1 < sizeof(cand)) {
                    cand[ci] = u[ci]; ci++;
                }
                cand[ci] = 0;
                if (cand[0] == '/') {
                    char tmp[1200];
                    snprintf(tmp, sizeof(tmp), "https://akirabox.com%s", cand);
                    snprintf(cand, sizeof(cand), "%s", tmp);
                }
                if (strncmp(cand, "http", 4) == 0)
                    rc = dl_fetch_final_url(cand, page_url, out, osz);
            }
        }
    }
    /* 2) variabile fileUrl nello script inline */
    if (rc != 0) {
        char *f = strstr(html, "fileUrl");
        if (f) {
            f = strchr(f, '"');
            if (f) {
                f++;
                char cand[1024]; size_t ci = 0;
                while (f[ci] && f[ci] != '"' && ci + 1 < sizeof(cand)) {
                    cand[ci] = f[ci]; ci++;
                }
                cand[ci] = 0;
                if (strncmp(cand, "http", 4) == 0)
                    rc = dl_fetch_final_url(cand, page_url, out, osz);
            }
        }
    }
    free(html);
    return rc;
}

/* BuzzHeighter / DataNodes: API JSON pubblica, poi fallback scrape. */
static int dl_resolve_api_json(const char *page_url, char *out, size_t osz) {
    char *js = NULL;
    long jl = dl_fetch_page(page_url, "application/json,*/*", NULL, &js);
    if (jl > 0 && js) {
        int rc = dl_json_pick_url(js, "download_url", out, osz);
        if (rc != 0) rc = dl_json_pick_url(js, "url", out, osz);
        if (rc != 0) rc = dl_json_pick_url(js, "downloadUrl", out, osz);
        free(js);
        if (rc == 0) return 0;
    } else free(js);

    char *html = NULL;
    long len = dl_fetch_page(page_url,
        "text/html,application/xhtml+xml,*/*", NULL, &html);
    if (len <= 0 || !html) return -1;
    int rc = dl_extract_direct(html, len, out, osz);
    free(html);
    return rc;
}

/* MediaFire: il link diretto e' nel sorgente della pagina. */
static int dl_resolve_mediafire(const char *page_url, char *out, size_t osz) {
    char *html = NULL;
    long len = dl_fetch_page(page_url, "text/html,*/*", NULL, &html);
    if (len <= 0 || !html) return -1;
    int rc = -1;
    for (long i = 0; i + 30 < len && rc != 0; i++) {
        if (strncmp(html + i, "https://download", 16) != 0 &&
            strncmp(html + i, "http://download", 15) != 0) continue;
        long j = i; char cand[1024]; size_t cl = 0;
        while (j < len && cl + 1 < sizeof(cand)) {
            char c = html[j];
            if (c == '"' || c == '\'' || c == '<' || c == '>' || c == ' ' ||
                c == '\r' || c == '\n' || c == '\\') break;
            cand[cl++] = c; j++;
        }
        cand[cl] = 0;
        if (dl_str_contains_ci(cand, "mediafire.com")) {
            snprintf(out, osz, "%s", cand);
            rc = 0;
        }
        i = j;
    }
    free(html);
    return rc;
}

/* Risolve una pagina di hosting nel link diretto al file. 0 = ok. */
/* v7.21: ultima risoluzione bloccata da captcha/browser (letta dal worker subito dopo) */
static volatile int g_resolve_blocked;
/* Torrent & DL: a connected cloud account (Real-Debrid, AllDebrid...) unlocks a hoster's page first, at its full speed */
static int (*volatile g_unlocker)(const char *, char *, size_t);
void pp_dl_set_unlocker(int (*fn)(const char *, char *, size_t)) { g_unlocker = fn; }
static int dl_resolve_direct(const char *page_url, char *out, size_t osz) {
    g_resolve_blocked = 0;
    if (g_unlocker && g_unlocker(page_url, out, osz) == 0 && out[0]) {
        pp_dl_elog("RESOLVE engine=cloud url=%s", page_url);
        return 0;
    }
    /* v101.97: PRIMA il resolver completo di pp_resolver.c (YetiShare POST
     * op=download2 -> 302 dlproxy, datanodes, vikingfile, akirabox,
     * buzzheavier), POI il fallback locale. Prima questo motore usava solo
     * il suo subset di provider: molti hosting fallivano in silenzio. */
    {
        char rerr[96] = "";
        pp_res_t rr = pp_resolve(page_url, out, osz, rerr, sizeof(rerr));
        if (rr == PP_RES_OK && out[0]) {
            pp_dl_elog("RESOLVE engine=pp_resolver url=%s", page_url);
            return 0;
        }
        if (rr == PP_RES_CAPTCHA || rr == PP_RES_NEEDSBROWSER)
            g_resolve_blocked = 1;
        if (rr == PP_RES_CAPTCHA || rr == PP_RES_NEEDSBROWSER)
            pp_dl_elog("RESOLVE blocked (%s) url=%s",
                       rr == PP_RES_CAPTCHA ? "captcha" : "needs_browser",
                       page_url);
    }
    /* v75: dispatch per provider, poi fallback generico */
    char host[256]; int port; char path[2048]; int use_tls;
    if (parse_url(page_url, host, sizeof(host), &port,
                  path, sizeof(path), &use_tls) == 0) {
        if (dl_str_contains_ci(host, "akirabox"))
            return dl_resolve_akirabox(page_url, out, osz);
        if (dl_str_contains_ci(host, "buzzheavier"))
            return dl_resolve_api_json(page_url, out, osz);
        if (dl_str_contains_ci(host, "datanodes"))
            return dl_resolve_api_json(page_url, out, osz);
        if (dl_str_contains_ci(host, "mediafire"))
            return dl_resolve_mediafire(page_url, out, osz);
        if (dl_str_contains_ci(host, "vikingfile") ||
            dl_str_contains_ci(host, "vik1ngfile") ||
            dl_str_contains_ci(host, "filek") ||
            dl_str_contains_ci(host, "vault"))
            return dl_resolve_torbox(page_url, out, osz);
    }
    /* v101.104: Real-Debrid come unrestrictor generico — copre TUTTI gli
     * hosting non risolti dai provider specifici (solo se key configurata). */
    {
        char rdk[160];
        if (dl_rd_key(rdk, sizeof(rdk)) == 0) {
            if (dl_resolve_rd(page_url, out, osz) == 0) {
                pp_dl_elog("RESOLVE engine=realdebrid url=%s", page_url);
                return 0;
            }
            pp_dl_elog("RESOLVE realdebrid failed url=%s", page_url);
        }
    }
    /* v8.13: AllDebrid and Premiumize, same role as Real-Debrid */
    if (dl_resolve_alldebrid(page_url, out, osz) == 0) {
        pp_dl_elog("RESOLVE engine=alldebrid url=%s", page_url);
        return 0;
    }
    if (dl_resolve_premiumize(page_url, out, osz) == 0) {
        pp_dl_elog("RESOLVE engine=premiumize url=%s", page_url);
        return 0;
    }
    /* v7.79: cookie-replay con cf_clearance dal browser WebKit della console.
     * Lo scanner pp_bck parte all'apertura della pagina Download; se ha i cookie
     * dell'ultima sessione Cloudflare, un auth-replay HTTPS recupera il link
     * diretto anche dietro Cloudflare. Tentativo aggiuntivo: se fallisce si
     * prosegue col fallback sotto, esattamente come prima. */
    {
        extern int pp_bck_resolve_url(const char *url, char *out, size_t cap);
        extern int pp_bck_running(void);
        if (pp_bck_running()) {
            char bck_out[1024];
            if (pp_bck_resolve_url(page_url, bck_out, sizeof(bck_out)) == 0 && bck_out[0] && osz > 0) {
                strncpy(out, bck_out, osz - 1);
                out[osz - 1] = 0;
                pp_dl_elog("RESOLVE engine=cookie_replay url=%s -> %s", page_url, bck_out);
                g_resolve_blocked = 0;
                return 0;
            }
        }
    }
    /* fallback generico: pagina -> primo URL con estensione file nota */
    char *html = NULL;
    long len = dl_fetch_page(page_url,
        "text/html,application/xhtml+xml,*/*", NULL, &html);
    if (len <= 0 || !html) return -1;
    int rc = dl_extract_direct(html, len, out, osz);
    free(html);
    return rc;
}

/* accept-any: a download nobody gave a title to is labelled with its file name, so the label follows that name when
 * the server gives the real one. Before, the list went on showing "12345.bin" for a file saved as "real name.dat".
 * old_base = the file name before the change. Call with g_lock held, after s->dest has its new value. */
static void dl_relabel_locked(pp_dl_slot *s, const char *old_base) {
    if (!g_dl_accept_any || !old_base || strncmp(s->label, old_base, sizeof(s->label) - 1) != 0) return;
    const char *nb = strrchr(s->dest, '/');
    snprintf(s->label, sizeof(s->label), "%s", nb ? nb + 1 : s->dest);
}

/* A link that is not obviously a file turned out to be a hosting page (or its server refused the request): turn it
 * into the direct link to the file. Ritorna:
 *    0 = risolto: s->url e s->dest aggiornati, url = link diretto (si riparte da zero)
 *   -1 = non risolto, s->err dice perche'
 *    1 = (solo accept-any) non risolto, ma la pagina e' cio' che il link offre: si scarica cosi' com'e'
 * status / is_page describe the answer that brought us here (accept-any asks the link before resolving it). */
static int dl_slot_resolve(pp_dl_slot *s, char *url, size_t usz, int status, int is_page) {
    char page_url[1024];
    snprintf(page_url, sizeof(page_url), "%s", s->url);   /* the link as it was given, before any redirect */
    DL_STEP("resolve");
    pp_dl_elog("RESOLVE try label=%s url=%s", s->label, page_url);
    char direct[1024];
    if (dl_resolve_direct(page_url, direct, sizeof(direct)) == 0) {
        pthread_mutex_lock(&g_lock);
        snprintf(s->url, sizeof(s->url), "%s", direct);
        /* aggiorna anche il nome file di destinazione */
        char fn2[256];
        url_filename(direct, fn2, sizeof(fn2));
        char *slash = strrchr(s->dest, '/');
        if (slash && fn2[0]) {
            char dir[512], was[256];
            snprintf(was, sizeof(was), "%s", slash + 1);
            size_t dl2 = (size_t)(slash - s->dest);
            if (dl2 >= sizeof(dir)) dl2 = sizeof(dir) - 1;
            memcpy(dir, s->dest, dl2); dir[dl2] = 0;
            snprintf(s->dest, sizeof(s->dest), "%s/%s", dir, fn2);
            dl_relabel_locked(s, was);
        }
        pthread_mutex_unlock(&g_lock);
        snprintf(url, usz, "%s", direct);
        pp_dl_elog("RESOLVE OK label=%s direct=%s", s->label, direct);
        return 0;
    }
    pp_dl_elog("RESOLVE FAIL label=%s url=%s", s->label, page_url);
    if (g_resolve_blocked) {
        /* v7.21: pagina dietro captcha/Cloudflare: non la si scarica (su console
         * questo passaggio mandava in crash il motore) e non si riprova */
        pthread_mutex_lock(&g_lock);
        snprintf(s->err, sizeof(s->err), "%s",
                 "verification needed (Cloudflare): X to pass it");
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    if (g_dl_accept_any) {
        /* nothing to resolve: a page is downloaded as the page it is, a refusal is reported as what it was */
        if (is_page) return 1;
        snprintf(s->err, sizeof(s->err), "HTTP %d", status);
        return -1;
    }
    /* v101.118: invece di un errore cieco, scarica la pagina che
     * l'host ha restituito e salvala come <nome>.html: l'utente
     * puo' ispezionarla dal file manager (captcha, link morto,
     * limiti dell'host). Niente piu' download "fantasma". */
    char *page = NULL;
    long plen = dl_fetch_page(page_url,
        "text/html,application/xhtml+xml,*/*", NULL, &page);
    if (plen > 0 && page) {
        pthread_mutex_lock(&g_lock);
        char hd[200];
        snprintf(hd, sizeof(hd), "%s", strrchr(s->dest, '/')
                 ? strrchr(s->dest, '/') + 1 : s->dest);
        char *hdot = strrchr(hd, '.');
        if (hdot) *hdot = 0;
        if (strlen(hd) + 6 < sizeof(hd)) strcat(hd, ".html");
        else { hd[sizeof(hd) - 6] = 0; strcat(hd, ".html"); }
        char hdir[512]; const char *hsl = strrchr(s->dest, '/');
        size_t hdl2 = hsl ? (size_t)(hsl - s->dest) : 0;
        if (hdl2 >= sizeof(hdir)) hdl2 = sizeof(hdir) - 1;
        memcpy(hdir, s->dest, hdl2); hdir[hdl2] = 0;
        snprintf(s->dest, sizeof(s->dest), "%s/%s", hdir, hd);
        pthread_mutex_unlock(&g_lock);
        FILE *hf = fopen(s->dest, "wb");
        if (hf) {
            fwrite(page, 1, (size_t)plen, hf);
            fclose(hf); sync();
            s->have = plen;   /* il file resta (no cleanup 0-byte) */
        }
        free(page);
        snprintf(s->err, sizeof(s->err),
                 "HTML page saved as .html (captcha/link morto?)");
    } else {
        if (page) free(page);
        snprintf(s->err, sizeof(s->err),
                 "hosting page blocked (captcha/browser) — usa il tunnel dallo shop");
    }
    return -1;
}

/* Scarica un slot. Ritorna 0 ok / -1 errore / 1 pausa / 2 cancel. */

/* ---------------------------------------------------------------- several connections per file (Torrent & DL) */
/* Many servers and CDNs hold each connection to a speed of their own, so one connection leaves most of the line idle.
 * When the server answers a range (206) and the file is big enough, the part still missing is split into N parts
 * (pp_dl_set_connections, 1-16, default 8), each fetched on its own connection with "Range: bytes=a-b" and written at
 * its place in the file (pwrite). The parts are noted in "<file>.ptdlparts" every 2 s: after a pause, a restart or a
 * failure each part goes on from where it was. A part that fails is tried again (5 times); if it still fails the
 * download stops with that error, and the usual retry/wait logic of the worker takes over (the parts stay). With a
 * speed limit set, or a server that sends no ranges, it stays on one connection. */
static void pp_dl_elog(const char *fmt, ...);
static int dl_err_is_transient(const char *err);
#define PP_DL_PAR_MIN    (16L * 1024 * 1024)   /* less than this still to come: one connection is enough */
#define PP_DL_PAR_MAX    16
#define PP_DL_PAR_BUF    (256 * 1024)
static volatile int g_dl_conns = 8;
void pp_dl_set_connections(int n) { g_dl_conns = n < 1 ? 1 : n > PP_DL_PAR_MAX ? PP_DL_PAR_MAX : n; }

typedef struct { long from, to; volatile long done; } dl_seg;
typedef struct dl_par dl_par;
struct dl_par {
    pp_dl_slot *s;
    char host[256], path[2048];
    int port, use_tls;
    int fd;                      /* the file */
    long total, base;            /* [base, total) is split into the parts */
    int nseg;
    dl_seg seg[PP_DL_PAR_MAX];
    volatile int stop;           /* the parts end (pause, cancel, a part that failed for good) */
    volatile int failed, noranges;
    char err[96];
    pthread_mutex_t mx;
};
typedef struct { dl_par *p; int i; } dl_par_job;

static void dl_par_side(const pp_dl_slot *s, char *out, size_t cap) { snprintf(out, cap, "%s.ptdlparts", s->dest); }

static void dl_par_save(dl_par *p)
{
    char side[640], tmp[660];
    dl_par_side(p->s, side, sizeof side);
    snprintf(tmp, sizeof tmp, "%s.tmp", side);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "PTDLPARTS 1 %ld %ld %d\n", p->total, p->base, p->nseg);
    for (int i = 0; i < p->nseg; i++) fprintf(f, "%ld %ld %ld\n", p->seg[i].from, p->seg[i].to, p->seg[i].done);
    fflush(f); fsync(fileno(f)); fclose(f);
    rename(tmp, side);
}
/* the parts noted for this file, if they are for a file of this size; 0 = none */
static int dl_par_load(dl_par *p)
{
    char side[640], line[160];
    dl_par_side(p->s, side, sizeof side);
    FILE *f = fopen(side, "r");
    if (!f) return 0;
    long total = 0, base = 0; int n = 0, ok = 0;
    if (fgets(line, sizeof line, f) && sscanf(line, "PTDLPARTS 1 %ld %ld %d", &total, &base, &n) == 3 &&
        total == p->total && n >= 1 && n <= PP_DL_PAR_MAX) {
        ok = 1;
        for (int i = 0; i < n && ok; i++) {
            long a, b, d;
            if (!fgets(line, sizeof line, f) || sscanf(line, "%ld %ld %ld", &a, &b, &d) != 3 || a < 0 || b > total || a > b || d < 0 || d > b - a) ok = 0;
            else { p->seg[i].from = a; p->seg[i].to = b; p->seg[i].done = d; }
        }
        if (ok) { p->nseg = n; p->base = base; }
    }
    fclose(f);
    return ok;
}

/* one connection for one part: from where it got to, to its end. 0 = the part is complete, -1 = it stopped short
 * (p->err says why), -3 = the server sent the whole file instead of the range */
static int dl_par_fetch(dl_par *p, dl_seg *g, char *buf)
{
    const long a = g->from + g->done, b = g->to - 1;
    if (a > b) return 0;
    int fd = tcp_connect(p->host, p->port, p->use_tls);
    if (fd < 0) { snprintf(p->err, sizeof p->err, "connection failed"); return -1; }
    dl_conn c; c.fd = fd; c.ssl = NULL;
    if (p->use_tls) {
        c.ssl = calloc(1, sizeof(mbedtls_ssl_context));
        if (!c.ssl || pp_tls_handshake(&c.fd, c.ssl, p->host) != 0) { free(c.ssl); close(fd); snprintf(p->err, sizeof p->err, "TLS handshake failed"); return -1; }
    }
    char req[6400], cfh[4600];
    extern int pp_cfproxy_headers_for(const char*, char*, size_t);
    int rl;
    if (pp_cfproxy_headers_for(p->host, cfh, sizeof cfh))
        rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\n%sAccept: */*\r\nConnection: close\r\n", p->path, p->host, cfh);
    else
        rl = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                      "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36\r\nAccept: */*\r\nReferer: %s://%s/\r\nConnection: close\r\n",
                      p->path, p->host, p->use_tls ? "https" : "http", p->host);
    rl += snprintf(req + rl, sizeof req - rl, "Range: bytes=%ld-%ld\r\n\r\n", a, b);
    int rc = -1;
    char line[1024];
    if (send_all(&c, req, rl) != 0) { snprintf(p->err, sizeof p->err, "request send failed"); goto out; }
    if (read_line(&c, line, sizeof line) <= 0) { snprintf(p->err, sizeof p->err, "no response"); goto out; }
    int status = 0; sscanf(line, "HTTP/%*s %d", &status);
    while (read_line(&c, line, sizeof line) > 0) {}
    if (status == 200) { rc = -3; snprintf(p->err, sizeof p->err, "no ranges"); goto out; }
    if (status != 206) { snprintf(p->err, sizeof p->err, "HTTP %d", status); goto out; }
    for (;;) {
        if (p->stop) { snprintf(p->err, sizeof p->err, "stopped"); break; }
        const long left = g->to - (g->from + g->done);
        if (left <= 0) { rc = 0; break; }
        struct pollfd pf = { fd, POLLIN, 0 };
        if (!c.ssl || mbedtls_ssl_get_bytes_avail(c.ssl) == 0)
            if (poll(&pf, 1, PP_DL_IO_TIMEOUT_MS) <= 0) { snprintf(p->err, sizeof p->err, "network timeout"); break; }
        ssize_t n = dl_recv(&c, buf, left < PP_DL_PAR_BUF ? (size_t)left : PP_DL_PAR_BUF);
        if (n <= 0) { snprintf(p->err, sizeof p->err, "connection closed"); break; }
        if (pwrite(p->fd, buf, (size_t)n, g->from + g->done) != n) { snprintf(p->err, sizeof p->err, "could not write file (errno=%d)", errno); p->failed = 1; p->stop = 1; break; }
        __atomic_add_fetch(&g->done, n, __ATOMIC_RELAXED);
    }
out:
    if (c.ssl) { pp_tls_end(c.ssl); free(c.ssl); }
    close(fd);
    return rc;
}
static void *dl_par_worker(void *arg)
{
    dl_par_job *j = arg;
    dl_par *p = j->p;
    dl_seg *g = &p->seg[j->i];
    char *buf = malloc(PP_DL_PAR_BUF);
    int tries = 0;
    while (buf && !p->stop && g->done < g->to - g->from) {
        const long before = g->done;
        const int r = dl_par_fetch(p, g, buf);
        if (r == 0) break;
        if (r == -3) { p->noranges = 1; p->stop = 1; break; }
        if (p->stop) break;
        if (g->done > before) tries = 0;          /* it moved on: a fresh count */
        if (++tries > 5 || !dl_err_is_transient(p->err)) {
            pthread_mutex_lock(&p->mx);
            if (!p->failed) { p->failed = 1; snprintf(p->s->err, sizeof p->s->err, "%s", p->err); }
            pthread_mutex_unlock(&p->mx);
            p->stop = 1; break;
        }
        for (int w = 0; w < (1 << (tries < 4 ? tries : 3)) * 10 && !p->stop; w++) usleep(100000);
    }
    free(buf);
    return NULL;
}
/* the download in parts: 0 done, 1 paused, 2 cancelled, -1 failed (s->err), -3 the server sends no ranges after all */
static int dl_par_run(pp_dl_slot *s, const char *host, int port, int use_tls, const char *path, long base, long total)
{
    dl_par *p = calloc(1, sizeof *p);
    if (!p) return -1;
    p->s = s; p->port = port; p->use_tls = use_tls; p->total = total; p->base = base;
    snprintf(p->host, sizeof p->host, "%s", host); snprintf(p->path, sizeof p->path, "%s", path);
    pthread_mutex_init(&p->mx, NULL);
    if (!dl_par_load(p)) {
        int n = g_dl_conns;
        const long rest = total - base;
        if (n > rest / (1024 * 1024)) n = (int)(rest / (1024 * 1024));   /* parts of at least 1 MB */
        if (n < 1) n = 1;
        p->nseg = n;
        for (int i = 0; i < n; i++) {
            p->seg[i].from = base + rest * i / n;
            p->seg[i].to = base + rest * (i + 1) / n;
            p->seg[i].done = 0;
        }
    }
    p->fd = open(s->dest, O_WRONLY | O_CREAT, 0666);
    if (p->fd < 0) { snprintf(s->err, sizeof s->err, "could not write file (errno=%d)", errno); free(p); return -1; }
    dl_par_save(p);
    pp_dl_elog("PARTS label=%s parts=%d base=%ld total=%ld", s->label, p->nseg, p->base, total);
    pthread_t th[PP_DL_PAR_MAX]; dl_par_job jobs[PP_DL_PAR_MAX]; int started = 0;
    for (int i = 0; i < p->nseg; i++) {
        jobs[i].p = p; jobs[i].i = i;
        if (p->seg[i].done >= p->seg[i].to - p->seg[i].from) { th[i] = 0; continue; }
        if (pthread_create(&th[i], NULL, dl_par_worker, &jobs[i]) == 0) started++; else th[i] = 0;
    }
    s->total = total;
    struct timespec t0, t1, tsave;
    clock_gettime(CLOCK_MONOTONIC, &t0); tsave = t0;
    long last = -1, win0 = -1;
    int result = 0;
    for (;;) {
        long sum = 0, want = 0;
        for (int i = 0; i < p->nseg; i++) { sum += p->seg[i].done; want += p->seg[i].to - p->seg[i].from; }
        s->have = p->base + sum;
        if (win0 < 0) win0 = sum;
        if (sum >= want) break;
        if (s->cancel_req) { result = 2; break; }
        if (s->pause_req) { result = 1; break; }
        if (!g_sched_open) { s->sched_paused = 1; snprintf(s->err, sizeof s->err, "waiting for download hours"); result = 1; break; }
        if (p->noranges) { result = -3; break; }
        if (p->failed || (p->stop && started)) { result = -1; break; }
        usleep(250000);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const double dt = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
        if (dt >= 1.0) {
            s->kbps = (float)((double)(sum - win0) / dt / 1024.0);
            const long long before = s->elapsed_ms;
            s->elapsed_ms += (long long)(dt * 1000.0);
            if (before / 60000 != s->elapsed_ms / 60000) queue_save();
            win0 = sum; t0 = t1;
        }
        if (t1.tv_sec - tsave.tv_sec >= 2 && sum != last) { dl_par_save(p); last = sum; tsave = t1; }
    }
    p->stop = 1;
    for (int i = 0; i < p->nseg; i++) if (th[i]) pthread_join(th[i], NULL);
    long sum = 0, want = 0;
    for (int i = 0; i < p->nseg; i++) { sum += p->seg[i].done; want += p->seg[i].to - p->seg[i].from; }
    s->have = p->base + sum;
    char side[640]; dl_par_side(s, side, sizeof side);
    if (sum >= want) {
        if (ftruncate(p->fd, total) != 0) {}   /* a longer leftover file of the same name: cut to size */
        fsync(p->fd);
        result = 0;
        remove(side);
    } else if (result == 2 || result == -3) remove(side);
    else dl_par_save(p);
    close(p->fd);
    if (result == -1 && !s->err[0]) snprintf(s->err, sizeof s->err, "%s", p->err[0] ? p->err : "a part failed");
    pthread_mutex_destroy(&p->mx);
    free(p);
    return result;
}

static int download_slot(pp_dl_slot *s) {
    char url[1024];
    snprintf(url, sizeof(url), "%s", s->url);
    long offset = s->have;
    char par_side[640]; struct stat par_st;
    dl_par_side(s, par_side, sizeof par_side);
    const int par_resume = stat(par_side, &par_st) == 0;   /* a download in parts: its file has holes, ask from 0 */
    if (par_resume) offset = 0;

    /* v71: se lo slot punta a una pagina di hosting, risolvila nel link
     * diretto prima di iniziare (salta se l'URL e' gia' un file noto).
     * accept-any: the name in the URL decides nothing. The link is asked first, and only an answer that is a web
     * page (or a refusal) makes it a hosting page to resolve: any other answer is the file, whatever its type.
     * Before, a file whose extension was not in the list above went to the resolver and failed as "an HTML page". */
    int ask_first = 0;
    if (s->resolve_page) {
        char cur_fn[256];
        url_filename(url, cur_fn, sizeof(cur_fn));
        /* v101.118: anche la query puo' dichiarare un file ("?f=nome.mp4") */
        if (!dl_is_file_ext(cur_fn) && !dl_url_query_file_ext(url)) {
            if (g_dl_accept_any) ask_first = 1;
            else {
                if (dl_slot_resolve(s, url, sizeof(url), 0, 1) != 0) return -1;
                offset = 0;
            }
        }
    }

    int redirects = 0, no_par = 0;
redirect:;
    char host[256], path[2048];
    int port, use_tls;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0) {
        snprintf(s->err, sizeof(s->err), "Invalid URL"); return -1;
    }
    int fd = tcp_connect(host, port, use_tls);
    if (fd < 0) { snprintf(s->err, sizeof(s->err), "connection failed"); return -1; }
    dl_conn conn; conn.fd = fd; conn.ssl = NULL;
    if (use_tls) {
        conn.ssl = calloc(1, sizeof(mbedtls_ssl_context));
        /* NB: &conn.fd e' storage stabile: le callback bio lo usano per
         * tutta la vita della connessione, anche dopo il return. */
        if (!conn.ssl || pp_tls_handshake(&conn.fd, conn.ssl, host) != 0) {
            int tlse = pp_tls_last_error();
            free(conn.ssl); close(fd);
            if (tlse) snprintf(s->err, sizeof(s->err), "TLS handshake failed (-0x%04x)", -tlse);
            else      snprintf(s->err, sizeof(s->err), "TLS handshake failed");
            return -1;
        }
    }

    char req[6144];
    /* v101.98: se cfproxy ha una sessione browser per questo host,
     * inietta UA del browser PS5 + cookie di clearance (cf_clearance):
     * il server vede la sessione che ha superato la challenge. */
    char cfh[4600];
    extern int pp_cfproxy_headers_for(const char*, char*, size_t);
    int rl;
    if (pp_cfproxy_headers_for(host, cfh, sizeof(cfh))) {
        rl = snprintf(req, sizeof(req),
            "GET %s HTTP/1.1\r\nHost: %s\r\n%s"
            "Accept: */*\r\nConnection: close\r\n", path, host, cfh);
    } else {
        /* v101.108: UA da browser — "PSPlay/3.0" viene respinto (403)
         * dalla maggior parte degli host/CDN anti-hotlink. */
        rl = snprintf(req, sizeof(req),
            "GET %s HTTP/1.1\r\nHost: %s\r\n"
            "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
            "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36\r\n"
            "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\n"
            "Accept-Language: en-US,en;q=0.9\r\n"
            "Referer: %s://%s/\r\n"
            "Connection: close\r\n", path, host, use_tls ? "https" : "http", host);
    }
    if (offset > 0 || (!no_par && g_dl_conns > 1 && g_dl_speed_cap_kbps <= 0))   /* bytes=0- too: a 206 says it can do parts */
        rl += snprintf(req + rl, sizeof(req) - rl, "Range: bytes=%ld-\r\n", offset);
    rl += snprintf(req + rl, sizeof(req) - rl, "\r\n");
    if (send_all(&conn, req, rl) != 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        snprintf(s->err, sizeof(s->err), "request send failed"); return -1;
    }

    char line[1024];
    if (read_line(&conn, line, sizeof(line)) <= 0) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        snprintf(s->err, sizeof(s->err), "no response"); return -1;
    }
    int status = 0; sscanf(line, "HTTP/%*s %d", &status);

    long content_len = -1; int chunked = 0;
    char location[1024]; location[0] = 0;
    char ctype[96]; ctype[0] = 0;
    int attachment = 0;   /* accept-any: the server says "save this", so it is a file even when it is HTML */
    for (;;) {
        int l = read_line(&conn, line, sizeof(line));
        if (l <= 0) break;
        if (strncasecmp(line, "Content-Length:", 15) == 0)
            content_len = atol(line + 15);
        else if (strncasecmp(line, "Content-Type:", 13) == 0) {
            const char *v = line + 13; while (*v == ' ') v++;
            snprintf(ctype, sizeof(ctype), "%s", v);
            char *sc = strchr(ctype, ';'); if (sc) *sc = 0;
        }
        else if (strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
                 strstr(line + 18, "chunked")) chunked = 1;
        else if (strncasecmp(line, "Content-Disposition:", 20) == 0) {
            const char *v = line + 20;
            if (dl_str_contains_ci(v, "attachment")) attachment = 1;
            const char *fnm = strstr(v, "filename*=UTF-8");
            if (fnm) { fnm = strchr(fnm, 39); if (fnm) fnm += 3; }
            else { fnm = strstr(v, "filename="); if (fnm) { fnm += 9; if (*fnm == 34) fnm++; } }
            if (fnm) {
                char t[256]; int ti = 0;
                while (*fnm && *fnm != 34 && *fnm != ';' && ti < 250) t[ti++] = *fnm++;
                t[ti] = 0;
                char dec[256]; size_t di = 0;
                for (size_t i2 = 0; t[i2] && di + 1 < sizeof(dec); i2++) {
                    if (t[i2] == '%' && t[i2+1] && t[i2+2]) { int vv; sscanf(t+i2+1, "%2x", &vv); dec[di++] = (char)vv; i2 += 2; }
                    else dec[di++] = t[i2];
                }
                dec[di] = 0;
                for (size_t i2 = 0; dec[i2]; i2++) {
                    char c2 = dec[i2];
                    if (c2 == '/' || c2 == 92 || c2 == '<' || c2 == '>' || c2 == ':' ||
                        c2 == '"' || c2 == '|' || c2 == '?' || c2 == '*' ||
                        (unsigned char)c2 < 32) dec[i2] = '_';
                }
                if (di > 0) {
                    const char *base = strrchr(s->dest, '/');
                    base = base ? base + 1 : s->dest;
                    /* v101.118: prima il rename scattava solo senza estensione
                     * o su "download.bin*": i placeholder tipo "get.bin" o
                     * "dl.bin" (URL senza nome) ignoravano il vero nome file
                     * dichiarato dal server. Ora coprono tutti i placeholder. */
                    if (dl_placeholder_name(base)) {
                        pthread_mutex_lock(&g_lock);
                        char dir[512], was[256]; const char *sl = strrchr(s->dest, '/');
                        snprintf(was, sizeof(was), "%s", base);
                        size_t dl2 = sl ? (size_t)(sl - s->dest) : 0;
                        if (dl2 >= sizeof(dir)) dl2 = sizeof(dir) - 1;
                        memcpy(dir, s->dest, dl2); dir[dl2] = 0;
                        snprintf(s->dest, sizeof(s->dest), "%s/%s", dir, dec);
                        dl_relabel_locked(s, was);
                        pthread_mutex_unlock(&g_lock);
                    }
                }
            }
        }
        else if (strncasecmp(line, "Location:", 9) == 0) {
            const char *v = line + 9; while (*v == ' ') v++;
            snprintf(location, sizeof(location), "%s", v);
        }
    }

    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308)
        && location[0] && redirects < 5) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        if (strncmp(location, "http", 4) == 0)
            snprintf(url, sizeof(url), "%s", location);
        else if (location[0] == '/')
            snprintf(url, sizeof(url), "%s://%s%s",
                     use_tls ? "https" : "http", host, location);
        else { snprintf(s->err, sizeof(s->err), "relative redirect not supported"); return -1; }
        redirects++;
        goto redirect;
    }
    /* accept-any: the link has answered. A file of any type goes straight on to the download below; a web page
     * (not sent as an attachment) or a refusal is the hosting-page case, resolved now - once. */
    if (ask_first) {
        ask_first = 0;
        const int answered = status == 200 || status == 206;
        const int is_page = answered && !attachment && dl_ctype_is_page(ctype);
        if (is_page || !answered) {
            if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
            close(fd);
            const int r = dl_slot_resolve(s, url, sizeof(url), status, is_page);
            if (r < 0) return -1;
            if (r == 0) offset = 0;   /* another link: from its first byte */
            redirects = 0;
            goto redirect;            /* r == 1: the same link again, this time keeping what it sends */
        }
    }
    if (status == 200 && offset > 0) offset = 0; /* server senza Range: ricomincia */
    if (status != 200 && status != 206) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        snprintf(s->err, sizeof(s->err), "HTTP %d", status); return -1;
    }

    if (status == 200 || content_len >= 0)
        s->total = (content_len >= 0) ? offset + content_len : -1;

    /* v101.108: se il nome di destinazione non ha estensione (o e' il
     * placeholder .bin) e il server dichiara un Content-Type noto,
     * aggiungi l'estensione giusta invece di salvare tutto come .bin. */
    if (offset == 0 && ctype[0]) {
        const char *base = strrchr(s->dest, '/');
        base = base ? base + 1 : s->dest;
        const char *dot = strrchr(base, '.');
        int bin_ph = dot && (!strncasecmp(dot, ".bin", 5) || !strncasecmp(dot, ".exfat", 7));
        if (!dot || bin_ph) {
            /* v101.118: mappa estesa (60+ tipi, include text/html -> .html) */
            const char *ext = dl_ext_for_ctype(ctype);
            if (ext) {
                pthread_mutex_lock(&g_lock);
                char was[256]; snprintf(was, sizeof(was), "%s", base);
                size_t bl = strlen(s->dest);
                if (bin_ph) s->dest[bl - strlen(dot)] = 0;   /* togli .bin/.exfat */
                strncat(s->dest, ext, sizeof(s->dest) - strlen(s->dest) - 1);
                dl_relabel_locked(s, was);
                pthread_mutex_unlock(&g_lock);
            }
        }
    }

    if (par_resume && status != 206) {   /* parts noted, but no ranges now: the holes cannot be filled, start over */
        remove(par_side);
        offset = 0;
    } else if (!no_par && status == 206 && !chunked && s->total > 0 && g_dl_conns > 1 && g_dl_speed_cap_kbps <= 0 &&
               (par_resume || s->total - offset >= PP_DL_PAR_MIN)) {
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        const int r = dl_par_run(s, host, port, use_tls, path, offset, s->total);
        if (r != -3) return r;
        /* the server sent the whole file to a part: one connection after all, from the start */
        pp_dl_elog("PARTS refused by the server: one connection label=%s", s->label);
        s->have = 0;
        snprintf(url, sizeof(url), "%s", s->url);
        no_par = 1;
        offset = 0; redirects = 0;
        goto redirect;
    }
    DL_STEP("open-dest");
    FILE *out = fopen(s->dest, offset > 0 ? "ab" : "wb");
    if (!out && errno == EISDIR) {
        offset = 0;   /* resume calcolato su una directory: riparti da zero */
        /* v101.110: una DIRECTORY con lo stesso nome (resti di estrazioni o
         * mkdir errati) rendeva il file inscrivibile PER SEMPRE: ogni
         * download successivo falliva con "could not write file".
         * Prova nomi alternativi "nome (N).ext". */
        pthread_mutex_lock(&g_lock);
        char orig[600];
        snprintf(orig, sizeof(orig), "%s", s->dest);
        char *osl = strrchr(orig, '/');
        char *odot = strrchr(osl ? osl : orig, '.');
        for (int t = 1; t <= 9 && !out; t++) {
            char cand[640];
            if (odot) {
                size_t pre = (size_t)(odot - orig);
                snprintf(cand, sizeof(cand), "%.*s (%d)%s", (int)pre, orig, t, odot);
            } else {
                snprintf(cand, sizeof(cand), "%s (%d)", orig, t);
            }
            out = fopen(cand, "wb");
            if (out) {
                snprintf(s->dest, sizeof(s->dest), "%s", cand);
                pp_dl_elog("DEST renamed (EISDIR) -> %s", cand);
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
    if (!out) {
        int oe = errno;
        if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
        close(fd);
        /* v101.110: errno nel log — "could not write file" da solo non
         * diceva se era EISDIR, ENOSPC, EACCES o ENAMETOOLONG */
        snprintf(s->err, sizeof(s->err), "could not write file (errno=%d)", oe);
        return -1;
    }
    if (offset > 0) s->have = offset; else s->have = 0;

    char *buf = malloc(PP_DL_BUF);
    if (!buf) { fclose(out); if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); } close(fd); return -1; }

    int result = 0;
    long remaining = content_len;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    long win_bytes = 0;

    for (;;) {
        if (s->cancel_req) { result = 2; break; }
        if (s->pause_req)  { result = 1; break; }
        if (!g_sched_open) { /* v8.13: outside the download hours */
            s->sched_paused = 1;
            snprintf(s->err, sizeof(s->err), "waiting for download hours");
            result = 1; break;
        }

        size_t want = PP_DL_BUF;
        if (!chunked && remaining >= 0 && (long)want > remaining)
            want = (size_t)remaining;
        if (!chunked && remaining == 0) break; /* finito */

        ssize_t n;
        if (chunked) {
            char cl[64];
            if (read_line(&conn, cl, sizeof(cl)) < 0) { result = -1; snprintf(s->err, sizeof(s->err), "chunk lost"); break; }
            unsigned long csz = strtoul(cl, NULL, 16);
            if (csz == 0) { char t[256]; while (read_line(&conn, t, sizeof(t)) > 0) {} break; }
            size_t got = 0;
            while (got < csz) {
                struct pollfd p = { fd, POLLIN, 0 };
                if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) { result = -1; break; }
                ssize_t r = dl_recv(&conn, buf, csz - got > PP_DL_BUF ? PP_DL_BUF : csz - got);
                if (r <= 0) { result = -1; break; }
                fwrite(buf, 1, r, out);
                got += r; s->have += r; win_bytes += r;
                if ((win_bytes & 0x7FFFFF) < (unsigned long)r) { fflush(out); fsync(fileno(out)); }
            }
            char crlf[2]; struct pollfd p = { fd, POLLIN, 0 };
            if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) > 0) dl_recv(&conn, crlf, 2);
            if (result != 0) break;
            n = (ssize_t)csz;
        } else {
            struct pollfd p = { fd, POLLIN, 0 };
            if (poll(&p, 1, PP_DL_IO_TIMEOUT_MS) <= 0) { result = -1; snprintf(s->err, sizeof(s->err), "network timeout"); break; }
            n = dl_recv(&conn, buf, want);
            if (n <= 0) {
                if (remaining > 0) { result = -1; snprintf(s->err, sizeof(s->err), "connection closed"); }
                break; /* remaining<0: chiusura = fine */
            }
            fwrite(buf, 1, n, out);
            s->have += n; win_bytes += n;
            if ((win_bytes & 0x7FFFFF) < (unsigned long)n) { fflush(out); fsync(fileno(out)); }
            if (remaining > 0) remaining -= n;
        }

        /* v100.96: cap velocita' configurabile (0 = off) */
        if (g_dl_speed_cap_kbps > 0 && win_bytes > 0) {
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double cdt = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
            double allowed = (double)g_dl_speed_cap_kbps * 1024.0 * cdt;
            if ((double)win_bytes > allowed && cdt > 0.01) {
                double sus = ((double)win_bytes - allowed) / ((double)g_dl_speed_cap_kbps * 1024.0) * 1e6;
                if (sus > 0) usleep((useconds_t)(sus > 2000000.0 ? 2000000.0 : sus));
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double dt = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
        if (dt >= 1.0) {
            s->kbps = (float)(win_bytes / dt / 1024.0);
            const long long before = s->elapsed_ms;
            s->elapsed_ms += (long long)(dt * 1000.0);
            if (before / 60000 != s->elapsed_ms / 60000) queue_save();   /* a minute more: on disk, in case the console goes off */
            win_bytes = 0; t0 = t1;
        }
    }

    free(buf);
    fclose(out);
    if (conn.ssl) { pp_tls_end(conn.ssl); free(conn.ssl); }
    close(fd);
    /* v101.118: risposta 200 a corpo VUOTO (content-length 0, connessione
     * chiusa subito) — prima produceva un DONE con file da 0 byte. Ora e'
     * un errore e il file vuoto viene eliminato. */
    if (result == 0 && offset == 0 && s->have <= 0) {
        remove(s->dest);
        snprintf(s->err, sizeof(s->err), "empty response body");
        result = -1;
    }
    return result;
}

/* ----------------------------------------------------------------- worker */
/* log diagnostico download */
/* v101.98: logcat per-pagina — engine.log resta per compatibilita', ma la
 * copia canonica va in logs/downloads.log con timestamp e funzione. */
static void pp_dl_elog(const char *fmt, ...) {
    char msg[900];
    va_list ap; va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    extern void pp_log_write(const char*, const char*, const char*, ...);
    pp_log_write("downloads", "dl_engine", "%s", msg);
    FILE *f = fopen("/data/ps_play/logs/engine.log", "a");
    if (!f) return;
    fputs(msg, f);
    fputc('\n', f);
    fclose(f);
}

/* v101.102: un errore e' transitorio (merita retry) salvo HTTP 4xx definitivi */
static int dl_err_is_transient(const char *err) {
    if (err && !strncmp(err, "HTTP ", 5)) {
        int code = atoi(err + 5);
        return code >= 500 || code == 408 || code == 429;
    }
    /* v101.118: pagina HTML gia' salvata per diagnostica — i retry
     * riscaricherebbero la stessa pagina 3 volte per nulla */
    if (err && strstr(err, "HTML page saved")) return 0;
    if (err && strstr(err, "empty response")) return 0;
    if (err && strstr(err, "verification needed")) return 0; /* v7.21: inutile riprovare */
    return 1; /* connection/TLS/send/recv/timeout/sconosciuto */
}

#include "pp_prio.h"
static void *worker_main(void *arg) {
    (void)arg;
    pp_thread_background(); /* v8.05: il download non rallenta l'interfaccia */
    while (g_thread_run) {
        pp_dl_slot *job = NULL;
        dl_sched_tick(); /* v8.13 */
        pthread_mutex_lock(&g_lock);
        if (g_sched_open) /* v8.13: the hours opened again: resume what they paused */
            for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
                if (g_slots[i].used && g_slots[i].sched_paused && g_slots[i].state == PP_DL_PAUSED)
                { g_slots[i].sched_paused = 0; g_slots[i].state = PP_DL_QUEUED; g_slots[i].err[0] = 0; }
        if (!g_sched_open) { pthread_mutex_unlock(&g_lock); usleep(500 * 1000); continue; }
        { int act = 0;
          for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
              if (g_slots[i].used && g_slots[i].state == PP_DL_ACTIVE) act++;
          const long long now = dl_now_ms();
          static long long net_checked; static int net_was = 1;
          if (now - net_checked >= 2000) {   /* the network back: the ones waiting for it go now */
              net_checked = now;
              const int up = dl_net_up();
              if (up && !net_was)
                  for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
                      if (g_slots[i].used && g_slots[i].net_wait) { g_slots[i].retry_at_ms = 0; g_slots[i].net_wait = 0; }
              net_was = up;
          }
          if (act < g_dl_max_active)
              for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
                  if (g_slots[i].used && g_slots[i].state == PP_DL_QUEUED && g_slots[i].retry_at_ms <= now) {
                      job = &g_slots[i];
                      job->state = PP_DL_ACTIVE;
                      job->err[0] = 0;        /* "Waiting for the network" is over */
                      job->net_wait = 0;
                      break;
                  }
              }
        }
        pthread_mutex_unlock(&g_lock);

        if (!job) { usleep(200 * 1000); continue; }

        queue_save();
        const long have0 = job->have;
        int rc = download_slot(job);

        /* v101.102: retry con backoff esponenziale (2s/4s/8s) sui fallimenti
           transitori. pause/cancel dell'utente interrompono subito l'attesa.
           download_slot riprende dal parziale (Range), niente doppi byte. */
        int attempt = 0;
        /* v1.005: filehosts like vikingfile drop the connection mid-transfer ("connection closed/failed"); the retry
         * resumes from the partial via Range, so more attempts just continue the same file. Raised 3 -> 6 with the
         * backoff capped at 30s (2,4,8,16,30,30) so a flaky host recovers instead of failing the whole download. */
        while (rc == -1 && attempt < 6 && dl_err_is_transient(job->err) && dl_net_up()
               && !job->pause_req && !job->cancel_req && g_thread_run) {
            attempt++;
            job->kbps = 0;   /* nothing is coming while it reconnects */
            int wait_s = 1 << attempt; if (wait_s > 30) wait_s = 30;
            PLOGW(PP_LOG_DOWNLOADS, "retry %d/6 tra %ds label=%s err=%s",
                  attempt, wait_s, job->label, job->err);
            pp_dl_elog("RETRY %d/6 in %ds label=%s err=%s",
                       attempt, wait_s, job->label, job->err);
            for (int t = 0; t < wait_s * 10 && g_thread_run
                 && !job->pause_req && !job->cancel_req; t++)
                usleep(100 * 1000);
            if (!g_thread_run || job->pause_req || job->cancel_req) break;
            rc = download_slot(job);
        }
        if (attempt > 0)
            PLOGI(PP_LOG_DOWNLOADS, "retry=%d esito=%s label=%s",
                  attempt, rc == 0 ? "OK" : "FALLITO", job->label);

        pthread_mutex_lock(&g_lock);
        if (rc == -1 && dl_err_is_transient(job->err) && !job->pause_req && !job->cancel_req && g_thread_run) {
            /* Torrent & DL: the network went (or the server does not answer): it is not over. Without a network
             * the download waits for it and goes on as soon as it is back (checked every 2 s); with a network but
             * a server that does not answer it tries again every minute, for up to an hour, then it is an error.
             * It goes on from where it was (Range). */
            const long long now = dl_now_ms();
            const int up = dl_net_up();
            if (!job->fail_since_ms || job->have > have0) job->fail_since_ms = now;   /* it moved on: the hour starts again */
            if (!up || now - job->fail_since_ms < 3600LL * 1000) {
                char why[96]; snprintf(why, sizeof why, "%s", job->err);
                job->state = PP_DL_QUEUED;
                job->net_wait = !up;
                job->retry_at_ms = now + (up ? 60000 : 30000);
                job->kbps = 0;
                snprintf(job->err, sizeof(job->err), "%s", up ? "The server is not answering: trying again in a minute" : "Waiting for the network");
                pp_dl_elog("WAIT label=%s net=%d why=%s", job->label, up, why);
                pthread_mutex_unlock(&g_lock);
                queue_save();
                continue;
            }
        }
        if (rc == 0) {
            job->fail_since_ms = 0; job->retry_at_ms = 0; job->net_wait = 0; job->err[0] = 0;
            job->state = PP_DL_DONE;
            job->have = job->total > 0 ? job->total : job->have;
            ev_push("DONE", job->label, NULL);
            { extern void play_done_sound(void); play_done_sound(); } /* v101.114 */
            pp_dl_elog("DONE label=%s bytes=%lld dest=%s", job->label,
                       (long long)job->have, job->dest);
            { /* v101.110: la dichiarazione a 1 argomento non corrispondeva alla
               * definizione a 2 (src, dest_dir) e il path era "<file>/<label>"
               * (inesistente): autoextract non ha mai funzionato (rc=5). */
              extern int pp_autoextract_process(const char *src, const char *dest_dir);
              extern int pp_settings_unzip_mode(void); extern int pp_settings_chd_mode(void);
              extern void pp_autoextract_set_keep(int);
              const char *axdot = strrchr(job->dest, '.');
              int ax_is_chd = axdot && !strcasecmp(axdot, ".chd");
              /* v100.96c: rispetta le modalita' impostazioni: CHD auto/manuale/off, unzip off, keep */
              int ax_go = ax_is_chd ? (pp_settings_chd_mode() == 0) : (pp_settings_unzip_mode() != 2);
              if (ax_go && !ax_is_chd) pp_autoextract_set_keep(pp_settings_unzip_mode() == 1);
              int axrc = ax_go ? pp_autoextract_process(job->dest, NULL) : -9; /* -9 = saltato */
              pp_dl_elog("AUTOEXTRACT rc=%d %s", axrc, job->dest); }
        } else if (rc == 1) {
            job->state = PP_DL_PAUSED;
            job->pause_req = 0;
        } else if (rc == 2) {
            job->state = PP_DL_CANCELED;
            job->cancel_req = 0;
            unlink(job->dest);
        } else {
            job->state = PP_DL_ERROR;
            /* v101.118: fallimento senza un byte scaricato -> elimina il
             * file da 0 byte (resti di fopen prima dell'errore). Se invece
             * c'e' un parziale o la pagina .html di diagnostica, si tiene. */
            if (job->have <= 0) unlink(job->dest);
            ev_push("FAIL", job->label, job->err);
            pp_dl_elog("FAIL label=%s err=%s url=%s", job->label,
                       job->err[0] ? job->err : "?", job->url);
            PLOGE(PP_LOG_DOWNLOADS, "FAIL label=%s err=%s",
                  job->label, job->err[0] ? job->err : "?");
        }
        pthread_mutex_unlock(&g_lock);
        queue_save();
    }
    return NULL;
}



/* ------------------------------------------------------------------- api */
void pp_dl_engine_init(void) {
    {   /* v7.21: g_lock ricorsivo (ev_push lo riprende mentre il worker lo tiene) */
        static int lock_ready;
        if (!lock_ready) {
            pthread_mutexattr_t ma;
            pthread_mutexattr_init(&ma);
            pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
            pthread_mutex_init(&g_lock, &ma);
            pthread_mutexattr_destroy(&ma);
            lock_ready = 1;
        }
    }
    static int inited = 0;
    if (inited) return;
    inited = 1;
    mkdir("/data/ps_play", 0777);
    mkdir(pp_dl_default_dir(), 0777);
    mkdir("/data/ps_play/logs", 0777);
    memset(g_slots, 0, sizeof(g_slots));
    queue_load();
    g_thread_run = 1;
    /* Stack esplicito: il worker fa handshake TLS (mbedtls usa molto
     * stack) e I/O su file; il default del sistema e' troppo piccolo. */
    pthread_attr_t wattr;
    pthread_attr_init(&wattr);
    pthread_attr_setstacksize(&wattr, 2 * 1024 * 1024);
    int started = 0;
    for (int w = 0; w < PP_DL_WORKERS; w++) {
        if (pthread_create(&g_thread[w], &wattr, worker_main, NULL) == 0)
            started++;
    }
    if (!started) g_thread_run = 0;
    pthread_attr_destroy(&wattr);
}

void pp_dl_engine_shutdown(void) {
    g_thread_run = 0;
    for (int w = 0; w < PP_DL_WORKERS; w++)
        pthread_join(g_thread[w], NULL);
    queue_save();
}

static void url_filename(const char *url, char *out, size_t osz) {
    const char *p = url + strlen(url);
    while (p > url && p[-1] != '/') p--;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", p);
    char *q = strchr(tmp, '?'); if (q) *q = 0;
    q = strchr(tmp, '#'); if (q) *q = 0;
    /* percent-decode minimo */
    char dec[256]; size_t di = 0;
    for (size_t i = 0; tmp[i] && di + 1 < sizeof(dec); i++) {
        if (tmp[i] == '%' && tmp[i+1] && tmp[i+2]) {
            int v; sscanf(tmp + i + 1, "%2x", &v);
            dec[di++] = (char)v; i += 2;
        } else dec[di++] = tmp[i];
    }
    dec[di] = 0;
    if (di == 0) snprintf(dec, sizeof(dec), "download.bin");
    { char *br = strstr(dec, " ["); if (br) *br = 0; }
    /* niente separatori */
    for (size_t i = 0; dec[i]; i++) if (dec[i] == '/' || dec[i] == '\\') dec[i] = '_';
    snprintf(out, osz, "%s", dec);
}

/* accept-any: the list has PP_DL_MAX_ITEMS places and the finished entries keep theirs until someone clears them, so
 * after a dozen downloads every new one was refused. With no place left, the oldest finished entry leaves the list
 * (its file stays where it is). Call with g_lock held. */
static void dl_make_room_locked(void) {
    if (!g_dl_accept_any) return;
    int oldest = -1;
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        if (!g_slots[i].used) return;   /* there is room */
        if (g_slots[i].state != PP_DL_DONE && g_slots[i].state != PP_DL_CANCELED) continue;
        if (oldest < 0 || g_slots[i].id < g_slots[oldest].id) oldest = i;
    }
    if (oldest >= 0) g_slots[oldest].used = 0;
}

/* A file that reached the console another way (sent from the web panel): listed as finished, like a download, so the
 * app and the panel show it. dest is the file, already complete. Ritorna id >= 0, -1 se la lista e' piena. */
int pp_dl_add_finished(const char *dest, const char *label, const char *source) {
    if (!dest || !*dest) return -1;
    struct stat st;
    const long size = stat(dest, &st) == 0 ? (long)st.st_size : 0;
    int id = -1;
    pthread_mutex_lock(&g_lock);
    dl_make_room_locked();
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        if (g_slots[i].used) continue;
        pp_dl_slot *s = &g_slots[i];
        memset(s, 0, sizeof(*s));
        s->used = 1; s->id = g_next_id++;
        s->state = PP_DL_DONE;
        snprintf(s->dest, sizeof(s->dest), "%s", dest);
        const char *base = strrchr(dest, '/');
        snprintf(s->label, sizeof(s->label), "%s", (label && *label) ? label : (base ? base + 1 : dest));
        snprintf(s->source, sizeof(s->source), "%s", (source && *source) ? source : "");
        s->total = size; s->have = size;
        id = s->id;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    pp_dl_elog("ADD finished id=%d label=%s src=%s dest=%s", id, (label && *label) ? label : "-",
               (source && *source) ? source : "-", dest);
    return id;
}

int pp_dl_add_ex(const char *url, const char *dest_dir, const char *fname,
                 const char *label, const char *source, int resolve_page) {
    if (!url || !*url) return -1;
    if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) return -1;
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    pp_mkdir_p(dest_dir && *dest_dir ? dest_dir : pp_dl_default_dir()); /* v101.103: ricorsivo */

    pthread_mutex_lock(&g_lock);
    /* v101.110: doppio tap/race dalla WebUI accodava lo STESSO url 2-3 volte
     * sullo STESSO file di destinazione (scritture concorrenti). */
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        if (g_slots[i].used && !strcmp(g_slots[i].url, url) &&
            (g_slots[i].state == PP_DL_QUEUED || g_slots[i].state == PP_DL_ACTIVE ||
             g_slots[i].state == PP_DL_PAUSED)) {
            /* b63: a host link restored at restart sits PAUSED ("paused at restart"); a new start of the same link from the
             * Shop was folded into it and nothing ran - the app waited on "Resolving the host link" for ever and the system
             * browser never opened. Asking again = start it: a paused entry resumes (its partial file is kept). */
            const int was_paused = g_slots[i].state == PP_DL_PAUSED;
            if (was_paused) { g_slots[i].state = PP_DL_QUEUED; g_slots[i].sched_paused = 0; g_slots[i].err[0] = 0; }
            const int did = g_slots[i].id;
            pthread_mutex_unlock(&g_lock);
            pp_dl_elog("ADD dedup: url gia' in coda id=%d%s", did, was_paused ? " (era in pausa: ripreso)" : "");
            return did;
        }
    }
    int id = -1;
    dl_make_room_locked();
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        if (g_slots[i].used) continue;
        pp_dl_slot *s = &g_slots[i];
        memset(s, 0, sizeof(*s));
        s->used = 1; s->id = g_next_id++;
        s->state = PP_DL_QUEUED;
        snprintf(s->url, sizeof(s->url), "%s", url);
        char fn[256];
        if (fname && *fname) {
            snprintf(fn, sizeof(fn), "%s", fname);
            for (size_t k = 0; fn[k]; k++) if (fn[k] == '/' || fn[k] == '\\') fn[k] = '_';
        } else {
            url_filename(url, fn, sizeof(fn));
        }
        /* v101.108: caratteri illegali su exFAT/FAT32 (USB) -> fopen falliva
         * con "could not write file". Sostituisci con '_'. */
        for (size_t k = 0; fn[k]; k++) {
            char c = fn[k];
            if (c == '<' || c == '>' || c == ':' || c == '"' || c == '|' ||
                c == '?' || c == '*' || (unsigned char)c < 32) fn[k] = '_';
        }
        /* v100.64: assicura estensione (url tipo tunnel non ce l'hanno) */
        if (!strrchr(fn, '.')) {
            const char *q = strchr(url, '?');
            const char *end = q ? q : url + strlen(url);
            const char *udot = NULL;
            /* only a dot in the LAST segment of the path is an extension. The scan used to cover the whole URL, so a
             * short link (https://bit.ly/abc) got ".ly/abc" appended: a name with a slash in it, that no fopen()
             * could create ("could not write file"). */
            const char *sch = strstr(url, "://");
            const char *pstart = sch ? strchr(sch + 3, '/') : NULL;
            for (const char *p = pstart; p && p < end; p++) { if (*p == '/') udot = NULL; else if (*p == '.') udot = p; }
            if (udot && (end - udot) >= 2 && (end - udot) < 8)
                strncat(fn, udot, sizeof(fn) - strlen(fn) - 1);
            else
                strncat(fn, (dest_dir && strstr(dest_dir, "usb")) ? ".exfat" : ".bin",
                        sizeof(fn) - strlen(fn) - 1);
        }
        snprintf(s->dest, sizeof(s->dest), "%s/%s",
                 (dest_dir && *dest_dir) ? dest_dir : pp_dl_default_dir(), fn);
        snprintf(s->label, sizeof(s->label), "%s",
                 (label && *label) ? label : fn);
        snprintf(s->source, sizeof(s->source), "%s",
                 (source && *source) ? source : "");
        s->resolve_page = resolve_page;
        s->total = -1;
        id = s->id;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    if (id >= 0) queue_save();
    pp_dl_elog("ADD id=%d label=%s src=%s url=%s", id,
               (label && *label) ? label : "-",
               (source && *source) ? source : "-", url);
    return id;
}

int pp_dl_add_named(const char *url, const char *dest_dir, const char *fname, const char *label) {
    return pp_dl_add_ex(url, dest_dir, fname, label, "", 0);
}

int pp_dl_add(const char *url, const char *dest_dir, const char *label) {
    return pp_dl_add_ex(url, dest_dir, NULL, label, "", 0);
}

static pp_dl_slot *find_slot(int id) {
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
        if (g_slots[i].used && g_slots[i].id == id) return &g_slots[i];
    return NULL;
}

/* v7.78: fornitore remoto (servizio di download in background) */
static int  (*g_remote_list)(pp_dl_info *out, int max) = 0;
static void (*g_remote_cmd)(const char *verb, int id) = 0;
static int  (*g_remote_active)(void) = 0;
void pp_dl_set_remote(int (*list)(pp_dl_info *out, int max), void (*cmd)(const char *verb, int id),
                      int (*active)(void)) {
    g_remote_list = list; g_remote_cmd = cmd; g_remote_active = active;
}
static int remote_route(const char *verb, int id) {
    if (id < PP_DL_REMOTE_BASE) return 0;
    if (g_remote_cmd) g_remote_cmd(verb, id - PP_DL_REMOTE_BASE);
    return 1;
}

void pp_dl_pause(int id) {
    if (remote_route("PAUSE", id)) return; /* v7.78 */
    pthread_mutex_lock(&g_lock);
    pp_dl_slot *s = find_slot(id);
    if (s) {
        if (s->state == PP_DL_ACTIVE) s->pause_req = 1;
        else if (s->state == PP_DL_QUEUED) { s->state = PP_DL_PAUSED; s->err[0] = 0; s->net_wait = 0; s->retry_at_ms = 0; }
    }
    pthread_mutex_unlock(&g_lock);
    queue_save();
}

void pp_dl_resume(int id) {
    if (remote_route("RESUME", id)) return; /* v7.78 */
    pthread_mutex_lock(&g_lock);
    pp_dl_slot *s = find_slot(id);
    if (s && (s->state == PP_DL_PAUSED || s->state == PP_DL_ERROR || s->state == PP_DL_QUEUED)) {
        /* a waiting one (network, server) resumed by hand: now, not at its next try */
        s->state = PP_DL_QUEUED;
        s->err[0] = 0;
        s->retry_at_ms = 0; s->net_wait = 0; s->fail_since_ms = 0;
    }
    pthread_mutex_unlock(&g_lock);
    queue_save();
}

void pp_dl_cancel(int id) {
    if (remote_route("CANCEL", id)) return; /* v7.78 */
    pthread_mutex_lock(&g_lock);
    pp_dl_slot *s = find_slot(id);
    if (s) {
        if (s->state == PP_DL_ACTIVE) s->cancel_req = 1;
        else { s->state = PP_DL_CANCELED; unlink(s->dest); }
    }
    pthread_mutex_unlock(&g_lock);
    queue_save();
}

void pp_dl_remove(int id) {
    if (remote_route("REMOVE", id)) return; /* v7.78 */
    pthread_mutex_lock(&g_lock);
    pp_dl_slot *s = find_slot(id);
    if (s && s->state != PP_DL_ACTIVE && s->state != PP_DL_QUEUED) {
        s->used = 0;
    }
    pthread_mutex_unlock(&g_lock);
    queue_save();
}

void pp_dl_clear_finished(void) {
    if (g_remote_cmd) g_remote_cmd("CLEAR", 0); /* v7.78 */
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++) {
        pp_dl_slot *s = &g_slots[i];
        if (s->used && (s->state == PP_DL_DONE || s->state == PP_DL_CANCELED ||
                        s->state == PP_DL_ERROR))
            s->used = 0;
    }
    pthread_mutex_unlock(&g_lock);
    queue_save();
}

int pp_dl_list(pp_dl_info *out, int max) {
    pthread_mutex_lock(&g_lock);
    int n = 0;
    for (int i = 0; i < PP_DL_MAX_ITEMS && n < max; i++) {
        pp_dl_slot *s = &g_slots[i];
        if (!s->used) continue;
        pp_dl_info *o = &out[n++];
        o->id = s->id; o->state = s->state;
        snprintf(o->url, sizeof(o->url), "%s", s->url);
        snprintf(o->dest, sizeof(o->dest), "%s", s->dest);
        snprintf(o->label, sizeof(o->label), "%s", s->label);
        o->total = s->total; o->have = s->have; o->kbps = s->kbps; o->elapsed_s = s->elapsed_ms / 1000;
        snprintf(o->err, sizeof(o->err), "%s", s->err);
        snprintf(o->source, sizeof(o->source), "%s", s->source);
    }
    pthread_mutex_unlock(&g_lock);
    if (g_remote_list && n < max) /* v7.78: poi quelli del servizio in background */
        n += g_remote_list(out + n, max - n);
    return n;
}

int pp_dl_active_count(void) {
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
        if (g_slots[i].used &&
            (g_slots[i].state == PP_DL_QUEUED || g_slots[i].state == PP_DL_ACTIVE)) n++;
    pthread_mutex_unlock(&g_lock);
    return n + (g_remote_active ? g_remote_active() : 0); /* v7.78 */
}

int pp_dl_busy(void) {
    int b = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < PP_DL_MAX_ITEMS; i++)
        if (g_slots[i].used && g_slots[i].state == PP_DL_ACTIVE) b = 1;
    pthread_mutex_unlock(&g_lock);
    return b;
}
