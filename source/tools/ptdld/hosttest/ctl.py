#!/usr/bin/env python3
"""ctl.py <command with \\t written as real tabs or as the two characters backslash-t>: one command to ptdld's control port."""
import socket, sys
cmd = ' '.join(sys.argv[1:]).replace('\\t', '\t')
try:
    s = socket.create_connection(('127.0.0.1', 7778), timeout=3)
    s.sendall(cmd.encode() + b'\n')
    out = b''
    while True:
        d = s.recv(65536)
        if not d: break
        out += d
    sys.stdout.write(out.decode(errors='replace'))
except OSError as e:
    print('NO ANSWER (%s)' % e)
