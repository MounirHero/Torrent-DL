/*
 * v8.53: seedbox / server folders over SFTP (libssh2, prebuilt for the PS5 in PacBrew, OpenSSL
 * backend). URL: sftp://user[:password]@host[:port][/path] - password percent-encoded by the form.
 * Empty path = the user's home folder. One connection per call (thread-safe, as for SMB).
 * Note: the server's host key is not verified (no known_hosts on the console) - like accepting it
 * the first time; the password still travels encrypted.
 */
#include "pp_sftp.h"
#include <libssh2.h>
#include <libssh2_sftp.h>
#include <ctype.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct { char user[256], pass[256], host[256], path[1024]; int port; } surl_t;

static void pct_decode(char *s)
{
    char *r = s, *w = s;
    while (*r)
    {
        if (r[0] == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2]))
        { char hx[3] = {r[1], r[2], 0}; *w++ = (char)strtol(hx, NULL, 16); r += 3; }
        else *w++ = *r++;
    }
    *w = 0;
}
/* sftp://user:pass@host:port/path */
int pp_sftp_parse(const char *url, char *user, char *pass, char *host, int *port, char *path)
{
    surl_t u;
    memset(&u, 0, sizeof(u));
    u.port = 22;
    if (strncmp(url, "sftp://", 7) != 0) return -1;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *at = strchr(p, '@');
    if (at && slash && at > slash) at = NULL;
    if (at)
    {
        const char *colon = memchr(p, ':', (size_t)(at - p));
        if (colon)
        {
            snprintf(u.user, sizeof(u.user), "%.*s", (int)(colon - p), p);
            snprintf(u.pass, sizeof(u.pass), "%.*s", (int)(at - colon - 1), colon + 1);
        }
        else snprintf(u.user, sizeof(u.user), "%.*s", (int)(at - p), p);
        p = at + 1;
    }
    const char *hend = slash ? slash : p + strlen(p);
    snprintf(u.host, sizeof(u.host), "%.*s", (int)(hend - p), p);
    char *pc = strchr(u.host, ':');
    if (pc) { u.port = atoi(pc + 1); *pc = 0; }
    /* "/abs/path" = absolute; "/~" or "/~/sub" = relative to the home folder (as curl does) */
    snprintf(u.path, sizeof(u.path), "%s", slash ? slash : "/~");
    pct_decode(u.user); pct_decode(u.pass); pct_decode(u.path);
    if (!strcmp(u.path, "/") || !u.path[0]) snprintf(u.path, sizeof(u.path), "/");
    if (!strncmp(u.path, "/~", 2) && (u.path[2] == 0 || u.path[2] == '/'))
    {
        char rel[1024];
        snprintf(rel, sizeof(rel), ".%s", u.path + 2);  /* "/~/Film" -> "./Film", "/~" -> "." */
        strcpy(u.path, rel);
    }
    if (!u.host[0]) return -1;
    strcpy(user, u.user); strcpy(pass, u.pass); strcpy(host, u.host); *port = u.port; strcpy(path, u.path);
    return 0;
}

typedef struct { int sock; LIBSSH2_SESSION *s; LIBSSH2_SFTP *f; char path[1024]; } conn_t;

static void sftp_close_all(conn_t *c)
{
    if (c->f) libssh2_sftp_shutdown(c->f);
    if (c->s) { libssh2_session_disconnect(c->s, "bye"); libssh2_session_free(c->s); }
    if (c->sock >= 0) close(c->sock);
    c->f = NULL; c->s = NULL; c->sock = -1;
}
static int sftp_open_conn(const char *url, conn_t *c, char *err, size_t ecap)
{
    static int inited = 0;
    char user[256], pass[256], host[256];
    int port;
    c->sock = -1; c->s = NULL; c->f = NULL;
    if (pp_sftp_parse(url, user, pass, host, &port, c->path) < 0) { snprintf(err, ecap, "bad address"); return -1; }
    if (!inited) { libssh2_init(0); inited = 1; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    char ps[16]; snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res) { snprintf(err, ecap, "cannot resolve %s", host); return -1; }
    c->sock = socket(AF_INET, SOCK_STREAM, 0);
    if (c->sock < 0 || connect(c->sock, res->ai_addr, res->ai_addrlen) != 0)
    { freeaddrinfo(res); snprintf(err, ecap, "cannot connect to %s:%d", host, port); sftp_close_all(c); return -1; }
    freeaddrinfo(res);
    c->s = libssh2_session_init_ex(NULL, NULL, NULL, NULL);
    if (!c->s) { snprintf(err, ecap, "no memory"); sftp_close_all(c); return -1; }
    libssh2_session_set_blocking(c->s, 1);
    libssh2_session_set_timeout(c->s, 10000);
    if (libssh2_session_handshake(c->s, c->sock) != 0) { snprintf(err, ecap, "SSH handshake failed"); sftp_close_all(c); return -1; }
    if (libssh2_userauth_password_ex(c->s, user, (unsigned)strlen(user), pass, (unsigned)strlen(pass), NULL) != 0)
    { snprintf(err, ecap, "login refused (user or password)"); sftp_close_all(c); return -1; }
    c->f = libssh2_sftp_init(c->s);
    if (!c->f) { snprintf(err, ecap, "SFTP not available on this server"); sftp_close_all(c); return -1; }
    return 0;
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
int pp_sftp_list(const char *url, char *json, size_t cap)
{
    conn_t c; char err[300] = {0};
    if (sftp_open_conn(url, &c, err, sizeof(err)) < 0)
    { char e[320]; jesc(e, sizeof(e), err); snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e); return -1; }
    LIBSSH2_SFTP_HANDLE *d = libssh2_sftp_open_ex(c.f, c.path, (unsigned)strlen(c.path), 0, 0, LIBSSH2_SFTP_OPENDIR);
    if (!d) { snprintf(json, cap, "{\"ok\":false,\"err\":\"cannot open folder\"}"); sftp_close_all(&c); return -1; }
    size_t o = (size_t)snprintf(json, cap, "{\"ok\":true,\"items\":[");
    int first = 1, n = 0;
    char name[512];
    LIBSSH2_SFTP_ATTRIBUTES a;
    while (o + 700 < cap && libssh2_sftp_readdir_ex(d, name, sizeof(name), NULL, 0, &a) > 0)
    {
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        const int dir = (a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(a.permissions);
        const unsigned long long sz = (a.flags & LIBSSH2_SFTP_ATTR_SIZE) ? (unsigned long long)a.filesize : 0;
        char nm[1100]; jesc(nm, sizeof(nm), name);
        o += (size_t)snprintf(json + o, cap - o, "%s{\"n\":\"%s\",\"d\":%d,\"s\":%llu}", first ? "" : ",", nm, dir, sz);
        first = 0; ++n;
    }
    libssh2_sftp_close_handle(d);
    snprintf(json + o, cap - o, "]}");
    sftp_close_all(&c);
    return n;
}
int pp_sftp_size(const char *url, long long *size_out)
{
    conn_t c; char err[300];
    *size_out = -1;
    if (sftp_open_conn(url, &c, err, sizeof(err)) < 0) return -1;
    LIBSSH2_SFTP_ATTRIBUTES a;
    int rc = libssh2_sftp_stat_ex(c.f, c.path, (unsigned)strlen(c.path), LIBSSH2_SFTP_STAT, &a);
    if (rc == 0 && (a.flags & LIBSSH2_SFTP_ATTR_SIZE)) *size_out = (long long)a.filesize; else rc = -1;
    sftp_close_all(&c);
    return rc;
}
int pp_sftp_send(const char *url, int sock, long long r0, long long r1)
{
    conn_t c; char err[300];
    if (sftp_open_conn(url, &c, err, sizeof(err)) < 0) return -1;
    LIBSSH2_SFTP_HANDLE *h = libssh2_sftp_open_ex(c.f, c.path, (unsigned)strlen(c.path), LIBSSH2_FXF_READ, 0, LIBSSH2_SFTP_OPENFILE);
    if (!h) { sftp_close_all(&c); return -1; }
    libssh2_sftp_seek64(h, (libssh2_uint64_t)r0);
    char *buf = (char *)malloc(65536);
    long long left = r1 - r0 + 1;
    int ok = buf ? 0 : -1;
    while (buf && left > 0)
    {
        ssize_t r = libssh2_sftp_read(h, buf, left > 65536 ? 65536 : (size_t)left);
        if (r <= 0) { ok = -1; break; }
        size_t off = 0;
        while (off < (size_t)r)
        {
            ssize_t sn = send(sock, buf + off, (size_t)r - off, MSG_NOSIGNAL);
            if (sn <= 0) { left = 0; break; }
            off += (size_t)sn;
        }
        left -= r;
    }
    free(buf);
    libssh2_sftp_close_handle(h);
    sftp_close_all(&c);
    return ok;
}

/* v8.71: write a local file over SFTP (created or replaced, mode 0644) */
int pp_sftp_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    conn_t c; char err[256];
    if (sftp_open_conn(url, &c, err, sizeof(err)) < 0) { sftp_close_all(&c); fclose(in); return -2; }
    LIBSSH2_SFTP_HANDLE *h = libssh2_sftp_open_ex(c.f, c.path, (unsigned)strlen(c.path),
                                                  LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC, 0644, LIBSSH2_SFTP_OPENFILE);
    if (!h) { sftp_close_all(&c); fclose(in); return -3; }
    char *buf = (char *)malloc(65536);
    int ok = buf ? 0 : -4;
    long long pos = 0;
    size_t n;
    while (buf && (n = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < n)
        {
            ssize_t w = libssh2_sftp_write(h, buf + off, n - off);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += w;
            if (done) *done = pos;
        }
        if (ok) break;
    }
    free(buf);
    libssh2_sftp_close_handle(h);
    sftp_close_all(&c);
    fclose(in);
    return ok;
}
