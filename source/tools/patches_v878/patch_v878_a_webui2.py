# v8.78 (a): the new web panel, phase 1. Sources in webui/ (index.html, app.js, app.css), turned into src/ppcore/webui_v2.h
# by tools/gen_webui_v2.py (run here, so editing webui/ and rebuilding is enough). Served at "/" (and /index.html), files at
# /v2/app.js and /v2/app.css; the previous panel stays whole at /legacy (it keeps /app.js and /style.css).
# One-page app on the existing JSON API: dashboard (now playing with controls, send a link, transfers, recent, system),
# remote (full pad, press and release, keyboard on a computer), files (list/grid, image previews, multi upload with
# progress, drag and drop, new folder, rename, delete, download, play on the PS5), downloads + torrents in sections with
# controls and torrent search, IPTV (channels with groups and search, playlists, play on the PS5), cast (play or download a
# link, a "Send to PS Play" bookmarklet that opens #/send?url=..., DLNA), logs. Library, settings and shop: phase 2 (they
# point to the classic panel meanwhile). Side bar on a computer, tab bar on a phone.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
c = load('src/ppcore/pp_webui.c')
first_include = c.index('#include "webui_index.h"') if '#include "webui_index.h"' in c else c.index('#include')
c = c[:first_include] + '#include "webui_v2.h" /* v8.78: the new web panel (webui/) */\n' + c[first_include:]
c = rep(c, '''    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI_INDEX);
        goto cleanup;
    }''', '''    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) { /* v8.78: the new panel */
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI2_INDEX);
        goto cleanup;
    }
    if (strcmp(path, "/v2/app.js") == 0) {
        reply(fd, "200 OK", "application/javascript; charset=utf-8", WEBUI2_JS);
        goto cleanup;
    }
    if (strcmp(path, "/v2/app.css") == 0) {
        reply(fd, "200 OK", "text/css; charset=utf-8", WEBUI2_CSS);
        goto cleanup;
    }
    if (strcmp(path, "/legacy") == 0 || strcmp(path, "/legacy/") == 0) { /* v8.78: the previous panel, whole */
        reply(fd, "200 OK", "text/html; charset=utf-8", WEBUI_INDEX);
        goto cleanup;
    }''')
save('src/ppcore/pp_webui.c', c)
print('patch_v878_a_webui2: ok')
