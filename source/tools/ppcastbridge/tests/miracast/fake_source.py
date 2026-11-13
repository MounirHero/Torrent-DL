#!/usr/bin/env python3
# A fake Miracast source (mDNS query, MS-MICE SOURCE_READY, Wi-Fi Display RTSP M1-M16, RTP/MPEG-TS with H.264 + LPCM)
# and a fake PS Play (state on :2159, video :2158, audio :2160), against the receiver running on this host.
# Usage: fake_source.py <annex-b .h264>   (run_test.sh builds the receiver, makes the H.264 and runs this)
import os, socket, struct, sys, threading, time, math, zlib

H264 = sys.argv[1] if len(sys.argv) > 1 else '/tmp/mc_test.h264'
RX = '127.0.0.1'
done = threading.Event()
fails = []
def log(*a): print('[test]', *a, flush=True)
def check(cond, what):
    log(('OK   ' if cond else 'FAIL ') + what)
    if not cond: fails.append(what)

# ------------------------------------------------------------------ fake PS Play
state_lines, video, audio = [], bytearray(), bytearray()
def collect(port, buf):
    s = socket.create_connection(('127.0.0.1', port)); s.settimeout(0.5)
    while not done.is_set():
        try: b = s.recv(65536)
        except socket.timeout: continue
        if not b: break
        buf.extend(b)
    s.close()
def pp_state():
    ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(('127.0.0.1', 2159)); ls.listen(4); ls.settimeout(0.5)
    while not done.is_set():
        try: c, _ = ls.accept()
        except socket.timeout: continue
        data = b''
        while True:
            b = c.recv(1024)
            if not b: break
            data += b
        c.close()
        for ln in data.decode().splitlines():
            state_lines.append(ln); log('PS Play state:', ln)
            if ln.startswith('CODEC'):
                threading.Thread(target=collect, args=(2158, video), daemon=True).start()
                threading.Thread(target=collect, args=(2160, audio), daemon=True).start()
    ls.close()
threading.Thread(target=pp_state, daemon=True).start()
time.sleep(0.3)

# ------------------------------------------------------------------ 1. mDNS: who answers _display._tcp?
def mdns_query():
    q = struct.pack('>HHHHHH', 0, 0, 1, 0, 0, 0)
    for l in (b'_display', b'_tcp', b'local'): q += bytes([len(l)]) + l
    q += b'\x00' + struct.pack('>HH', 12, 1)   # PTR IN
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
    s.bind(('', 0)); s.settimeout(0.5)
    end = time.time() + 4
    s.sendto(q, ('224.0.0.251', 5353))
    while time.time() < end:
        try: d, a = s.recvfrom(4096)
        except socket.timeout: s.sendto(q, ('224.0.0.251', 5353)); continue
        if b'PS5 (PS Play)' in d and b'container_id=' in d: return d
    return None
ans = mdns_query()
check(ans is not None, 'mDNS: "PS5 (PS Play)._display._tcp" answers a PTR query')
if ans:
    check(struct.pack('>H', 7250) in ans, 'mDNS: the SRV points at port 7250')
    check(b'container_id={' in ans, 'mDNS: TXT container_id={GUID}')

# ------------------------------------------------------------------ 2. MS-MICE + RTSP
def mice_msg(cmd, tlvs):
    body = b''.join(struct.pack('>BH', t, len(v)) + v for t, v in tlvs)
    return struct.pack('>HBB', 4 + len(body), 1, cmd) + body
rtsp_ls = socket.socket(); rtsp_ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
rtsp_ls.bind(('127.0.0.1', 7236)); rtsp_ls.listen(1); rtsp_ls.settimeout(5)
mice = socket.create_connection((RX, 7250))
mice.sendall(mice_msg(0x01, [(0x00, 'Telefono di prova'.encode('utf-16-le')), (0x02, struct.pack('>H', 7236)), (0x03, os.urandom(16))]))
rs, _ = rtsp_ls.accept()
check(True, 'MS-MICE: after SOURCE_READY the receiver connected to our RTSP port')

class Rtsp:
    def __init__(self, s): self.s, self.buf, self.lock = s, b'', threading.Lock()
    def read(self, timeout=5):
        self.s.settimeout(timeout)
        while b'\r\n\r\n' not in self.buf:
            b = self.s.recv(4096)
            if not b: raise EOFError
            self.buf += b
        head, rest = self.buf.split(b'\r\n\r\n', 1)
        lines = head.decode().split('\r\n')
        hdrs = {k.strip().lower(): v.strip() for k, v in (l.split(':', 1) for l in lines[1:])}
        n = int(hdrs.get('content-length', 0))
        while len(rest) < n: rest += self.s.recv(4096)
        body, self.buf = rest[:n], rest[n:]
        return lines[0], hdrs, body.decode()
    def send(self, txt):
        with self.lock: self.s.sendall(txt.encode())
r = Rtsp(rs)
cseq = [0]
def req(method, url, extra='', body=None):
    cseq[0] += 1
    m = f'{method} {url} RTSP/1.0\r\nCSeq: {cseq[0]}\r\n{extra}'
    m += f'Content-Type: text/parameters\r\nContent-Length: {len(body)}\r\n\r\n{body}' if body is not None else '\r\n'
    r.send(m)
def ok(h, extra=''): r.send(f"RTSP/1.0 200 OK\r\nCSeq: {h['cseq']}\r\n{extra}\r\n")

req('OPTIONS', '*', 'Require: org.wfa.wfd1.0\r\n')                                  # M1
line, h, b = r.read(); check(line.startswith('RTSP/1.0 200') and 'org.wfa.wfd1.0' in h.get('public', ''), 'M1 answered (Public: org.wfa.wfd1.0)')
line, h, b = r.read(); check(line.startswith('OPTIONS *') and h.get('require') == 'org.wfa.wfd1.0', 'M2 OPTIONS from the receiver')
ok(h, 'Public: org.wfa.wfd1.0, SETUP, TEARDOWN, PLAY, PAUSE, GET_PARAMETER, SET_PARAMETER\r\n')
params = ['wfd_video_formats', 'wfd_audio_codecs', 'wfd_client_rtp_ports', 'wfd_content_protection', 'wfd_uibc_capability', 'microsoft_cursor']
req('GET_PARAMETER', 'rtsp://localhost/wfd1.0', '', '\r\n'.join(params) + '\r\n')     # M3
line, h, b = r.read()
check(line.startswith('RTSP/1.0 200') and all(p + ':' in b for p in params), 'M3: every asked parameter answered')
check('LPCM 00000002 00' in b and '000001E1' in b and 'unicast 19000' in b, 'M3: H.264 to 1080p60, LPCM 48 kHz, RTP port 19000')
log('M3 body:\n' + b.strip())
m4 = ('wfd_video_formats: 00 00 01 10 00000020 00000000 00000000 00 0000 0000 00 none none\r\n'
      'wfd_audio_codecs: LPCM 00000002 00\r\n'
      'wfd_presentation_URL: rtsp://127.0.0.1/wfd1.0/streamid=0 none\r\n'
      'wfd_client_rtp_ports: RTP/AVP/UDP;unicast 19000 0 mode=play\r\n')
req('SET_PARAMETER', 'rtsp://localhost/wfd1.0', '', m4)                                # M4
line, h, b = r.read(); check(line.startswith('RTSP/1.0 200'), 'M4 accepted (1280x720p30)')
req('SET_PARAMETER', 'rtsp://localhost/wfd1.0', '', 'wfd_trigger_method: SETUP\r\n')  # M5
line, h, b = r.read(); check(line.startswith('RTSP/1.0 200'), 'M5 (trigger SETUP) accepted')
line, h, b = r.read()                                                                   # M6
check(line.startswith('SETUP rtsp://127.0.0.1/wfd1.0/streamid=0') and 'client_port=19000' in h.get('transport', ''), 'M6 SETUP with client_port=19000')
ok(h, 'Session: 6B8B4567;timeout=30\r\nTransport: RTP/AVP/UDP;unicast;client_port=19000;server_port=5000\r\n')
line, h, b = r.read()                                                                   # M7
check(line.startswith('PLAY') and h.get('session') == '6B8B4567', 'M7 PLAY with the session id')
ok(h, 'Session: 6B8B4567\r\n')

# from here the receiver may send requests (the key frame request): answer them in a thread
idr_requests = []
def rtsp_reader():
    while not done.is_set():
        try: line, h, b = r.read(timeout=0.5)
        except socket.timeout: continue
        except (EOFError, OSError): return
        if line.startswith('RTSP/1.0'): continue
        if 'wfd_idr_request' in b: idr_requests.append(time.time())
        if line.startswith('TEARDOWN'): teardown_seen.set()
        ok(h)
teardown_seen = threading.Event()
threading.Thread(target=rtsp_reader, daemon=True).start()

# ------------------------------------------------------------------ 3. media: RTP (PT 33) with MPEG-TS, H.264 + LPCM
def nals(es):
    i, out = 0, []
    starts = []
    while True:
        j = es.find(b'\x00\x00\x01', i)
        if j < 0: break
        k = j - 1 if j > 0 and es[j - 1] == 0 else j
        starts.append((k, j + 3)); i = j + 3
    for n, (k, s) in enumerate(starts):
        e = starts[n + 1][0] if n + 1 < len(starts) else len(es)
        out.append((es[s] & 0x1f, es[k:e]))
    return out
def access_units(es):
    aus, cur, has_slice = [], b'', False
    for t, raw in nals(es):
        if t in (1, 5):
            if has_slice: aus.append(cur); cur, has_slice = b'', False
            has_slice = True
        elif has_slice and t in (7, 8, 9, 6):
            aus.append(cur); cur, has_slice = b'', False
        cur += raw
    if cur: aus.append(cur)
    return aus
es = open(H264, 'rb').read()
aus = access_units(es)
idr = [i for i, a in enumerate(aus) if any(t == 5 for t, _ in nals(a))]
log(f'{len(aus)} access units, key frames at {idr}')

def crc32_mpeg(d):
    c = 0xffffffff
    for x in d:
        c ^= x << 24
        for _ in range(8): c = ((c << 1) ^ 0x04c11db7) & 0xffffffff if c & 0x80000000 else (c << 1) & 0xffffffff
    return c
cc = {}
def ts(pid, payload, pusi):
    out, first = [], True
    while payload or first:
        c = cc.get(pid, 0); cc[pid] = (c + 1) & 15
        chunk = payload[:184]
        if len(chunk) < 184:
            st = 184 - len(chunk) - 1
            af = bytes([st]) + (bytes([0]) + b'\xff' * (st - 1) if st > 0 else b'')
            hdr = struct.pack('>BHB', 0x47, (0x4000 if pusi and first else 0) | pid, 0x30 | c)
            out.append(hdr + af + chunk)
        else:
            out.append(struct.pack('>BHB', 0x47, (0x4000 if pusi and first else 0) | pid, 0x10 | c) + chunk)
        payload, first = payload[len(chunk):], False
    return out
def section(tid, ext, body):
    sec = struct.pack('>BHHBBB', tid, 0xb000 | (len(body) + 9), ext, 0xc1, 0, 0) + body
    return b'\x00' + sec + struct.pack('>I', crc32_mpeg(sec))
PAT = section(0, 1, struct.pack('>HH', 1, 0xe100))
PMT = section(2, 1, struct.pack('>HH', 0xe000 | 0x1011, 0xf000) + struct.pack('>BHH', 0x1b, 0xe000 | 0x1011, 0xf000) + struct.pack('>BHH', 0x83, 0xe000 | 0x1100, 0xf000))
def pts_bytes(p): return bytes([0x21 | ((p >> 29) & 0x0e), (p >> 22) & 0xff, 0x01 | ((p >> 14) & 0xfe), (p >> 7) & 0xff, 0x01 | ((p << 1) & 0xfe)])
def pes(sid, data, pts, bounded):
    hdr = bytes([0x80, 0x80, 5]) + pts_bytes(pts)
    ln = len(hdr) + len(data)
    return b'\x00\x00\x01' + bytes([sid]) + struct.pack('>H', ln if bounded and ln < 65536 else 0) + hdr + data
# 1/30 s of a 440 Hz / 660 Hz stereo tone, 48 kHz, big-endian (Wi-Fi Display LPCM) + its private header
pcm_be_all, pcm_le_all = bytearray(), bytearray()
def tone(frame):
    out = bytearray()
    for i in range(1600):
        n = frame * 1600 + i
        l = int(12000 * math.sin(2 * math.pi * 440 * n / 48000)); rr = int(12000 * math.sin(2 * math.pi * 660 * n / 48000))
        out += struct.pack('>hh', l, rr)
    return bytes(out)
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
seq = [0]
def rtp_send(pkts, ts90):
    for i in range(0, len(pkts), 7):
        body = b''.join(pkts[i:i + 7])
        udp.sendto(struct.pack('>BBHII', 0x80, 33, seq[0] & 0xffff, ts90 & 0xffffffff, 0x1234) + body, (RX, 19000))
        seq[0] += 1
t0 = time.time()
for f, au in enumerate(aus):
    p90 = 90000 + f * 3000
    pk = []
    if f % 10 == 0: pk += ts(0, PAT, True) + ts(0x100, PMT, True)
    pk += ts(0x1011, pes(0xe0, au, p90, False), True)
    a = tone(f)
    pcm_be_all += a; pcm_le_all += b''.join(a[i + 1:i + 2] + a[i:i + 1] for i in range(0, len(a), 2))
    pk += ts(0x1100, pes(0xbd, bytes([0xa0, 0x06, 0x00, 0x09]) + a, p90, True), True)
    rtp_send(pk, p90)
    if f == 40: req('GET_PARAMETER', 'rtsp://localhost/wfd1.0', 'Session: 6B8B4567\r\n')   # M16 keep-alive
    time.sleep(max(0, t0 + (f + 1) / 30 - time.time()))
time.sleep(0.5)
req('SET_PARAMETER', 'rtsp://localhost/wfd1.0', 'Session: 6B8B4567\r\n', 'wfd_trigger_method: TEARDOWN\r\n')
teardown_seen.wait(5)
time.sleep(1.5)
done.set()

# ------------------------------------------------------------------ 4. what PS Play got
check(teardown_seen.is_set(), 'TEARDOWN trigger -> TEARDOWN request from the receiver')
check(any(l == 'CONNECTING Telefono di prova' for l in state_lines), 'state: CONNECTING with the source\'s UTF-16 name')
check(any(l == 'CONNECTED Telefono di prova' for l in state_lines), 'state: CONNECTED')
check(any(l == 'CODEC h264 1280x720' for l in state_lines), 'state: CODEC h264 1280x720 (from M4)')
check(state_lines and state_lines[-1] == 'BYE', 'state: BYE at the end')
check(len(idr_requests) >= 1, f'key frame requested when the player connected ({len(idr_requests)} request(s))')
v = bytes(video)
start = None
for k in idr:   # the player's stream must be the source's, from one key frame on
    tail = b''.join(aus[k:])
    if v and tail.startswith(v[:len(tail)]) and len(v) <= len(tail): start = k; break
check(start is not None, f'video: identical to the source from key frame {start} ({len(v)} bytes)')
if start is not None:
    whole = b''.join(aus[start:-1])
    check(len(v) >= len(whole), 'video: every frame up to the last one arrived (the last waits for the next PES)')
    check(v[:5] == b'\x00\x00\x00\x01\x67' or v[:4] == b'\x00\x00\x01\x67', 'video: starts with the SPS')
aa = bytes(audio)
check(len(aa) > 48000 * 4 and aa[:4096] in pcm_le_all and pcm_le_all.find(aa) >= 0, f'audio: {len(aa) / 192000:.2f} s of PCM, byte-exact s16le')
print('\nRESULT:', 'ALL OK' if not fails else f'{len(fails)} FAILED: ' + '; '.join(fails), flush=True)
sys.exit(1 if fails else 0)
