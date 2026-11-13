# v8.46 (b): the Web Panel at ip:2124 becomes an installable web app (PWA)
#  - Full manifest at /manifest.webmanifest (name, icons from the app's icon0.png at 192 and 512,
#    standalone, dark theme, the whole UI as scope).
#  - A service worker at /sw.js caches the app shell (page, CSS, JS, icons) so the app opens at once
#    and even starts with the console asleep; anything under /api, /upload, /dlna, /stream is always
#    fetched live, never cached.
#  - The main page links the manifest, the apple-touch-icon and the mobile web-app meta, and
#    registers the service worker. "Add to Home Screen" then installs PS Play as a full-screen app.
#  - /icon-192.png and /icon-512.png serve the app icon (same source as the phone icon).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
def c_escape(src):
    out = []
    for line in src.splitlines(True):
        out.append('"' + line.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"')
    return '\n'.join(out)
sw = load('tools/patches_v846/files/sw.js') if os.path.exists(os.path.join(ROOT, 'tools/patches_v846/files/sw.js')) else io.open(os.path.join(HERE, 'files', 'sw.js')).read()
ix = load('src/ppcore/webui_index.h')
_anchor = '"</head>\\n"'
assert ix.count(_anchor) == 1, 'head anchor'
_ins = '\n'.join([
    '"<link rel=\\"manifest\\" href=\\"/manifest.webmanifest\\">\\n"',
    '"<meta name=\\"theme-color\\" content=\\"#0b0e14\\">\\n"',
    '"<link rel=\\"apple-touch-icon\\" href=\\"/icon-192.png\\">\\n"',
    '"<meta name=\\"apple-mobile-web-app-capable\\" content=\\"yes\\">\\n"',
    '"<meta name=\\"apple-mobile-web-app-status-bar-style\\" content=\\"black-translucent\\">\\n"',
    '"<meta name=\\"apple-mobile-web-app-title\\" content=\\"PS Play\\">\\n"',
    '"<script>if(\'serviceWorker\' in navigator){addEventListener(\'load\',function(){navigator.serviceWorker.register(\'/sw.js\').catch(function(){})})}</script>\\n"',
])
ix = ix.replace(_anchor, _ins + '\n' + _anchor, 1)
save('src/ppcore/webui_index.h', ix)

w = load('src/ppcore/pp_webui.c')
# routes: manifest, sw.js, icons. Put them next to the existing "/" route.
w = rep(w, '''    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI_INDEX);
        goto cleanup;
    }''', '''    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI_INDEX);
        goto cleanup;
    }
    /* v8.46: PWA - manifest, service worker, icons */
    if (strcmp(path, "/manifest.webmanifest") == 0) {
        reply(fd, "200 OK", "application/manifest+json",
              "{\\"name\\":\\"PS Play Control Center\\",\\"short_name\\":\\"PS Play\\",\\"id\\":\\"/\\",\\"start_url\\":\\"/\\","
              "\\"scope\\":\\"/\\",\\"display\\":\\"standalone\\",\\"orientation\\":\\"any\\","
              "\\"background_color\\":\\"#0b0e14\\",\\"theme_color\\":\\"#0b0e14\\","
              "\\"description\\":\\"Control your PS Play console from any device.\\","
              "\\"icons\\":[{\\"src\\":\\"/icon-192.png\\",\\"sizes\\":\\"192x192\\",\\"type\\":\\"image/png\\",\\"purpose\\":\\"any maskable\\"},"
              "{\\"src\\":\\"/icon-512.png\\",\\"sizes\\":\\"512x512\\",\\"type\\":\\"image/png\\",\\"purpose\\":\\"any maskable\\"}]}");
        goto cleanup;
    }
    if (strcmp(path, "/sw.js") == 0) {
        reply(fd, "200 OK", "application/javascript", WEBUI_SW);
        goto cleanup;
    }
    if (strcmp(path, "/icon-192.png") == 0 || strcmp(path, "/icon-512.png") == 0) {
        FILE *pf = fopen("/app0/sce_sys/icon0.png", "rb");
        if (!pf) { reply(fd, "404 Not Found", "text/plain", "no icon\\n"); goto cleanup; }
        fseek(pf, 0, SEEK_END); long isz = ftell(pf); fseek(pf, 0, SEEK_SET);
        if (isz > 0 && isz < 4 * 1024 * 1024) {
            char *ib = (char *)malloc((size_t)isz);
            if (ib && fread(ib, 1, (size_t)isz, pf) == (size_t)isz) {
                char ih[256];
                snprintf(ih, sizeof(ih), "HTTP/1.1 200 OK\\r\\nContent-Type: image/png\\r\\nContent-Length: %ld\\r\\n"
                         "Cache-Control: max-age=86400\\r\\nConnection: close\\r\\n\\r\\n", isz);
                send_all(fd, ih, strlen(ih)); send_all(fd, ib, (size_t)isz);
            }
            free(ib);
        }
        fclose(pf);
        goto cleanup;
    }''')
# embed the service worker as a C string before the route handler file
w = rep(w, '#include "webui_index.h"', '#include "webui_index.h"\n#include "webui_sw.h" /* v8.46 */')
save('src/ppcore/pp_webui.c', w)
io.open(os.path.join(ROOT, 'src/ppcore/webui_sw.h'), 'w', encoding='utf-8').write(
    '/* GENERATED by tools/patches_v846/patch_v846_b_webapp.py from tools/patches_v846/files/sw.js */\n'
    'static const char WEBUI_SW[] =\n' + c_escape(sw) + ';\n')
print('patch_v846_b_webapp: ok')
