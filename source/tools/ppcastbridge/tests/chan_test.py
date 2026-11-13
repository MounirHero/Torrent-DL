import socket, ssl, struct, threading, time, subprocess, os, sys
import castmsg_pb2
from cryptography import x509
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.backends import default_backend
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

NS_CONN="urn:x-cast:com.google.cast.tp.connection"; NS_BEAT="urn:x-cast:com.google.cast.tp.heartbeat"
NS_AUTH="urn:x-cast:com.google.cast.tp.deviceauth"; NS_RECV="urn:x-cast:com.google.cast.receiver"
NS_MIRROR="urn:x-cast:com.google.cast.webrtc"

def send(s, src, dst, ns, binary, pl):
    m=castmsg_pb2.CastMessage(protocol_version=0, source_id=src, destination_id=dst, namespace=ns, payload_type=1 if binary else 0)
    if binary: m.payload_binary=pl
    else: m.payload_utf8=pl
    b=m.SerializeToString(); s.sendall(struct.pack(">I",len(b))+b)

def recv(s):
    h=b''
    while len(h)<4: h+=s.recv(4-len(h))
    n=struct.unpack(">I",h)[0]; b=b''
    while len(b)<n: b+=s.recv(n-len(b))
    m=castmsg_pb2.CastMessage(); m.ParseFromString(b); return m

ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT); ctx.check_hostname=False; ctx.verify_mode=ssl.CERT_NONE
raw=socket.create_connection(("127.0.0.1",8009),timeout=10)
s=ctx.wrap_socket(raw, server_hostname="psplay")
peercert_der=s.getpeercert(binary_form=True)
results=[]

# 1. device auth
ch=castmsg_pb2.DeviceAuthMessage(); ch.challenge.hash_algorithm=1  # SHA256
send(s,"sender-0","receiver-0",NS_AUTH,True,ch.SerializeToString())
m=recv(s)
dm=castmsg_pb2.DeviceAuthMessage(); dm.ParseFromString(m.payload_binary)
leaf=x509.load_der_x509_certificate(dm.response.client_auth_certificate, default_backend())
try:
    leaf.public_key().verify(dm.response.signature, peercert_der, padding.PKCS1v15(), hashes.SHA256())
    results.append("device-auth: signature over OUR tls cert VERIFIES (sha256)")
except Exception as e:
    results.append(f"device-auth FAILED: {e}")

# 2. connect + heartbeat
send(s,"sender-0","receiver-0",NS_CONN,False,'{"type":"CONNECT"}')
send(s,"sender-0","receiver-0",NS_BEAT,False,'{"type":"PING"}')
m=recv(s); results.append("heartbeat: "+("PONG ok" if "PONG" in m.payload_utf8 else "no pong"))

# 3. LAUNCH mirroring
send(s,"sender-0","receiver-0",NS_RECV,False,'{"requestId":1,"type":"LAUNCH","appId":"0F5096E8"}')
m=recv(s); st=m.payload_utf8
results.append("LAUNCH: "+("RECEIVER_STATUS with mirroring app" if "0F5096E8" in st and "RECEIVER_STATUS" in st else "unexpected: "+st[:80]))

# 4. OFFER with an H264 stream + aes keys
key="000102030405060708090a0b0c0d0e0f"; ivm="a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
offer=('{"type":"OFFER","seqNum":2,"offer":{"castMode":"mirroring","supportedStreams":['
       '{"index":0,"type":"video_source","codecName":"H264","rtpPayloadType":96,"ssrc":100001,'
       f'"aesKey":"{key}","aesIvMask":"{ivm}","timeBase":"1/90000"}}]}}')
send(s,"sender-0","receiver-0",NS_MIRROR,False,offer)
m=recv(s); ans=m.payload_utf8
import re
mo=re.search(r'"udpPort":(\d+)',ans)
results.append("OFFER->ANSWER: "+("udpPort "+mo.group(1) if mo and '"result":"ok"' in ans else "bad answer: "+ans[:100]))
udp_port=int(mo.group(1)) if mo else 0

open('/tmp/cast/udpport.txt','w').write(str(udp_port))
print("\n".join(results))
time.sleep(0.5)
