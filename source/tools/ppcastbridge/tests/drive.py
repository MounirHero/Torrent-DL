import socket, ssl, struct, threading, time, re
import castmsg_pb2
NS_CONN="urn:x-cast:com.google.cast.tp.connection"; NS_BEAT="urn:x-cast:com.google.cast.tp.heartbeat"
NS_AUTH="urn:x-cast:com.google.cast.tp.deviceauth"; NS_RECV="urn:x-cast:com.google.cast.receiver"; NS_MIRROR="urn:x-cast:com.google.cast.webrtc"
def send(s,src,dst,ns,binary,pl):
    m=castmsg_pb2.CastMessage(protocol_version=0,source_id=src,destination_id=dst,namespace=ns,payload_type=1 if binary else 0)
    if binary:m.payload_binary=pl
    else:m.payload_utf8=pl
    b=m.SerializeToString(); s.sendall(struct.pack(">I",len(b))+b)
def recv(s):
    h=b'';
    while len(h)<4:h+=s.recv(4-len(h))
    n=struct.unpack(">I",h)[0]; b=b''
    while len(b)<n:b+=s.recv(n-len(b))
    m=castmsg_pb2.CastMessage(); m.ParseFromString(b); return m
ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT); ctx.check_hostname=False; ctx.verify_mode=ssl.CERT_NONE
s=ctx.wrap_socket(socket.create_connection(("127.0.0.1",8009),timeout=10),server_hostname="x")
ch=castmsg_pb2.DeviceAuthMessage(); ch.challenge.hash_algorithm=1
send(s,"sender-0","receiver-0",NS_AUTH,True,ch.SerializeToString()); recv(s)
send(s,"sender-0","receiver-0",NS_CONN,False,'{"type":"CONNECT"}')
send(s,"sender-0","receiver-0",NS_RECV,False,'{"requestId":1,"type":"LAUNCH","appId":"0F5096E8"}'); recv(s)
key="000102030405060708090a0b0c0d0e0f"; ivm="a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
send(s,"sender-0","receiver-0",NS_MIRROR,False,'{"type":"OFFER","seqNum":2,"offer":{"castMode":"mirroring","supportedStreams":[{"index":0,"type":"video_source","codecName":"H264","rtpPayloadType":96,"ssrc":100001,"aesKey":"%s","aesIvMask":"%s"}]}}'%(key,ivm))
ans=recv(s).payload_utf8; udp=int(re.search(r'"udpPort":(\d+)',ans).group(1))
print("negotiated udp",udp)
# reader thread: pull Annex-B from 2155
got=open('/tmp/cast/got.h264','wb'); tot=[0]
def reader():
    for _ in range(80):
        try: r=socket.create_connection(("127.0.0.1",2155),timeout=1); break
        except Exception: time.sleep(0.1)
    else: print("reader: no 2155"); return
    r.settimeout(6)
    try:
        while True:
            d=r.recv(65536)
            if not d:break
            got.write(d); tot[0]+=len(d)
    except socket.timeout: pass
    got.close()
th=threading.Thread(target=reader); th.start(); time.sleep(0.1)
# now send RTP
from cryptography.hazmat.primitives.ciphers import Cipher,algorithms,modes
data=open('/tmp/cast/ab.h264','rb').read(); idx=[m.start() for m in re.finditer(b'\x00\x00\x01',data)]
nals=[]
for i,st in enumerate(idx):
    a=st-1 if st>0 and data[st-1]==0 else st
    b=(idx[i+1]-1 if i+1<len(idx) and data[idx[i+1]-1]==0 else idx[i+1]) if i+1<len(idx) else len(data)
    nals.append(data[a:b])
def nt(n): sc=4 if n[:4]==b'\x00\x00\x00\x01' else 3; return n[sc]&0x1f
frames=[];cur=[];seen=False
for n in nals:
    t=nt(n)
    if t in (1,5) and seen: frames.append(cur);cur=[];seen=False
    cur.append(n)
    if t in (1,5): seen=True
if cur: frames.append(cur)
us=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
for fid,fr in enumerate(frames):
    pl=b''
    for n in fr:
        sc=4 if n[:4]==b'\x00\x00\x00\x01' else 3; body=n[sc:]; pl+=struct.pack(">I",len(body))+body
    iv=bytearray(ivm_b:=bytes.fromhex(ivm)); iv[11]^=(fid>>24)&0xff;iv[12]^=(fid>>16)&0xff;iv[13]^=(fid>>8)&0xff;iv[14]^=fid&0xff
    ct=Cipher(algorithms.AES(bytes.fromhex(key)),modes.CTR(bytes(iv))).encryptor().update(pl)
    frag=1100; parts=[ct[i:i+frag] for i in range(0,len(ct),frag)] or [b'']
    mx=len(parts)-1; is_key=any(nt(n)==5 for n in fr)
    for pid,part in enumerate(parts):
        rtp=bytearray(12); rtp[0]=0x80; rtp[1]=96; rtp[2:4]=struct.pack(">H",(fid*64+pid)&0xffff); rtp[4:8]=struct.pack(">I",fid*3000); rtp[8:12]=struct.pack(">I",100001)
        flags=0x80 if is_key else 0x00
        casth=struct.pack(">BBHH",flags,fid&0xff,pid,mx)
        us.sendto(bytes(rtp)+casth+part,("127.0.0.1",udp)); time.sleep(0.0003)
print("sent",len(frames),"frames")
th.join(); print("forwarded bytes",tot[0])
