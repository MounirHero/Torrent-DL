/*
 * v8.49: PC and NAS shared folders (SMB2/3) through libsmb2 (prebuilt for the PS5 in the PacBrew
 * sysroot). URL form: smb://[user[:password]@]host/share[/path]. The password is taken out of the
 * URL before libsmb2 parses it (libsmb2's own parser only knows the user) and set separately.
 * Every call opens its own connection (simple, thread-safe; the WebUI serves each request in its
 * own thread) and closes it at the end.
 */
#include "pp_smb.h"
#include <stdint.h>
#include <time.h>
#include <sys/types.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <fcntl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

/* split "smb://user:pass@host/share/path" -> url without the password, and the password */
static void split_password(const char *url, char *clean, size_t ccap, char *pass, size_t pcap)
{
    pass[0] = 0;
    snprintf(clean, ccap, "%s", url ? url : "");
    char *scheme = strstr(clean, "://");
    if (!scheme) return;
    char *auth = scheme + 3;
    char *at = strchr(auth, '@');
    char *slash = strchr(auth, '/');
    if (!at || (slash && slash < at)) return; /* no credentials */
    char *colon = memchr(auth, ':', (size_t)(at - auth));
    if (!colon) return; /* user only */
    snprintf(pass, pcap, "%.*s", (int)(at - colon - 1), colon + 1);
    memmove(colon, at, strlen(at) + 1); /* drop ":password" -> "user@host/..." */
    /* v8.51: the form saves the password percent-encoded (so @ : / work): decode it */
    {
        char *r = pass, *w = pass;
        while (*r)
        {
            if (r[0] == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2]))
            {
                char hx[3] = {r[1], r[2], 0};
                *w++ = (char)strtol(hx, NULL, 16);
                r += 3;
            }
            else *w++ = *r++;
        }
        *w = 0;
    }
}

typedef struct { struct smb2_context *ctx; struct smb2_url *u; } conn_t;

static int smb_connect(const char *url, conn_t *c, char *err, size_t ecap)
{
    char clean[1024], pass[256];
    c->ctx = NULL; c->u = NULL;
    split_password(url, clean, sizeof(clean), pass, sizeof(pass));
    c->ctx = smb2_init_context();
    if (!c->ctx) { snprintf(err, ecap, "no memory"); return -1; }
    smb2_set_timeout(c->ctx, 8);
    smb2_set_security_mode(c->ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);
    if (pass[0]) smb2_set_password(c->ctx, pass);
    c->u = smb2_parse_url(c->ctx, clean);
    if (!c->u) { snprintf(err, ecap, "bad address: %s", smb2_get_error(c->ctx)); return -1; }
    if (c->u->user) smb2_set_user(c->ctx, c->u->user);
    if (smb2_connect_share(c->ctx, c->u->server, c->u->share, c->u->user) < 0)
    {
        snprintf(err, ecap, "%s", smb2_get_error(c->ctx));
        return -1;
    }
    return 0;
}
static void smb_close(conn_t *c)
{
    if (c->ctx) { smb2_disconnect_share(c->ctx); }
    if (c->u) smb2_destroy_url(c->u);
    if (c->ctx) smb2_destroy_context(c->ctx);
    c->ctx = NULL; c->u = NULL;
}

/* JSON string escape into out */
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

int pp_smb_list(const char *url, char *json, size_t cap)
{
    conn_t c;
    char err[256] = {0};
    if (smb_connect(url, &c, err, sizeof(err)) < 0)
    {
        char e[300]; jesc(e, sizeof(e), err);
        snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e);
        smb_close(&c);
        return -1;
    }
    struct smb2dir *d = smb2_opendir(c.ctx, c.u->path ? c.u->path : "");
    if (!d)
    {
        char e[300]; jesc(e, sizeof(e), smb2_get_error(c.ctx));
        snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e);
        smb_close(&c);
        return -1;
    }
    size_t o = (size_t)snprintf(json, cap, "{\"ok\":true,\"items\":[");
    int first = 1, n = 0;
    struct smb2dirent *ent;
    while ((ent = smb2_readdir(c.ctx, d)) != NULL && o + 600 < cap)
    {
        if (!strcmp(ent->name, ".") || !strcmp(ent->name, "..")) continue;
        char nm[520]; jesc(nm, sizeof(nm), ent->name);
        o += (size_t)snprintf(json + o, cap - o, "%s{\"n\":\"%s\",\"d\":%d,\"s\":%llu}", first ? "" : ",", nm,
                              ent->st.smb2_type == SMB2_TYPE_DIRECTORY ? 1 : 0, (unsigned long long)ent->st.smb2_size);
        first = 0;
        ++n;
    }
    smb2_closedir(c.ctx, d);
    snprintf(json + o, cap - o, "]}");
    smb_close(&c);
    return n;
}

/* send bytes [r0, r1] of the file at url to the socket; size_out gets the file size. Returns 0, or -1 */
int pp_smb_size(const char *url, long long *size_out)
{
    conn_t c; char err[256];
    *size_out = -1;
    if (smb_connect(url, &c, err, sizeof(err)) < 0) { smb_close(&c); return -1; }
    struct smb2fh *fh = smb2_open(c.ctx, c.u->path ? c.u->path : "", O_RDONLY);
    if (!fh) { smb_close(&c); return -1; }
    struct smb2_stat_64 st;
    int rc = smb2_fstat(c.ctx, fh, &st);
    if (rc == 0) *size_out = (long long)st.smb2_size;
    smb2_close(c.ctx, fh);
    smb_close(&c);
    return rc == 0 ? 0 : -1;
}

int pp_smb_send(const char *url, int sock, long long r0, long long r1)
{
    conn_t c; char err[256];
    if (smb_connect(url, &c, err, sizeof(err)) < 0) { smb_close(&c); return -1; }
    struct smb2fh *fh = smb2_open(c.ctx, c.u->path ? c.u->path : "", O_RDONLY);
    if (!fh) { smb_close(&c); return -1; }
    uint8_t *buf = (uint8_t *)malloc(65536);
    long long pos = r0, left = r1 - r0 + 1;
    int ok = buf ? 0 : -1;
    while (buf && left > 0)
    {
        const uint32_t want = left > 65536 ? 65536 : (uint32_t)left;
        int r = smb2_pread(c.ctx, fh, buf, want, (uint64_t)pos);
        if (r <= 0) { ok = -1; break; }
        size_t off = 0;
        while (off < (size_t)r)
        {
            ssize_t sn = send(sock, buf + off, (size_t)r - off, MSG_NOSIGNAL);
            if (sn <= 0) { left = 0; break; } /* the player hung up: stop */
            off += (size_t)sn;
        }
        pos += r;
        left -= r;
    }
    free(buf);
    smb2_close(c.ctx, fh);
    smb_close(&c);
    return ok;
}

/* v8.71: write a local file to the share (created or replaced) */
int pp_smb_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    conn_t c; char err[256];
    if (smb_connect(url, &c, err, sizeof(err)) < 0) { smb_close(&c); fclose(in); return -2; }
    struct smb2fh *fh = smb2_open(c.ctx, c.u->path ? c.u->path : "", O_WRONLY | O_CREAT | O_TRUNC);
    if (!fh) { smb_close(&c); fclose(in); return -3; }
    uint8_t *buf = (uint8_t *)malloc(65536);
    int ok = buf ? 0 : -4;
    uint64_t pos = 0;
    size_t n;
    while (buf && (n = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < n)
        {
            int w = smb2_pwrite(c.ctx, fh, buf + off, (uint32_t)(n - off), pos);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += (uint64_t)w;
            if (done) *done = (long long)pos;
        }
        if (ok) break;
    }
    free(buf);
    smb2_close(c.ctx, fh);
    smb_close(&c);
    fclose(in);
    return ok;
}
