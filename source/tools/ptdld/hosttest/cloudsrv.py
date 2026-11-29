#!/usr/bin/env python3
"""Pretend cloud accounts for the PC tests: Real-Debrid (device-code sign-in), AllDebrid (PIN sign-in), TorBox and
Premiumize (API keys), each under its own path (/rd, /ad, /tb, /pm), answering the calls ptdld_cloud.c makes with the
shapes the services document. A torrent sent to one "downloads" in the cloud over CLOUD_SECS seconds, then its files are
real direct links served here (/files/...), with Range, at a set speed. The service is pointed here with
PTDL_CLOUD_RD=http://127.0.0.1:<port>/rd (and _AD, _TB, _PM).
    cloudsrv.py <port> [cloud seconds] [bytes per second for the files]
Test hooks: GET /approve/rd and /approve/ad approve the pending sign-in (as the user would on their phone)."""
import json, re, sys, time, threading, http.server, socketserver, urllib.parse

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8097
CLOUD_SECS = float(sys.argv[2]) if len(sys.argv) > 2 else 20
RATE = int(sys.argv[3]) if len(sys.argv) > 3 else 6 * 1024 * 1024
BASE = 'http://127.0.0.1:%d' % PORT
MB = 1 << 20
state = {'rd_ok': False, 'ad_ok': False, 'rd_polls': 0}
lock = threading.Lock()
torrents = {}   # id -> dict(name, files [(path,size)], t0, prov, hash)
seq = [100]
CACHED = set()  # info hashes the clouds "already have"
SEARCH = [('Open Water (2026) 2160p WEB-DL', 18 * 1024 * MB, 1840, 212), ('Open Water (2026) 1080p WEB', 4800 * MB, 3120, 410),
          ('Open Water (2026) 720p', 1900 * MB, 820, 96), ('Open Water Extended Cut (2026) 1080p', 5200 * MB, 402, 61),
          ('Open Water (2026) 1080p HEVC', 2600 * MB, 1210, 150), ('Open Water OST (FLAC)', 640 * MB, 88, 9)]
for _i in (1, 4): CACHED.add('%040x' % (0xabc000 + _i))

def files_for(name):
    if 'Season' in name or 'S01' in name:
        return [('%s/%s E%02d.mkv' % (name, name.split(' Season')[0], i), (380 + i * 7) * MB) for i in range(1, 7)]
    return [('%s/%s.mkv' % (name, name), 2100 * MB), ('%s/Subs/English.srt' % name, 90 * 1024)]

for _id, _n, _f in (('RDX1', 'Open Water (2026) 2160p', [('Open Water (2026) 2160p/Open Water (2026) 2160p.mkv', 18 * 1024 * MB), ('Open Water (2026) 2160p/Subs/English.srt', 96 * 1024), ('Open Water (2026) 2160p/Subs/Italiano.srt', 98 * 1024)]),
                    ('RDX2', 'Harbour Lights Season 1', None), ('RDX4', 'Orbit OS 12 Desktop.iso', [('Orbit OS 12 Desktop.iso', 1455 * MB)])):
    torrents[_id] = {'name': _n, 'files': _f or files_for(_n), 't0': 0, 'prov': 'rd', 'hash': 'e' * 40, 'cached': True}

def progress(t):
    return 1.0 if t.get('cached') else min(1.0, (time.time() - t['t0']) / CLOUD_SECS)

def new_torrent(prov, magnet):
    m = re.search(r'btih:([0-9a-fA-F]{40})', magnet)
    h = m.group(1).lower() if m else 'f' * 40
    dn = urllib.parse.parse_qs(magnet.split('?', 1)[1]).get('dn', ['Torrent'])[0] if '?' in magnet else 'Torrent'
    with lock:
        seq[0] += 1
        tid = 'T%d' % seq[0]
        # the scene's picture: a season already 46% done in the cloud
        t0 = time.time() - (0.46 * CLOUD_SECS if 'Season' in dn and CLOUD_SECS > 60 else 0)
        torrents[tid] = {'name': dn, 'files': files_for(dn), 't0': t0, 'prov': prov, 'hash': h, 'cached': h in CACHED}
    return tid, torrents[tid]

def flink(path, size):
    return '%s/files/%s?size=%d' % (BASE, urllib.parse.quote(path.split('/')[-1]), size)

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def send_json(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code); self.send_header('Content-Type', 'application/json'); self.send_header('Content-Length', str(len(b)))
        self.send_header('Connection', 'close'); self.end_headers(); self.wfile.write(b)
    def body(self):
        n = int(self.headers.get('Content-Length') or 0)
        raw = self.rfile.read(n) if n else b''
        ct = self.headers.get('Content-Type') or ''
        if 'multipart' in ct:
            out = {}
            for part in raw.split(b'--'):
                m = re.search(rb'name="([^"]+)"\r\n\r\n(.*)\r\n$', part, re.S)
                if m: out[m.group(1).decode()] = [m.group(2).decode('utf-8', 'replace')]
            return out
        if 'json' in ct:
            try: return json.loads(raw or b'{}')
            except Exception: return {}
        return urllib.parse.parse_qs(raw.decode('utf-8', 'replace'))
    def auth(self):
        a = self.headers.get('Authorization') or ''
        return a[7:] if a.startswith('Bearer ') else ''
    def do_GET(self): self.route('GET')
    def do_POST(self): self.route('POST')
    def do_HEAD(self): self.route('HEAD')
    def route(self, method):
        u = urllib.parse.urlparse(self.path); q = urllib.parse.parse_qs(u.query); p = u.path
        if p.startswith('/files/'): return self.serve_file(q, method != 'HEAD')
        if p == '/approve/rd': state['rd_ok'] = True; return self.send_json({'ok': 1})
        if p == '/approve/ad': state['ad_ok'] = True; return self.send_json({'ok': 1})
        if p.startswith('/cached/'): CACHED.add(p[8:].lower()); return self.send_json({'ok': 1})
        if '/hoster.example/' in p:   # a hoster's page: only a cloud account turns it into the file
            html = b'<html><body>Free download: wait 60 seconds, then solve the captcha</body></html>'
            self.send_response(200); self.send_header('Content-Type', 'text/html'); self.send_header('Content-Length', str(len(html)))
            self.send_header('Connection', 'close'); self.end_headers()
            if method != 'HEAD': self.wfile.write(html)
            return
        if p == '/search':   # a Torznab-style source (JSON results) for the search page
            res = []
            for i, (t, sz, se, pe) in enumerate(SEARCH):
                h = '%040x' % (0xabc000 + i)
                res.append({'Title': t, 'MagnetUri': 'magnet:?xt=urn:btih:%s&dn=%s' % (h, urllib.parse.quote(t)), 'Size': sz, 'Seeders': se, 'Peers': pe})
            return self.send_json({'Results': res})
        b = self.body() if method == 'POST' else {}
        g = lambda k: (b.get(k) or q.get(k) or [''])[0] if isinstance(b, dict) else ''
        # ---------------- Real-Debrid
        if p == '/rd/oauth/v2/device/code':
            return self.send_json({'device_code': 'DEVRD1', 'user_code': 'K7Q4PT', 'interval': 2, 'expires_in': 600,
                                   'verification_url': 'https://real-debrid.com/device', 'direct_verification_url': 'https://real-debrid.com/device?code=K7Q4PT'})
        if p == '/rd/oauth/v2/device/credentials':
            if state['rd_ok']: return self.send_json({'client_id': 'CID9', 'client_secret': 'SEC9'})
            return self.send_json({'error': 'authorization_pending'}, 403)
        if p == '/rd/oauth/v2/token':
            return self.send_json({'access_token': 'rdtoken', 'refresh_token': 'rdrefresh', 'expires_in': 86400, 'token_type': 'Bearer'})
        if p.startswith('/rd/rest/1.0/'):
            if self.auth() != 'rdtoken': return self.send_json({'error': 'bad_token'}, 401)
            r = p[len('/rd/rest/1.0/'):]
            if r == 'user': return self.send_json({'username': 'marco_ps5', 'premium': 212 * 86400 + 3600, 'type': 'premium', 'expiration': '2027-06-28T10:00:00.000Z'})
            if r == 'torrents/addMagnet':
                if 'REFUSE' in g('magnet'): return self.send_json({'error': 'infringing_file', 'error_code': 35}, 451)
                tid, _ = new_torrent('rd', g('magnet')); return self.send_json({'id': tid, 'uri': BASE + '/rd/' + tid}, 201)
            if r.startswith('torrents/selectFiles/'):
                self.send_response(204); self.send_header('Content-Length', '0'); self.end_headers(); return
            if r.startswith('torrents/info/'):
                t = torrents.get(r.split('/')[-1])
                if not t: return self.send_json({'error': 'unknown_ressource'}, 404)
                pr = progress(t); tot = sum(s for _, s in t['files'])
                st = 'downloaded' if pr >= 1 else 'downloading'
                return self.send_json({'id': r.split('/')[-1], 'filename': t['name'], 'bytes': tot, 'progress': int(pr * 100), 'status': st,
                                       'speed': 0 if pr >= 1 else 48 * MB + 300 * 1024, 'seeders': 37,
                                       'files': [{'id': i + 1, 'path': '/' + f, 'bytes': s, 'selected': 1} for i, (f, s) in enumerate(t['files'])],
                                       'links': ['https://real-debrid.com/d/%s-%d' % (r.split('/')[-1], i) for i in range(len(t['files']))] if pr >= 1 else []})
            if r == 'unrestrict/link':
                link = g('link'); m = re.search(r'/d/(\w+)-(\d+)$', link)
                if m and m.group(1) in torrents:
                    f, s = torrents[m.group(1)]['files'][int(m.group(2))]
                    return self.send_json({'download': flink(f, s), 'filename': f.split('/')[-1], 'filesize': s})
                if 'hoster.example' in link: return self.send_json({'download': flink('Unlocked Archive.zip', 64 * MB), 'filename': 'Unlocked Archive.zip', 'filesize': 64 * MB})
                return self.send_json({'error': 'hoster_unsupported'}, 503)
            if r.startswith('torrents'):
                return self.send_json([{'id': 'RDX1', 'filename': 'Open Water (2026) 2160p', 'bytes': 18 * 1024 * MB, 'progress': 100, 'status': 'downloaded'},
                                       {'id': 'RDX2', 'filename': 'Harbour Lights Season 1', 'bytes': 2400 * MB, 'progress': 100, 'status': 'downloaded'},
                                       {'id': 'RDX3', 'filename': 'Paper Sails OST (FLAC)', 'bytes': 612 * MB, 'progress': 64, 'status': 'downloading'},
                                       {'id': 'RDX4', 'filename': 'Orbit OS 12 Desktop.iso', 'bytes': 1455 * MB, 'progress': 100, 'status': 'downloaded'}])
        # ---------------- AllDebrid
        if p == '/ad/v4.1/pin/get':
            return self.send_json({'status': 'success', 'data': {'pin': 'WX4K', 'check': 'CHK1', 'expires_in': 600,
                                   'user_url': 'https://alldebrid.com/pin/?pin=WX4K', 'base_url': 'https://alldebrid.com/pin/'}})
        if p == '/ad/v4/pin/check':
            return self.send_json({'status': 'success', 'data': {'activated': state['ad_ok'], 'apikey': 'adkey' if state['ad_ok'] else ''}})
        if p == '/ad/v4/user':
            if self.auth() != 'adkey': return self.send_json({'status': 'error', 'error': {'code': 'AUTH_BAD_APIKEY', 'message': 'bad key'}})
            return self.send_json({'status': 'success', 'data': {'user': {'username': 'marco', 'isPremium': True, 'premiumUntil': int(time.time()) + 40 * 86400}}})
        # ---------------- TorBox
        if p.startswith('/tb/'):
            r = p[4:]
            if self.auth() != 'tbkey' and not (r == 'torrents/requestdl' and q.get('token', [''])[0] == 'tbkey'):
                return self.send_json({'success': False, 'detail': 'Invalid API key', 'error': 'BAD_TOKEN'}, 403)
            if r == 'user/me': return self.send_json({'success': True, 'data': {'email': 'marco@example.com', 'plan': 2, 'premium_expires_at': '2027-02-14T00:00:00Z'}})
            if r == 'torrents/checkcached':
                hs = [h.lower() for h in (q.get('hash', [''])[0]).split(',') if h]
                return self.send_json({'success': True, 'data': {h: {'name': 'cached', 'size': 1, 'hash': h} for h in hs if h in CACHED}})
            if r == 'torrents/createtorrent':
                tid, t = new_torrent('tb', g('magnet')); return self.send_json({'success': True, 'data': {'torrent_id': int(tid[1:]), 'hash': t['hash'], 'name': t['name']}})
            if r == 'torrents/mylist':
                if 'id' in q:
                    t = torrents.get('T' + q['id'][0])
                    if not t: return self.send_json({'success': False, 'detail': 'not found'}, 404)
                    pr = progress(t)
                    return self.send_json({'success': True, 'data': {'id': int(q['id'][0]), 'name': t['name'], 'size': sum(s for _, s in t['files']), 'progress': pr,
                        'download_speed': 0 if pr >= 1 else 61 * MB, 'download_state': 'completed' if pr >= 1 else 'downloading',
                        'download_finished': pr >= 1, 'download_present': pr >= 1, 'files': [{'id': i, 'name': f, 'size': s} for i, (f, s) in enumerate(t['files'])]}})
                return self.send_json({'success': True, 'data': []})
            if r == 'torrents/requestdl':
                t = torrents.get('T' + q.get('torrent_id', [''])[0]); i = int(q.get('file_id', ['0'])[0])
                if not t: return self.send_json({'success': False}, 404)
                f, s = t['files'][i]; return self.send_json({'success': True, 'data': flink(f, s)})
        # ---------------- Premiumize
        if p.startswith('/pm/'):
            r = p[4:]
            if self.auth() != 'pmkey': return self.send_json({'status': 'error', 'message': 'Not logged in.'})
            if r == 'account/info': return self.send_json({'status': 'success', 'customer_id': 4417002, 'premium_until': int(time.time()) + 90 * 86400})
            if r == 'cache/check':
                items = [v.lower() for v in q.get('items[]', [])]
                return self.send_json({'status': 'success', 'response': [h in CACHED for h in items]})
        self.send_json({'error': 'not here', 'path': p}, 404)
    def serve_file(self, q, body):
        size = int(q.get('size', ['1048576'])[0]); start, end = 0, size - 1
        rng = self.headers.get('Range')
        if rng and rng.startswith('bytes='):
            a, _, b2 = rng[6:].partition('-'); start = int(a) if a else 0; end = int(b2) if b2 else size - 1
        self.send_response(206 if rng else 200)
        self.send_header('Content-Type', 'application/octet-stream'); self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Length', str(end - start + 1))
        if rng: self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, end, size))
        self.send_header('Connection', 'close'); self.end_headers()
        if not body: return
        blk = bytes(64 * 1024); off = start
        try:
            while off <= end:
                n = min(len(blk), end - off + 1); self.wfile.write(blk[:n]); off += n
                time.sleep(n / RATE)
        except OSError: pass

class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True; allow_reuse_address = True
S(('127.0.0.1', PORT), H).serve_forever()
