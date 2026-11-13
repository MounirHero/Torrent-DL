import http.server, json, urllib.parse, os, threading
W = '/home/claude/nat/ps5-homebrew-ui/webui'
SETTINGS = {"sections": [
 {"n": "GENERAL", "rows": [{"id": 2, "l": "Language", "v": "English", "k": "value", "t": 0},
   {"sub": "Accessibility", "rows": [{"id": 81, "l": "Screen reader", "v": "OFF", "k": "toggle", "t": 1}, {"id": 87, "l": "Voice commands (hold L3)", "v": "ON", "k": "toggle", "t": 1}, {"id": 76, "l": "Text size", "v": "Normal", "k": "value", "t": 0}]},
   {"sub": "Accounts & keys", "rows": [{"id": 58, "l": "Debrid accounts", "v": "", "k": "action", "t": 1}, {"id": 78, "l": "AcoustID key", "v": "not set", "k": "action", "t": 1}]},
   {"id": 19, "l": "Confirm on exit", "v": "ON", "k": "toggle", "t": 0}]},
 {"n": "NETWORK", "rows": [{"sub": "Downloads", "rows": [{"id": 45, "l": "Simultaneous downloads", "v": "3", "k": "value", "t": 0}, {"id": 85, "l": "Download folder", "v": "USB 1 (usb0)", "k": "value", "t": 0}]}, {"id": 66, "l": "Network test", "v": "", "k": "action", "t": 1}]},
 {"n": "VIDEO & SUBS", "rows": [{"sub": "Video quality", "rows": [{"id": 7, "l": "Resolution", "v": "1080p", "k": "value", "t": 0}]}, {"id": 13, "l": "Skip intro", "v": "OFF", "k": "toggle", "t": 0}]}]}
GAMES = [{"t": "Gran Turismo 7", "id": "PPSA01316"}, {"t": "Persona 5 Royal", "id": "CUSA17416"}, {"t": "Astro Bot", "id": "PPSA21345"}, {"t": "Bloodborne", "id": "CUSA00900"}, {"t": "Ratchet & Clank: Rift Apart", "id": "PPSA01474"}]
MUSIC = [{"n": "Clair de Lune.flac", "p": "/mnt/usb0/MUSIC/Debussy/Clair de Lune.flac"}, {"n": "Gymnopedie No.1.mp3", "p": "/mnt/usb0/MUSIC/Satie/Gymnopedie No.1.mp3"}]
SHOP = {"total": 3, "items": [{"t": "Astro's Playroom", "p": "", "id": "PPSA01325", "sz": 9663676416, "lk": [{"n": "1fichier", "u": "https://1fichier.com/?abc"}, {"n": "Pixeldrain", "u": "https://pixeldrain.com/u/xyz"}]},
  {"t": "Demon's Souls", "p": "", "id": "PPSA01341", "sz": 35433480192, "lk": [{"n": "MediaFire", "u": "https://www.mediafire.com/file/q"}]}, {"t": "Returnal", "p": "", "id": "PPSA01284", "sz": 54760833024, "lk": []}]}
CMDS = []
import time as _t
from PIL import Image as _I
import io as _io
def _png(seed):
    im = _I.new('RGB', (480, 320), (40 + seed * 30 % 200, 90 + seed * 50 % 150, 160 - seed * 20 % 120)); b = _io.BytesIO(); im.save(b, 'PNG'); return b.getvalue()
ALBUMS = [{"name": "Holiday 2026", "path": "/mnt/usb0/Photos/Holiday 2026", "count": 4, "cover": "/mnt/usb0/Photos/Holiday 2026/p0.png"},
          {"name": "Screenshots - Astro Bot", "path": "/user/av_contents/photo/Astro", "count": 2, "cover": "/user/av_contents/photo/Astro/p1.png"}]
DATA = {
 '/status': {"playing": True, "title": "The Expanse S01E03 - Remember the Cant", "position": 1312, "duration": 2496, "accent": "#4b8fe8", "dl_active": 2, "pkg_on": False, "pkg_pct": 0, "pkg_status": ""},
 '/api/sysinfo': {"app": "PS Play Native GL v8.78", "ip": "192.168.1.50", "model": "PS5", "port": 2124},
 '/api/recent': {"items": [{"name": "The Expanse S01E03", "path": "https://example.org/v.mkv"}, {"name": "Holiday.jpg", "path": "/mnt/usb0/Photos/Holiday.jpg"}, {"name": "Clair de Lune.flac", "path": "/mnt/usb0/MUSIC/Clair de Lune.flac"}]},
 '/api/downloads': [{"id": 1, "label": "Big.Buck.Bunny.1080p.mkv", "state": "active", "total": 734003200, "have": 301989888, "kbps": 4120.5},
                    {"id": 2, "label": "Sintel.4K.mkv", "state": "queued", "total": 0, "have": 0, "kbps": 0},
                    {"id": 3, "label": "Avatar Changer PS5.pkg", "state": "done", "total": 52428800, "have": 52428800, "kbps": 0},
                    {"id": 4, "label": "broken-link.zip", "state": "error", "total": 0, "have": 0, "kbps": 0}],
 '/api/torrent/list': {"items": [{"slot": 0, "name": "ubuntu-24.04-desktop-amd64.iso", "progress": 63, "peers": 41, "speed_kbps": 8800, "status": 1, "paused": False}]},
 '/api/fs': {"path": "/mnt/usb0", "dir": True, "items": [{"name": "MUSIC", "path": "/mnt/usb0/MUSIC", "dir": True, "size": 0}, {"name": "roms", "path": "/mnt/usb0/roms", "dir": True, "size": 0},
             {"name": "Holiday.jpg", "path": "/mnt/usb0/Holiday.jpg", "dir": False, "size": 2381203}, {"name": "film.mkv", "path": "/mnt/usb0/film.mkv", "dir": False, "size": 1734003200}]},
 '/api/iptv_channels': {"count": 4, "items": [{"i": 0, "n": "Rai 1 HD", "g": "Italia", "l": ""}, {"i": 1, "n": "Rai 2 HD", "g": "Italia", "l": ""}, {"i": 2, "n": "BBC One", "g": "UK", "l": ""}, {"i": 3, "n": "NASA TV", "g": "Science", "l": ""}]},
 '/api/iptv_playlists': [{"name": "it.m3u", "path": "/data/ps_play/iptv/it.m3u", "size": 182211}],
 '/api/logs': ["20261015.log", "errors.log", "crash.log"],
}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body, ctype):
        b = body if isinstance(body, bytes) else body.encode()
        self.send_response(code); self.send_header('Content-Type', ctype); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        u = urllib.parse.urlparse(self.path); p = u.path
        files = {'/': 'index.html', '/index.html': 'index.html', '/v2/app.js': 'app.js', '/v2/app.css': 'app.css'}
        if p in files:
            ct = {'html': 'text/html', 'js': 'application/javascript', 'css': 'text/css'}[files[p].split('.')[-1]]
            return self.send(200, open(os.path.join(W, files[p]), 'rb').read(), ct + '; charset=utf-8')
        if p == '/api/logs' and u.query: return self.send(200, '12:00:01 I [main] [boot] PS Play avviato\n12:00:02 I [main] [games] giochi installati: 21\n', 'text/plain')
        if p == '/api/v2/get':
            k = urllib.parse.parse_qs(u.query).get('k', [''])[0]
            return self.send(200, json.dumps({'settings': SETTINGS, 'games': GAMES, 'music': MUSIC}.get(k, {'pending': True})), 'application/json')
        if p == '/api/v2/epgnow':
            return self.send(200, json.dumps([{"i": 0, "now": "TG1", "next": "Porta a Porta", "p": 35, "m": 12}, {"i": 2, "now": "BBC News at Six", "next": "EastEnders", "p": 80, "m": 6}]), 'application/json')
        if p == '/api/v2/epg':
            n = int(_t.time()); st = n - 1800
            items = [{"s": st + k * 1800, "e": st + (k + 1) * 1800, "t": t} for k, t in enumerate(["TG1", "Porta a Porta", "Cinema: Il Gattopardo", "Notte Rai", "TG1 Notte"])]
            return self.send(200, json.dumps({"now": n, "name": "Rai 1 HD", "items": items}), 'application/json')
        if p == '/api/gallery/albums': return self.send(200, json.dumps(ALBUMS), 'application/json')
        if p == '/api/fs/get': return self.send(200, _png(sum(map(ord, u.query)) % 7), 'image/png')
        if p == '/api/fs' and 'Holiday' in urllib.parse.unquote(u.query):
            return self.send(200, json.dumps({"path": "/mnt/usb0/Photos/Holiday 2026", "items": [{"name": "p%d.png" % k, "path": "/mnt/usb0/Photos/Holiday 2026/p%d.png" % k, "dir": False, "size": 1800000 + k} for k in range(4)]}), 'application/json')
        if p == '/api/shopcat': return self.send(200, json.dumps(SHOP), 'application/json')
        if p == '/__cmds': return self.send(200, json.dumps(CMDS), 'application/json')
        if p in DATA: return self.send(200, json.dumps(DATA[p]), 'application/json')
        return self.send(200, '{"ok":true}', 'application/json')
    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0); body = self.rfile.read(n).decode()
        CMDS.append(self.path + ' ' + urllib.parse.unquote_plus(body))
        return self.send(200, '{"ok":true}', 'application/json')
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 8765), H)
srv.serve_forever()
