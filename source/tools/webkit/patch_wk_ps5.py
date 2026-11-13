#!/usr/bin/env python3
"""PS Play WebKit port: source fixes for the PS5 payload SDK (prospero clang defines __FreeBSD__ 9, __PROSPERO__,
__SCE__; libc is FreeBSD-like without Linux/glibc extras). Idempotent. Usage: patch_wk_ps5.py <WebKit root>"""
import io, sys, os
W = sys.argv[1]
def rep(rel, a, b, count=None):
    p = os.path.join(W, rel)
    s = io.open(p, encoding='utf-8').read()
    if b in s and a not in s:
        return
    assert a in s, (rel, a[:60])
    s = s.replace(a, b) if count is None else s.replace(a, b, count)
    io.open(p, 'w', encoding='utf-8').write(s)
# RAMSize: no <sys/sysinfo.h> on the PS5 -> sysconf path
rep('Source/WTF/wtf/RAMSize.cpp', 'OS(LINUX) || OS(FREEBSD)', 'OS(LINUX) || (OS(FREEBSD) && !defined(__PROSPERO__))')
# <malloc.h> is an error stub in the SDK
rep('Source/WTF/wtf/unix/MemoryPressureHandlerUnix.cpp', '#include <malloc.h>', '#include <stdlib.h>')
print('patch_wk_ps5: ok')
