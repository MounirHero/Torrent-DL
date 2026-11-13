# v8.78 (b): checks of phase 1 against the server, before shipping it.
#  - Downloads: GET /api/downloads writes the state as text (queued, active, paused, done, error, canceled); the panel
#    compared numbers (and with the wrong meaning: 2 = paused in the app, not completed). Fixed in webui/app.js (tested in
#    Node with the server's exact JSON: every state lands in the right section with the right label and button).
#  - "Share > PS Play": the manifest had no share_target; added (GET to "/" with url / text / title); the panel opens the
#    Send page with the shared link. Android offers it only for installed web apps, which need HTTPS or Chrome's
#    "treat this origin as secure" flag for the PS5 address; the bookmarklet works everywhere.
#  Every other call of the panel was checked against pp_webui.c: /status, /api/recent, /api/sysinfo, /cmd (pause, stop,
#  seek &v=, home), /play, /magnet (url), POST /api/downloads (url), downloads cancel/remove/clear_finished (id), /api/fs and
#  /api/fs/op (mkdir/rename/delete, src/dst), /api/fs/get (inline), /upload/fs (?dir=, X-Filename header), torrent list,
#  ctl (?slot=&op=) and search, IPTV channels (g/i/l/n), playlists, play and reload, logs list and ?p=, and the 16 pad bits.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL) # webui/ -> webui_v2.h
c = load('src/ppcore/pp_webui.c')
c = rep(c, r'''              "\"description\":\"Control your PS Play console from any device.\","''', r'''              "\"description\":\"Control your PS Play console from any device.\","
              "\"share_target\":{\"action\":\"/\",\"method\":\"GET\",\"params\":{\"title\":\"title\",\"text\":\"text\",\"url\":\"url\"}}," /* v8.78 */''')
save('src/ppcore/pp_webui.c', c)
print('patch_v878_b_fixes: ok')
