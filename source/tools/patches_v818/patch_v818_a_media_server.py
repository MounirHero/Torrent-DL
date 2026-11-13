# v8.18 (a): PS Play as a media server + seekable streaming to the phone
#  - /api/fs/get answers Range requests (206 Partial Content, Accept-Ranges). Without them a
#    phone browser could not jump inside a video and Safari often refused to play it at all,
#    so v8.14's "Continue on this phone" could not resume local files at the right second.
#  - More media types: mkv, mov, avi, ts, m4a, aac, ogg, wav, opus.
#  - New page /media: every video and music file found in /data/ps_play and on USB drives
#    (3 levels deep, up to 600 files), with a Play link (phone browser) and a VLC link. Any device
#    on the network can watch the console's files.
#  - The phone page opens local files inline (with the real media type).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (!strcasecmp(d,".webm")) return "video/webm";''', '''    if (!strcasecmp(d,".webm")) return "video/webm";
    if (!strcasecmp(d,".mkv")) return "video/x-matroska";       /* v8.18 */
    if (!strcasecmp(d,".mov")) return "video/quicktime";
    if (!strcasecmp(d,".avi")) return "video/x-msvideo";
    if (!strcasecmp(d,".ts")||!strcasecmp(d,".m2ts")) return "video/mp2t";
    if (!strcasecmp(d,".m4a")) return "audio/mp4";
    if (!strcasecmp(d,".aac")) return "audio/aac";
    if (!strcasecmp(d,".ogg")||!strcasecmp(d,".opus")) return "audio/ogg";
    if (!strcasecmp(d,".wav")) return "audio/wav";''')

# Range support in /api/fs/get
w = rep(w, '''        char head[1024];
        char inl[4] = {0};
        if (query) query_param(query, "inline", inl, sizeof(inl));
        if (inl[0] == '1') {''', '''        char head[1024];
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
                 "HTTP/1.1 206 Partial Content\\r\\nContent-Type: %s\\r\\nAccept-Ranges: bytes\\r\\n"
                 "Content-Range: bytes %lld-%lld/%lld\\r\\nContent-Length: %lld\\r\\n"
                 "Access-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                 webui_mime(fp), r0, r1, (long long)st.st_size, r1 - r0 + 1);
            send_all(fd, head, strlen(head));
            lseek(ffd, (off_t)r0, SEEK_SET);
            long long left = r1 - r0 + 1;
            char *cpy = (char *)malloc(65536);
            if (cpy) {
                while (left > 0) {
                    ssize_t r = read(ffd, cpy, left > 65536 ? 65536 : (size_t)left);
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
        if (inl[0] == '1') {''')
w = rep(w, '''                 "HTTP/1.0 200 OK\\r\\nContent-Type: %s\\r\\n"
                 "Content-Length: %lld\\r\\n"
                 "Access-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                 webui_mime(fp), (long long)st.st_size);''', '''                 "HTTP/1.1 200 OK\\r\\nContent-Type: %s\\r\\nAccept-Ranges: bytes\\r\\n"
                 "Content-Length: %lld\\r\\n"
                 "Access-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                 webui_mime(fp), (long long)st.st_size);''')
# phone page: inline
w = rep(w, '''var u=now.url.indexOf('http')==0?now.url:'/api/fs/get?path='+encodeURIComponent(now.url);''',
        '''var u=now.url.indexOf('http')==0?now.url:'/api/fs/get?inline=1&path='+encodeURIComponent(now.url);''')

# /media page
media = r'''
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
'''
w = rep(w, '\nstatic void reply(int fd, const char *status, const char *ctype,', media + '\nstatic void reply(int fd, const char *status, const char *ctype,')
w = rep(w, '''    if (strcmp(path, "/phone.webmanifest") == 0) {''', '''    if (strcmp(path, "/media") == 0) { /* v8.18: the console's videos and music for any device */
        size_t len = 0, cap = 65536;
        int count = 0;
        char *list = (char *)malloc(cap);
        if (!list) { reply(fd, "500 Error", "text/plain", "no memory\\n"); goto cleanup; }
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
        int hl = snprintf(hd, sizeof(hd), "HTTP/1.1 200 OK\\r\\nContent-Type: text/html; charset=utf-8\\r\\n"
                          "Content-Length: %zu\\r\\nConnection: close\\r\\n\\r\\n", total);
        send_all(fd, hd, (size_t)hl);
        send_all(fd, HEAD_, strlen(HEAD_));
        send_all(fd, list, len);
        send_all(fd, tail, strlen(tail));
        free(list);
        goto cleanup;
    }
    if (strcmp(path, "/phone.webmanifest") == 0) {''')
save('src/ppcore/pp_webui.c', w)
print('patch_v818_a_media_server: ok')
