/*
 * v8.52: NAS folders over NFS (libnfs, prebuilt for the PS5 in the PacBrew sysroot).
 * NFS is mounted from an EXPORT; paths inside are relative to it. The app keeps the saved address
 * "nfs://host[:port]/export" as the root and passes the path inside it separately, so the export
 * boundary is never guessed. A port in the address sets the NFS port (mount port left automatic).
 */
#include "pp_nfs.h"
#include <stdint.h>
#include <time.h>
#include <sys/types.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <nfsc/libnfs.h>
#include <nfsc/libnfs-raw-nfs.h>

/* "nfs://host[:port]/export" -> host, port (0 = default), export ("/export") */
static int split_root(const char *root, char *host, size_t hcap, int *port, char *exp, size_t ecap)
{
    *port = 0;
    if (strncmp(root, "nfs://", 6) != 0) return -1;
    const char *h = root + 6, *sl = strchr(h, '/');
    if (!sl) return -1;
    size_t hl = (size_t)(sl - h);
    if (hl == 0 || hl >= hcap) return -1;
    memcpy(host, h, hl); host[hl] = 0;
    char *colon = strchr(host, ':');
    if (colon) { *port = atoi(colon + 1); *colon = 0; }
    snprintf(exp, ecap, "%s", sl);
    size_t el = strlen(exp);
    while (el > 1 && exp[el - 1] == '/') exp[--el] = 0;
    return 0;
}
static struct nfs_context *nfs_connect(const char *root, char *err, size_t ecap)
{
    char host[256], exp[1024];
    int port;
    if (split_root(root, host, sizeof(host), &port, exp, sizeof(exp)) < 0) { snprintf(err, ecap, "bad address"); return NULL; }
    struct nfs_context *n = nfs_init_context();
    if (!n) { snprintf(err, ecap, "no memory"); return NULL; }
    nfs_set_timeout(n, 8000);
    if (port > 0) nfs_set_nfsport(n, port);
    if (nfs_mount(n, host, exp) != 0)
    {
        snprintf(err, ecap, "%s", nfs_get_error(n));
        nfs_destroy_context(n);
        return NULL;
    }
    return n;
}
static void nfs_done(struct nfs_context *n) { if (n) { nfs_umount(n); nfs_destroy_context(n); } }
static const char *rel_or_root(const char *rel) { return rel && *rel ? rel : "/"; }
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
int pp_nfs_list(const char *root, const char *rel, char *json, size_t cap)
{
    char err[300] = {0};
    struct nfs_context *n = nfs_connect(root, err, sizeof(err));
    if (!n) { char e[320]; jesc(e, sizeof(e), err); snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e); return -1; }
    struct nfsdir *d = NULL;
    if (nfs_opendir(n, rel_or_root(rel), &d) != 0)
    {
        char e[320]; jesc(e, sizeof(e), nfs_get_error(n));
        snprintf(json, cap, "{\"ok\":false,\"err\":\"%s\"}", e);
        nfs_done(n);
        return -1;
    }
    size_t o = (size_t)snprintf(json, cap, "{\"ok\":true,\"items\":[");
    int first = 1, cnt = 0;
    struct nfsdirent *e;
    while ((e = nfs_readdir(n, d)) != NULL && o + 600 < cap)
    {
        if (!strcmp(e->name, ".") || !strcmp(e->name, "..")) continue;
        char nm[520]; jesc(nm, sizeof(nm), e->name);
        o += (size_t)snprintf(json + o, cap - o, "%s{\"n\":\"%s\",\"d\":%d,\"s\":%llu}", first ? "" : ",", nm,
                              e->type == NF3DIR ? 1 : 0, (unsigned long long)e->size);
        first = 0; ++cnt;
    }
    nfs_closedir(n, d);
    snprintf(json + o, cap - o, "]}");
    nfs_done(n);
    return cnt;
}
int pp_nfs_size(const char *root, const char *rel, long long *size_out)
{
    char err[300];
    *size_out = -1;
    struct nfs_context *n = nfs_connect(root, err, sizeof(err));
    if (!n) return -1;
    struct nfsfh *fh = NULL;
    int rc = -1;
    if (nfs_open(n, rel_or_root(rel), O_RDONLY, &fh) == 0)
    {
        struct nfs_stat_64 st;
        if (nfs_fstat64(n, fh, &st) == 0) { *size_out = (long long)st.nfs_size; rc = 0; }
        nfs_close(n, fh);
    }
    nfs_done(n);
    return rc;
}
int pp_nfs_send(const char *root, const char *rel, int sock, long long r0, long long r1)
{
    char err[300];
    struct nfs_context *n = nfs_connect(root, err, sizeof(err));
    if (!n) return -1;
    struct nfsfh *fh = NULL;
    if (nfs_open(n, rel_or_root(rel), O_RDONLY, &fh) != 0) { nfs_done(n); return -1; }
    char *buf = (char *)malloc(65536);
    long long pos = r0, left = r1 - r0 + 1;
    int ok = buf ? 0 : -1;
    while (buf && left > 0)
    {
        const uint64_t want = left > 65536 ? 65536 : (uint64_t)left;
        int r = nfs_pread(n, fh, (uint64_t)pos, want, buf); /* this libnfs: offset, count, buf */
        if (r <= 0) { ok = -1; break; }
        size_t off = 0;
        while (off < (size_t)r)
        {
            ssize_t sn = send(sock, buf + off, (size_t)r - off, MSG_NOSIGNAL);
            if (sn <= 0) { left = 0; break; }
            off += (size_t)sn;
        }
        pos += r; left -= r;
    }
    free(buf);
    nfs_close(n, fh);
    nfs_done(n);
    return ok;
}

/* v8.71: write a local file to the export (created or replaced). nfs_write(nfs, fh, count, buf) in this libnfs */
int pp_nfs_put(const char *root, const char *rel, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    char err[256];
    struct nfs_context *n = nfs_connect(root, err, sizeof(err));
    if (!n) { fclose(in); return -2; }
    struct nfsfh *fh = NULL;
    if (nfs_creat(n, rel_or_root(rel), 0644, &fh) != 0) { nfs_done(n); fclose(in); return -3; }
    char *buf = (char *)malloc(65536);
    int ok = buf ? 0 : -4;
    long long pos = 0;
    size_t got;
    while (buf && (got = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < got)
        {
            int w = nfs_write(n, fh, (uint64_t)(got - off), buf + off);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += w;
            if (done) *done = pos;
        }
        if (ok) break;
    }
    free(buf);
    nfs_close(n, fh);
    nfs_done(n);
    fclose(in);
    return ok;
}
