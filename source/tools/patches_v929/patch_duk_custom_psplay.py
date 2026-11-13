#!/usr/bin/env python3
"""v9.29: Duktape on the PS5 - the PS5 libc has no strptime (link: undefined symbol strptime). NetSurf's
duk_custom.h already turns Duktape's strptime date parsing off when HAVE_STRPTIME is not defined; utils/config.h
defines it for Unix-like systems, so it is undefined here for PS Play. Date.parse keeps Duktape's own ISO 8601 parser."""
import sys, io
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = '#include "utils/config.h"\n'
if 'PS Play: the PS5 libc has no strptime' not in s:
    assert s.count(old) == 1
    s = s.replace(old, old + '#undef HAVE_STRPTIME /* PS Play: the PS5 libc has no strptime */\n')
io.open(p, 'w', encoding='utf-8').write(s)
print('duk_custom.h: no strptime for PS Play')
