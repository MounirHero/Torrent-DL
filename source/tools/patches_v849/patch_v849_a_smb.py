# v8.49 (a): PC and NAS shared folders (SMB) - step 1: the engine
#  - libsmb2 (already built for the PS5 in the PacBrew sysroot) is linked into the app.
#  - src/ppcore/pp_smb.c: list a folder, size and stream a file of a share; URL
#    smb://[user[:password]@]host/share[/path]. One connection per call (thread-safe).
#  - WebUI routes: /api/smb/list?url=...  (folder as JSON)  and  /smb?url=...  (a file, with Range
#    so players can seek). The second is what the app will use to play SMB files in step 2.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for f in ('pp_smb.c', 'pp_smb.h'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))
m = load('Makefile')
m = rep(m, '''\t$(PACBREW_SYSROOT)/lib/libpsl.a $(PACBREW_SYSROOT)/lib/libarchive.a \\''',
        '''\t$(PACBREW_SYSROOT)/lib/libpsl.a $(PACBREW_SYSROOT)/lib/libarchive.a \\
\t$(PACBREW_SYSROOT)/lib/libsmb2.a \\''')
save('Makefile', m)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/api/fs/get") == 0 && !is_post && !is_put) {''', '''    /* v8.49: SMB shares - list a folder (JSON) and stream a file (with Range) */
    if (strcmp(path, "/api/smb/list") == 0) {
        char su[1024] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "smb://", 6) != 0) {
            reply(fd, "400 Bad Request", "application/json", "{\\"ok\\":false,\\"err\\":\\"url\\"}"); goto cleanup;
        }
        char *js = (char *)malloc(256 * 1024);
        if (!js) { reply(fd, "500 Error", "application/json", "{\\"ok\\":false}"); goto cleanup; }
        pp_smb_list(su, js, 256 * 1024);
        reply(fd, "200 OK", "application/json", js);
        free(js);
        goto cleanup;
    }
    if (strcmp(path, "/smb") == 0 && !is_post && !is_put) {
        char su[1024] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "smb://", 6) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "url\\n"); goto cleanup;
        }
        long long fsz = -1;
        if (pp_smb_size(su, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "smb\\n"); goto cleanup; }
        char rng[96] = {0};
        long long r0 = 0, r1 = fsz - 1;
        int partial = 0;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                long long a = rng[6] ? atoll(rng + 6) : -1, b = dash[1] ? atoll(dash + 1) : -1;
                if (a < 0 && b > 0) { a = fsz - b; b = fsz - 1; }
                if (b < 0 || b >= fsz) b = fsz - 1;
                if (a >= 0 && a <= b) { r0 = a; r1 = b; partial = 1; }
            }
        }
        char head[512];
        snprintf(head, sizeof(head),
                 "HTTP/1.1 %s\\r\\nContent-Type: %s\\r\\nAccept-Ranges: bytes\\r\\n%s%s%s"
                 "Content-Length: %lld\\r\\nAccess-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                 partial ? "206 Partial Content" : "200 OK", webui_mime(su), partial ? "Content-Range: bytes " : "",
                 "", "", r1 - r0 + 1);
        if (partial) {
            char cr[96];
            snprintf(cr, sizeof(cr), "Content-Range: bytes %lld-%lld/%lld\\r\\n", r0, r1, fsz);
            snprintf(head, sizeof(head),
                     "HTTP/1.1 206 Partial Content\\r\\nContent-Type: %s\\r\\nAccept-Ranges: bytes\\r\\n%s"
                     "Content-Length: %lld\\r\\nAccess-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                     webui_mime(su), cr, r1 - r0 + 1);
        }
        send_all(fd, head, strlen(head));
        pp_smb_send(su, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/api/fs/get") == 0 && !is_post && !is_put) {''')
w = rep(w, '#include "webui_index.h"', '#include "webui_index.h"\n#include "pp_smb.h" /* v8.49 */')
save('src/ppcore/pp_webui.c', w)
# libsmb2 calls getprotobyname("tcp"): not provided by any linked library -> minimal shim
sh = load('src/ppcore/ppcore_shims.c')
sh += '''

/* v8.49: getprotobyname, needed by libsmb2 (TCP_NODELAY). Not in any linked library on the PS5. */
#include <netdb.h>
struct protoent *getprotobyname(const char *name)
{
    static struct protoent tcp = {(char *)"tcp", NULL, 6}, udp = {(char *)"udp", NULL, 17};
    if (name && !strcmp(name, "tcp")) return &tcp;
    if (name && !strcmp(name, "udp")) return &udp;
    return NULL;
}
'''
save('src/ppcore/ppcore_shims.c', sh)
print('patch_v849_a_smb: ok')
