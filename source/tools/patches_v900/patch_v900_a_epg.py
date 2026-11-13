# v9.00 (a): TV guides that "do not install".
#  The user's log has no EPG activity at all: pp_epg.c never wrote to the log, so every failure stayed silent. And the
#  limits were too small for real national guides: 24 MB download, gunzip into a fixed 24 MB buffer (a 5 MB .xml.gz is
#  often 50-60 MB of XML: cut), 12000 programmes in the time window (XMLTV is ordered channel by channel: the channels
#  at the end of the file got no guide at all).
#  - gunzip grows its buffer as needed (4 MB .. 160 MB), keeps what it has on a truncated file or at the cap;
#  - download up to 48 MB; 50000 programmes (about 9 MB);
#  - every step and every error is logged in "epg" (host, bytes, unpacked size, programmes, seconds).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
e = load('src/ppcore/pp_epg.c')
e = rep(e, '#define PP_EPG_MAX_PROG 12000', '#define PP_EPG_MAX_PROG 50000 /* v9.00: was 12000 - national guides lost their last channels */')
e = rep(e, '#define PP_EPG_DL_CAP   (24 * 1024 * 1024)   /* XMLTV nazionali stanno sotto */',
           '#define PP_EPG_DL_CAP   (48 * 1024 * 1024)   /* v9.00: was 24 MB */\n#define PP_EPG_PLAIN_CAP (160u * 1024u * 1024u) /* v9.00: unpacked guide */\nextern void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); /* v9.00 */')
a = e.index('static char *gunzip(const char *in, int in_len, int *out_len)')
b = e.index('\n}\n', a) + 3
e = e[:a] + r'''static char *gunzip(const char *in, int in_len, int *out_len) /* v9.00: the buffer grows as needed */
{
    z_stream zs;
    size_t cap = (size_t)in_len * 8;
    char *out;
    int rc;

    if (cap < (4u << 20))
        cap = 4u << 20;
    if (cap > PP_EPG_PLAIN_CAP)
        cap = PP_EPG_PLAIN_CAP;
    out = malloc(cap + 1);
    if (!out)
        return NULL;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 15 + 32) != Z_OK) {
        free(out);
        return NULL;
    }
    zs.next_in = (Bytef *)(uintptr_t)in;
    zs.avail_in = (uInt)in_len;
    for (int guard = 0; guard < 100000; guard++) {
        zs.next_out = (Bytef *)out + zs.total_out;
        zs.avail_out = (uInt)(cap - zs.total_out);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_STREAM_END)
            break;
        if (rc != Z_OK && rc != Z_BUF_ERROR) {
            pp_log_write("epg", "gunzip", "inflate error %d after %lu bytes", rc, (unsigned long)zs.total_out);
            if (zs.total_out > 0)
                break; /* keep what was unpacked */
            inflateEnd(&zs);
            free(out);
            return NULL;
        }
        if (zs.avail_out != 0 && zs.avail_in == 0) {
            pp_log_write("epg", "gunzip", "the download ends before the end of the archive: %lu bytes kept", (unsigned long)zs.total_out);
            break; /* truncated download: keep what we have */
        }
        if (zs.avail_out == 0) {
            if (cap >= PP_EPG_PLAIN_CAP) {
                pp_log_write("epg", "gunzip", "guide over %u MB: the first %u MB are used", PP_EPG_PLAIN_CAP >> 20, PP_EPG_PLAIN_CAP >> 20);
                break;
            }
            size_t ncap = cap * 2;
            if (ncap > PP_EPG_PLAIN_CAP)
                ncap = PP_EPG_PLAIN_CAP;
            char *grown = realloc(out, ncap + 1);
            if (!grown) {
                pp_log_write("epg", "gunzip", "no memory to unpack beyond %lu MB: that part is used", (unsigned long)(cap >> 20));
                break;
            }
            out = grown;
            cap = ncap;
        }
    }
    *out_len = (int)zs.total_out;
    inflateEnd(&zs);
    out[*out_len] = 0;
    return out;
}
''' + e[b:]
e = rep(e, '''static void set_msg(int status, const char *msg)
{
    pthread_mutex_lock(&g_mtx);''', '''static void set_msg(int status, const char *msg)
{
    if (msg) /* v9.00: every step and error in the log ("epg") */
        pp_log_write("epg", "status", "%s%s", status == 3 ? "ERROR: " : "", msg);
    pthread_mutex_lock(&g_mtx);''')
e = rep(e, '''    set_msg(1, "DOWNLOADING GUIDE");''', '''    { /* v9.00: which guide (host only: Xtream guides carry the account in the address) */
        char host[160] = {0};
        const char *h = strstr(url, "://");
        snprintf(host, sizeof host, "%s", h ? h + 3 : url);
        host[strcspn(host, "/?")] = 0;
        pp_log_write("epg", "worker", "guide from %s", host);
    }
    time_t t0 = time(NULL);
    set_msg(1, "DOWNLOADING GUIDE");''')
e = rep(e, '''    len = http_get(url, dl, PP_EPG_DL_CAP);
    if (len <= 0) {''', '''    len = http_get(url, dl, PP_EPG_DL_CAP);
    pp_log_write("epg", "worker", "downloaded %d bytes%s", len, len >= PP_EPG_DL_CAP - 1 ? " (cut at 48 MB)" : "");
    if (len <= 0) {''')
e = rep(e, '''        dl = plain;
        len = ulen;
    }''', '''        dl = plain;
        len = ulen;
        pp_log_write("epg", "worker", "unpacked to %d bytes", len);
    }''')
e = rep(e, '''            char m[96];
            snprintf(m, sizeof(m), "%d PROGRAMMES LOADED", n);''', '''            char m[96];
            snprintf(m, sizeof(m), "%d PROGRAMMES LOADED", n);
            pp_log_write("epg", "worker", "%d programmes in the window (cap %d), %ld s", n, PP_EPG_MAX_PROG, (long)(time(NULL) - t0));''')
save('src/ppcore/pp_epg.c', e)
print('patch_v900_a_epg: ok')
