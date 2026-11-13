/* pplogd - read-only log server for PS Play (payload, launched through elfldr :9021).
 * For when PS Play itself does not start or the console froze: reads /data/ps_play/logs over HTTP, nothing else.
 *   GET /                 the files with their sizes
 *   GET /<name>?tail=N    the last N bytes of a log (default 262144; tail=0: the whole file, up to 8 MB)
 *   GET /quit             exits
 * Only plain names ([A-Za-z0-9._-], no leading dot): no paths, no writes. Exits by itself after 30 minutes idle.
 * Port 2130 (PS Play's panel is 2124). v1.005 b98. */
#include <dirent.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define PORT 2130
#define LOGDIR "/data/ps_play/logs"

static void send_all(int fd, const char *p, size_t n)
{
    while (n) { const ssize_t w = send(fd, p, n, 0); if (w <= 0) return; p += w; n -= (size_t)w; }
}
static void head(int fd, const char *status, long long len)
{
    char h[256];
    const int n = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n", status, len);
    send_all(fd, h, (size_t)n);
}
static void text(int fd, const char *status, const char *t) { head(fd, status, (long long)strlen(t)); send_all(fd, t, strlen(t)); }
static int plain(const char *s)
{
    if (!*s || *s == '.' || strlen(s) > 120) return 0;
    for (; *s; ++s) if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '_' || *s == '-')) return 0;
    return 1;
}
static void listing(int fd)
{
    static char out[65536];
    size_t o = 0;
    DIR *d = opendir(LOGDIR);
    if (!d) { text(fd, "500 Error", "no log folder\n"); return; }
    struct dirent *e;
    while ((e = readdir(d)) != NULL && o < sizeof out - 200)
    {
        if (e->d_name[0] == '.') continue;
        char p[512]; struct stat st;
        snprintf(p, sizeof p, "%s/%s", LOGDIR, e->d_name);
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        char tm[32]; struct tm lt; localtime_r(&st.st_mtime, &lt); strftime(tm, sizeof tm, "%Y-%m-%d %H:%M:%S", &lt);
        o += (size_t)snprintf(out + o, sizeof out - o, "%10lld  %s  %s\n", (long long)st.st_size, tm, e->d_name);
    }
    closedir(d);
    out[o] = 0;
    text(fd, "200 OK", out);
}
static void file(int fd, const char *name, long long tail)
{
    if (!plain(name)) { text(fd, "403 Forbidden", "plain names only\n"); return; }
    char p[512]; struct stat st;
    snprintf(p, sizeof p, "%s/%s", LOGDIR, name);
    if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) { text(fd, "404 Not Found", "no such log\n"); return; }
    long long want = tail > 0 ? tail : 8LL << 20;
    if (want > (8LL << 20)) want = 8LL << 20;
    long long off = st.st_size > want ? st.st_size - want : 0;
    FILE *f = fopen(p, "rb");
    if (!f) { text(fd, "500 Error", "cannot open\n"); return; }
    fseek(f, off, SEEK_SET);
    head(fd, "200 OK", st.st_size - off);
    char b[16384]; size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) send_all(fd, b, n);
    fclose(f);
}
int main(void)
{
    const int ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 8) != 0) return 1;   /* another copy runs */
    time_t last = time(NULL);
    for (;;)
    {
        fd_set set; FD_ZERO(&set); FD_SET(ls, &set);
        struct timeval tv = {5, 0};
        if (select(ls + 1, &set, NULL, NULL, &tv) <= 0) { if (time(NULL) - last > 1800) break; continue; }
        const int c = accept(ls, NULL, NULL);
        if (c < 0) continue;
        last = time(NULL);
        struct timeval rt = {5, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
        char req[2048]; ssize_t n = recv(c, req, sizeof req - 1, 0);
        if (n > 0)
        {
            req[n] = 0;
            char path[600] = "";
            if (sscanf(req, "GET %599s", path) == 1)
            {
                long long tail = 262144;
                char *q = strchr(path, '?');
                if (q) { *q++ = 0; const char *t = strstr(q, "tail="); if (t) tail = atoll(t + 5); }
                if (!strcmp(path, "/")) listing(c);
                else if (!strcmp(path, "/quit")) { text(c, "200 OK", "bye\n"); close(c); break; }
                else file(c, path + 1, tail);
            }
            else text(c, "400 Bad Request", "GET only\n");
        }
        close(c);
    }
    close(ls);
    return 0;
}
