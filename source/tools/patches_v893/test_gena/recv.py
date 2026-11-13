import http.server, sys, threading
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self,*a): pass
    def do_NOTIFY(self):
        n=int(self.headers.get('Content-Length') or 0); body=self.rfile.read(n).decode()
        import re, html
        lc=re.search(r'<LastChange>(.*?)</LastChange>', body); x=html.unescape(lc.group(1)) if lc else body
        vals=re.findall(r'<(TransportState|AVTransportURI|Volume|Mute)[^>]* val="([^"]*)"', x)
        print(f"NOTIFY {self.path} SEQ={self.headers['SEQ']} NT={self.headers['NT']} -> {vals or 'ConnectionManager props'}", flush=True)
        self.send_response(200); self.end_headers()
http.server.ThreadingHTTPServer(('127.0.0.1', 18999), H).serve_forever()
