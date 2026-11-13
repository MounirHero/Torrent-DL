#!/usr/bin/env python3
"""v9.26: NetSurf 3.11 content/fetchers/file/file.c without mmap on the PS5. Console log v9.25 (NetSurf -v): every
local stylesheet (resource: default.css, quirks.css, internal.css, user.css under /app0) "failed: UnacceptableType" and
fetch_filetype() was never called ("unix path" never logged): fetch_file_process_plain opens the file, then mmap()s it
and on failure sends "Unable to map memory..." BEFORE the Content-Type. stat and open work on /app0 (v9.13/v9.14 probes),
so mmap is what fails in the sandbox (FreeType opens the same files because its own code falls back to read()).
Without default.css the page conversion fails, NetSurf opens about:query/fetcherror, which needs default.css too ->
endless white page. NetSurf already has a read()-based path (#else of HAVE_MMAP, used on Windows/Haiku/Amiga...)."""
import sys, io
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = '#include "utils/config.h"\n'
assert s.count(old) == 1, s.count(old)
if 'PS Play: mmap of app files fails' not in s:
    s = s.replace(old, old + '#undef HAVE_MMAP /* PS Play: mmap of app files fails in the PS5 sandbox - use NetSurf\'s read() path */\n')
io.open(p, 'w', encoding='utf-8').write(s)
print('file.c: mmap off for PS Play')
