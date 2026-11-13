/*
 * v8.51: list a remote FTP folder with libcurl (already linked in the app). The answer of LIST is
 * parsed in the two usual formats - Unix ("drwxr-xr-x 1 u g 4096 Jan 1 12:00 name") and MS-DOS
 * ("01-01-24  12:00PM  <DIR>  name") - into the same JSON as pp_smb_list:
 * {"ok":true,"items":[{"n":name,"d":0|1,"s":size}]}. Playback does not use this module: FFmpeg
 * reads ftp:// directly (with seeking).
 */
#include "pp_ftp.h"
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *p; size_t n, cap; } buf_t;
static size_t on_data(char *d, size_t sz, size_t nm, void *u)
{
    buf_t *b = (buf_t *)u;
    const size_t add = sz * nm;
    if (b->n + add + 1 > b->cap) return 0; /* too long: stop */
    memcpy(b->p + b->n, d, add);
    b->n += add;
    b->p[b->n] = 0;
    return add;
}
static size_t jesc(char *out, size_t cap, const char *s)
{
    size_t o = 0;
    for (; s && *s && o + 7 < cap; ++s)
    {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = (char)ch; }
        else if (ch < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", ch);
        else out[o++] = (char)ch;
    }
    out[o] = 0;
    return o;
}
/* one LIST line -> name, is_dir, size. Returns 0 if not understood. */
int pp_ftp_parse_line(const char *ln, char *name, size_t ncap, int *is_dir, unsigned long long *size)
{
    *is_dir = 0; *size = 0; name[0] = 0;
    if (!ln || !*ln) return 0;
    if (strchr("dl-", ln[0]) && strlen(ln) > 10 && (ln[1] == 'r' || ln[1] == '-'))
    {
        /* Unix: perms links owner group size month day time/year name */
        const char *p = ln;
        char f[8][64];
        int k;
        for (k = 0; k < 8; ++k)
        {
            while (*p == ' ') ++p;
            int i = 0;
            while (*p && *p != ' ' && i < 63) f[k][i++] = *p++;
            f[k][i] = 0;
            if (!*p) return 0;
        }
        while (*p == ' ') ++p;
        if (!*p) return 0;
        snprintf(name, ncap, "%s", p);
        if (ln[0] == 'l') { char *arrow = strstr(name, " -> "); if (arrow) *arrow = 0; }
        *is_dir = ln[0] == 'd';
        *size = strtoull(f[4], NULL, 10);
        return 1;
    }
    if (isdigit((unsigned char)ln[0]))
    {
        /* MS-DOS: date time <DIR>|size name */
        const char *p = ln;
        int k;
        for (k = 0; k < 2; ++k) { while (*p && *p != ' ') ++p; while (*p == ' ') ++p; }
        if (!*p) return 0;
        if (!strncmp(p, "<DIR>", 5)) { *is_dir = 1; p += 5; }
        else { *size = strtoull(p, NULL, 10); while (*p && *p != ' ') ++p; }
        while (*p == ' ') ++p;
        if (!*p) return 0;
        snprintf(name, ncap, "%s", p);
        return 1;
    }
    return 0;
}
/* encode spaces and reserved characters in the PATH part only (credentials are already encoded):
 * libcurl refuses URLs with spaces, and folder names often have them ("Serie TV"). */
void pp_ftp_url_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    const char *host = strstr(in, "://");
    const char *path = host ? strchr(host + 3, '/') : NULL;
    for (const char *p = in; *p && o + 4 < cap; ++p)
    {
        const unsigned char ch = (unsigned char)*p;
        if (path && p >= path && (ch == ' ' || ch == '#' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch >= 0x80))
            o += (size_t)snprintf(out + o, cap - o, "%%%02X", ch);
        else
            out[o++] = (char)ch;
    }
    out[o] = 0;
}
int pp_ftp_list(const char *url, char *json, size_t cap)
{
    char raw[1200], u[3600];
    snprintf(raw, sizeof(raw), "%s%s", url, (url[0] && url[strlen(url) - 1] == '/') ? "" : "/"); /* folder */
    pp_ftp_url_escape(raw, u, sizeof(u));
    buf_t b = {(char *)malloc(512 * 1024), 0, 512 * 1024};
    if (!b.p) { snprintf(json, cap, "{\"ok\":false,\"err\":\"no memory\"}"); return -1; }
    b.p[0] = 0;
    CURL *c = curl_easy_init();
    if (!c) { free(b.p); snprintf(json, cap, "{\"ok\":false,\"err\":\"curl\"}"); return -1; }
    curl_easy_setopt(c, CURLOPT_URL, u);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK)
    {
        char e[300]; jesc(e, sizeof(e), curl_easy_strerror(rc));
        snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e);
        free(b.p);
        return -1;
    }
    size_t o = (size_t)snprintf(json, cap, "{\"ok\":true,\"items\":[");
    int first = 1, n = 0;
    char *save = NULL;
    for (char *ln = strtok_r(b.p, "\r\n", &save); ln && o + 700 < cap; ln = strtok_r(NULL, "\r\n", &save))
    {
        char nm[520], esc[1100];
        int dir; unsigned long long sz;
        if (!pp_ftp_parse_line(ln, nm, sizeof(nm), &dir, &sz)) continue;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        jesc(esc, sizeof(esc), nm);
        o += (size_t)snprintf(json + o, cap - o, "%s{\"n\":\"%s\",\"d\":%d,\"s\":%llu}", first ? "" : ",", esc, dir, sz);
        first = 0;
        ++n;
    }
    snprintf(json + o, cap - o, "]}");
    free(b.p);
    return n;
}

/* v8.71: upload a local file over FTP (url = escaped ftp:// URL of the target file) */
struct put_ctx { FILE *in; volatile long long *done; long long sent; };
static size_t on_read(char *buf, size_t sz, size_t nm, void *ud)
{
    struct put_ctx *p = (struct put_ctx *)ud;
    size_t r = fread(buf, 1, sz * nm, p->in);
    p->sent += (long long)r;
    if (p->done) *p->done = p->sent;
    return r;
}
int pp_ftp_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    fseek(in, 0, SEEK_END);
    const long long size = ftell(in);
    fseek(in, 0, SEEK_SET);
    CURL *c = curl_easy_init();
    if (!c) { fclose(in); return -2; }
    struct put_ctx p = {in, done, 0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(c, CURLOPT_READFUNCTION, on_read);
    curl_easy_setopt(c, CURLOPT_READDATA, &p);
    curl_easy_setopt(c, CURLOPT_INFILESIZE_LARGE, (curl_off_t)size);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);   /* give up only if nothing moves for 30 s */
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    fclose(in);
    return rc == CURLE_OK ? 0 : -10 - (int)rc;
}

/* v8.75: download one file over FTP to a local path (the downloader has no FTP) */
struct get_ctx { FILE *out; volatile long long *done; long long got; };
static size_t on_write_file(char *buf, size_t sz, size_t nm, void *ud)
{
    struct get_ctx *g = (struct get_ctx *)ud;
    const size_t w = fwrite(buf, 1, sz * nm, g->out);
    g->got += (long long)w;
    if (g->done) *g->done = g->got;
    return w;
}
int pp_ftp_get(const char *url, const char *local, volatile long long *done)
{
    FILE *out = fopen(local, "wb");
    if (!out) return -1;
    CURL *c = curl_easy_init();
    if (!c) { fclose(out); return -2; }
    struct get_ctx g = {out, done, 0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_write_file);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &g);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    fclose(out);
    if (rc != CURLE_OK) { remove(local); return -10 - (int)rc; }
    return 0;
}
