#!/usr/bin/env python3
"""Stand-in for the console's ELF loader (port 9021): takes a payload on one connection and starts the service given
on the command line - the host build of the NEW ptdld. Logs when it received what."""
import os, socket, subprocess, sys, time

svc = sys.argv[1]
log = open(os.path.join(os.environ.get('HT_WORK', '.'), 'loader.log'), 'a', buffering=1)
ls = socket.socket(); ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
ls.bind(('127.0.0.1', 9021)); ls.listen(4)
log.write('%s loader up\n' % time.strftime('%H:%M:%S'))
while True:
    c, _ = ls.accept()
    n = 0
    while True:
        d = c.recv(65536)
        if not d: break
        n += len(d)
    c.close()
    p = subprocess.Popen([svc], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    log.write('%s payload of %d bytes -> started %s (pid %d)\n' % (time.strftime('%H:%M:%S.') + ('%03d' % (time.time() % 1 * 1000)), n, svc, p.pid))
