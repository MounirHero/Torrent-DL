#!/usr/bin/env python3
"""File server for the screenshots: invented downloads with real sizes and speeds, so the REAL service (host build)
has real work to show. Each path has a size, a name sent as Content-Disposition, a first part sent at once (how far the
download already is when the picture is taken) and the speed after that. Range is honoured."""
import socketserver, sys, time, http.server

MB = 1 << 20
FILES = {   # path: (name, size, first part at once, bytes per second after it)
    '/get/orbit-os-12':   ('Orbit OS 12 Desktop.iso',     int(1.42 * 1024 * MB), 488 * MB, int(3.9 * MB)),
    '/dl/photo-studio':   ('Photo Studio 8 Setup.exe',    700 * MB,              427 * MB, int(2.6 * MB)),
    '/pub/trail-4k':      ('Mountain Trail 4K.mkv',       int(4.2 * 1024 * MB),  905 * MB, int(5.0 * MB)),
    '/get/quest-ost':     ('Pixel Quest Soundtrack.flac', 38 * MB,               38 * MB,  10 * MB),
}
BLOCK = bytes(256 * 1024)

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_HEAD(self): self.serve(False)
    def do_GET(self): self.serve(True)
    def serve(self, body):
        f = FILES.get(self.path.split('?')[0])
        if not f:
            self.send_response(404); self.send_header('Content-Length', '0'); self.end_headers(); return
        name, size, burst, rate = f
        start, end = 0, size - 1
        rng = self.headers.get('Range')
        if rng and rng.startswith('bytes='):
            a, _, b = rng[6:].partition('-')
            start = int(a) if a else 0
            end = int(b) if b else size - 1
        self.send_response(206 if rng else 200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Disposition', 'attachment; filename="%s"' % name)
        self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Length', str(end - start + 1))
        if rng: self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, end, size))
        self.send_header('Connection', 'close')
        self.end_headers()
        if not body: return
        off = start
        try:
            while off <= end:
                fast = off < burst
                n = min(len(BLOCK) if fast else max(16384, rate // 25), end - off + 1, (burst - off) if fast else 1 << 30)
                self.wfile.write(BLOCK[:n]); off += n
                if not fast:
                    self.wfile.flush(); time.sleep(n / rate)
        except OSError:
            pass
        self.close_connection = True

class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

S(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 80), H).serve_forever()
