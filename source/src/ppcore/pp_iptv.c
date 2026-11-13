/*
 * pp_iptv.c — M3U/M3U8 playlist parser and USB scanner.
 */
#include "pp_iptv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>


static void trim(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' ||
                     s[n-1] == '\r' || s[n-1] == '\n')) s[--n] = 0;
}

static int has_playlist_ext(const char *name) {
    size_t n = strlen(name);
    if (n >= 4 && strcasecmp(name + n - 4, ".m3u") == 0) return 1;
    if (n >= 5 && strcasecmp(name + n - 5, ".m3u8") == 0) return 1;
    return 0;
}

/* Extract value of key="value" from an #EXTINF line. */
static const char *pp_strcasestr(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return hay;
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, nl) == 0) return p;
    }
    return NULL;
}

static void extinf_attr(const char *line, const char *key,
                        char *out, size_t out_sz) {
    out[0] = 0;
    char pat[64];
    snprintf(pat, sizeof(pat), "%s=\"", key);
    const char *p = pp_strcasestr(line, pat);
    if (!p) return;
    p += strlen(pat);
    const char *e = strchr(p, '"');
    if (!e) return;
    size_t n = (size_t)(e - p);
    if (n >= out_sz) n = out_sz - 1;
    memcpy(out, p, n);
    out[n] = 0;
}

int pp_iptv_parse_file(const char *path, const char *source_label,
                       pp_iptv_channel *channels, int max_channels,
                       int already_loaded) {
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    int count = already_loaded;
    char line[2048];
    char pending_name[PP_IPTV_MAX_NAME] = {0};
    char pending_group[PP_IPTV_MAX_GROUP] = {0};
    char pending_tvg[96] = {0};
    char pending_logo[512] = {0};

    while (fgets(line, sizeof(line), fp) && count < max_channels) {
        trim(line);
        if (!line[0]) continue;

        if (strncmp(line, "#EXTINF:", 8) == 0) {
            /* channel name after last comma */
            const char *comma = strrchr(line, ',');
            if (comma && comma[1]) {
                snprintf(pending_name, sizeof(pending_name), "%s", comma + 1);
                trim(pending_name);
            }
            /* usato dalla guida programmi per abbinare i canali */
            extinf_attr(line, "tvg-id", pending_tvg, sizeof(pending_tvg));
            /* miniatura mostrata nella griglia */
            extinf_attr(line, "tvg-logo", pending_logo, sizeof(pending_logo));
            extinf_attr(line, "group-title", pending_group,
                        sizeof(pending_group));
            if (!pending_group[0]) {
                char tvg[PP_IPTV_MAX_GROUP];
                extinf_attr(line, "tvg-group", tvg, sizeof(tvg));
                snprintf(pending_group, sizeof(pending_group), "%s", tvg);
            }
            continue;
        }
        if (line[0] == '#') continue;

        /* URL line */
        if (strncmp(line, "http://", 7) == 0 ||
            strncmp(line, "https://", 8) == 0 ||
            strncmp(line, "rtmp://", 7) == 0 ||
            strncmp(line, "rtmps://", 8) == 0 ||
            strncmp(line, "rtmpt://", 8) == 0 ||
            strncmp(line, "rtsp://", 7) == 0 ||
            strncmp(line, "rtp://", 6) == 0 ||
            strncmp(line, "mmsh://", 7) == 0 ||
            strncmp(line, "mmst://", 7) == 0 ||
            strncmp(line, "ftp://", 6) == 0 ||
            strncmp(line, "udp://", 6) == 0) {
            pp_iptv_channel *c = &channels[count];
            memset(c, 0, sizeof(*c));
            if (pending_name[0])
                snprintf(c->name, sizeof(c->name), "%s", pending_name);
            else {
                /* derive a name from the URL tail */
                const char *tail = strrchr(line, '/');
                snprintf(c->name, sizeof(c->name), "%s",
                         (tail && tail[1]) ? tail + 1 : line);
            }
            snprintf(c->url, sizeof(c->url), "%s", line);
            snprintf(c->group, sizeof(c->group), "%s",
                     pending_group[0] ? pending_group : "IPTV");
            snprintf(c->source, sizeof(c->source), "%s", source_label);
            snprintf(c->tvg_id, sizeof(c->tvg_id), "%s", pending_tvg);
            snprintf(c->logo, sizeof(c->logo), "%s", pending_logo);
            count++;
            pending_name[0] = 0;
            pending_group[0] = 0;
            pending_tvg[0] = 0;
            pending_logo[0] = 0;
        }
    }

    fclose(fp);
    return count - already_loaded;
}

/* Recursive scan: every subfolder of the given roots is searched. */
static void scan_dir(const char *dir, int depth, pp_iptv_channel *channels,
                     int max_channels, int *count) {
    if (depth > 4) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *count < max_channels) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_dir(path, depth + 1, channels, max_channels, count);
        } else if (has_playlist_ext(e->d_name)) {
            char label[64];
            snprintf(label, sizeof(label), "%s", e->d_name);
            *count += pp_iptv_parse_file(path, label, channels,
                                         max_channels, *count);
        }
    }
    closedir(d);
}

/* v101.98: l'URL remoto salvato in config/iptv_m3u.txt non veniva mai
 * caricato (lo scanner accetta solo file .m3u/.m3u8). Qui lo scarichiamo
 * una tantum in /data/ps_play/iptv/remote.m3u cosi' lo scanner lo trova.
 * Refresh: se il file locale manca oppure e' piu' vecchio di 12 ore. */
static int fetch_remote_playlist(void)
{
    const char *urlpath = "/data/ps_play/config/iptv_m3u.txt";
    const char *dest    = "/data/ps_play/iptv/remote.m3u";
    struct stat st;
    if (stat(dest, &st) == 0 &&
        difftime(time(NULL), st.st_mtime) < 12.0 * 3600.0)
        return 0; /* cache fresca */
    FILE *f = fopen(urlpath, "r");
    if (!f) return 0; /* nessun URL configurato */
    char url[1024] = {0};
    if (!fgets(url, sizeof url, f)) { fclose(f); return -1; }
    fclose(f);
    trim(url);
    if (strncasecmp(url, "http", 4) != 0) return -1;
    mkdir("/data/ps_play/iptv", 0777);
    extern int pp_http_download_file(const char*, const char*, char*, size_t);
    if (pp_http_download_file(url, dest, NULL, 0) != 0) {
        /* tieni la vecchia copia se esiste: fallimento non fatale */
        return -1;
    }
    return 1;
}

int pp_iptv_load(pp_iptv_channel *channels, int max_channels) {
    int count = 0;

    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("iptv", __func__, "scansione playlist avviata"); }
    int remote_rc = fetch_remote_playlist();
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("iptv", __func__, "remote playlist: %s",
                   remote_rc > 0 ? "scaricata" : remote_rc == 0 ? "cache/assente" : "ERRORE download"); }

    /* /data/ps_play plus USB sticks, all subfolders included. */
    static const char *scan_dirs[] = {
        "/data/ps_play",
        "/mnt/usb0",
        "/mnt/usb1",
        "/mnt/usb2",
        "/mnt/usb3",
    };
    for (size_t i = 0; i < sizeof(scan_dirs) / sizeof(scan_dirs[0]); i++) {
        scan_dir(scan_dirs[i], 0, channels, max_channels, &count);
    }

    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("iptv", __func__, "caricati %d canali", count); }
    return count;
}

/* Save un URL M3U remoto in /data/ps_play/config/iptv_m3u.txt.
 * pp_iptv_load() scansiona anche quella cartella e la troverà
 * al prossimo reload. */
void pp_iptv_set_remote_url(const char *url)
{
    const char *dir = "/data/ps_play/config";
    const char *path = "/data/ps_play/config/iptv_m3u.txt";
    int fd;

    if (!url || !url[0])
        return;
    mkdir(dir, 0777);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        write(fd, url, strlen(url));
        write(fd, "\n", 1);
        close(fd);
    }
}
