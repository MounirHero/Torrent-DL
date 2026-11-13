import socket, struct, sys, time, re
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
udp_port=int(open('/tmp/cast/udpport.txt').read())
key=bytes.fromhex("000102030405060708090a0b0c0d0e0f"); ivm=bytes.fromhex("a0a1a2a3a4a5a6a7a8a9aaabacadaeaf")
data=open('/tmp/cast/ab.h264','rb').read()
# split into AVC frames: this test stream is annexb=0? ffmpeg -f h264 is annex-b. Convert to length-prefixed per "frame"
# Simpler: split on access-unit boundaries by start codes -> group NALs into frames (new frame when we see a VCL slice after one)
import re as _re
nals=[]; idx=[m.start() for m in _re.finditer(b'\x00\x00\x01', data)]
for i,s in enumerate(idx):
    st=s-1 if s>0 and data[s-1]==0 else s
    en=(idx[i+1]-1 if i+1<len(idx) and data[idx[i+1]-1]==0 else idx[i+1]) if i+1<len(idx) else len(data)
    nals.append(data[st:en])
frames=[]; cur=[]; 
for n in nals:
    sc=4 if n[:4]==b'\x00\x00\x00\x01' else 3
    t=n[sc]&0x1f
    if t in (1,5) and cur and any((c[4 if c[:4]==b'\x00\x00\x00\x01' else 3]&0x1f) in (1,5) for c in cur):
        frames.append(cur); cur=[]
    cur.append(n)
if cur: frames.append(cur)
# each frame -> length-prefixed NALs (strip start codes), then AES-CTR with frame_id, then RTP-fragment at 1100 bytes
s=socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
total_frames=len(frames); sent_frames=0
for fid,fr in enumerate(frames):
    payload=b''
    for n in fr:
        sc=4 if n[:4]==b'\x00\x00\x00\x01' else 3
        body=n[sc:]
        payload+=struct.pack(">I",len(body))+body
    ivb=bytearray(ivm); ivb[11]^=(fid>>24)&0xff; ivb[12]^=(fid>>16)&0xff; ivb[13]^=(fid>>8)&0xff; ivb[14]^=fid&0xff
    enc=Cipher(algorithms.AES(key),modes.CTR(bytes(ivb))).encryptor()
    ct=enc.update(payload)+enc.finalize()
    # fragment
    frag=1100; parts=[ct[i:i+frag] for i in range(0,len(ct),frag)] or [b'']
    maxpkt=len(parts)-1
    for pid,part in enumerate(parts):
        rtp=bytearray(12); rtp[0]=0x80; rtp[1]=96; 
        rtp[2:4]=struct.pack(">H", fid*64+pid); rtp[4:8]=struct.pack(">I", fid*3000); rtp[8:12]=struct.pack(">I",100001)
        casth=struct.pack(">BBHH", 0x80 if (fid==0) else 0x00, fid&0xff, pid, maxpkt)
        if fid==0 or True:
            # key-frame reference byte when flag 0x40? we set 0x80 (key) not 0x40; keep simple: no ref byte
            pass
        s.sendto(bytes(rtp)+casth+part, ("127.0.0.1",udp_port))
        time.sleep(0.0005)
    sent_frames+=1
print(f"sent {sent_frames}/{total_frames} frames to udp {udp_port}")
time.sleep(1.0)
