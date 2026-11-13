import socket
s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1); s.bind(("127.0.0.1",2157)); s.listen(1); s.settimeout(20)
c,_=s.accept(); c.settimeout(10); buf=b''
import time
try:
    while True:
        d=c.recv(256)
        if not d: break
        buf+=d
except Exception: pass
open('/tmp/cast/statelog.txt','wb').write(buf)
print("state lines:", buf.decode(errors='replace').strip().replace(chr(10),' | '))
