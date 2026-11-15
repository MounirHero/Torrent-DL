#!/usr/bin/env python3
"""Throttled HTTP file server for the service tests: /<bytes>/<name> serves <bytes> of data whose every byte is a
function of its offset (so a resumed file can be checked), with Range support, at RATE bytes per second per connection.
Every request is logged with its Range: what the service asked for after a restart is the evidence."""
import hashlib, os, socketserver, sys, time, http.server, urllib.parse

RATE = int(sys.argv[2]) if len(sys.argv) > 2 else 300_000
LOG = open(os.path.join(os.environ.get('HT_WORK', '.'), 'srv.log'), 'a', buffering=1)

def chunk(off, n):
    # byte at offset i = (i * 131 + (i >> 8) * 17) & 0xff, built in blocks
    out = bytearray(n)
    for k in range(n):
        i = off + k
        out[k] = (i * 131 + (i >> 8) * 17) & 0xFF
    return bytes(out)

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_HEAD(self): self.serve(False)
    def do_GET(self): self.serve(True)
    def serve(self, body):
        seg = urllib.parse.urlparse(self.path).path.strip('/').split('/')   # /<size>/<name>
        size = int(seg[0]) if seg and seg[0].isdigit() else 4000000
        start, end = 0, size - 1
        rng = self.headers.get('Range')
        if rng and rng.startswith('bytes='):
            a, _, b = rng[6:].partition('-')
            start = int(a) if a else 0
            end = int(b) if b else size - 1
        LOG.write('%s %s %s range=%s\n' % (time.strftime('%H:%M:%S'), self.command, self.path, rng))
        if start >= size:
            self.send_response(416); self.send_header('Content-Range', 'bytes */%d' % size); self.send_header('Content-Length', '0'); self.end_headers(); return
        self.send_response(206 if rng else 200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Length', str(end - start + 1))
        if rng: self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, end, size))
        self.send_header('Connection', 'close')
        self.end_headers()
        if not body: return
        off, step = start, max(4096, RATE // 20)
        try:
            while off <= end:
                n = min(step, end - off + 1)
                self.wfile.write(chunk(off, n)); self.wfile.flush()
                off += n
                time.sleep(n / RATE)
        except OSError:
            LOG.write('%s closed by the client at %d of %d (%s)\n' % (time.strftime('%H:%M:%S'), off, size, self.path))
        self.close_connection = True

class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'sha':   # srv.py sha <size>: the hash a complete file must have
        print(hashlib.sha256(chunk(0, int(sys.argv[2]))).hexdigest()); sys.exit(0)
    S(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 8099), H).serve_forever()
