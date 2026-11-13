# v9.54: ALL of assets/ inside the eboot (user: copying the app folder with its many files took too long).
# Writes <build>/embedded_assets.blob (zlib per file when smaller) and src/ppcore/embedded_assets.c, whose table points
# into the blob linked with .incbin; app_paths.c extracts changed files to <root>/appassets at start and the
# fopen/open/access/opendir/stat wrappers redirect /app0/assets/... there. Audio folders get their index.txt here
# (console folders of /app0 cannot be listed). v7.19-v9.53 embedded only icons, catalogs, logo and espeak data.
# v9.78: the Windows kit (prospero-win, ~1.1 GB) rides along: PSPLAY_WINE_KIT=<kit folder> adds it as wine-kit/<id>/...
# in its own volumes, build/wine-<n>.pak of about 90 MB each (so the package still downloads in pieces). Each entry
# carries its volume and its permission bits; app_paths.c extracts the kit on a thread after the start.
# Usage: python3 tools/gen_embedded_assets.py <project root> <build dir>
import hashlib, os, sys, zlib
root = sys.argv[1] if len(sys.argv) > 1 else '.'
build = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, 'build'))
adir = os.path.join(root, 'assets')
skip = {'manifest.txt', 'symbols.txt', 'app_version.txt'}
files = []
for d, _, fs in os.walk(adir):
    for f in fs:
        rel = os.path.relpath(os.path.join(d, f), adir).replace(os.sep, '/')
        if rel in skip or f == 'index.txt':
            continue
        files.append(rel)
files.sort()
extra = {}
for d in ['audio/music'] + sorted('audio/sfx/' + x for x in os.listdir(os.path.join(adir, 'audio/sfx'))
                                  if os.path.isdir(os.path.join(adir, 'audio/sfx', x))) if os.path.isdir(os.path.join(adir, 'audio/sfx')) else ['audio/music']:
    p = os.path.join(adir, d)
    if os.path.isdir(p):
        extra[d + '/index.txt'] = ''.join(n + '\n' for n in sorted(os.listdir(p)) if os.path.isfile(os.path.join(p, n)) and n != 'index.txt').encode()
os.makedirs(build, exist_ok=True)
blob_path = os.path.join(build, 'embedded_assets.blob')
entries, off = [], 0
def entry(name, offset, data, raw, vol, mode):
    return '    {"%s", (const unsigned char *)(uintptr_t)%du, %du, %du, %du, %d, %d, 0},' % (
        name.replace('"', '\\"'), offset, len(data), len(raw), zlib.crc32(raw) & 0xffffffff, vol, mode)
# v9.84: ONE compressed pak. Every asset is stored the smallest way (LZMA "alone", zlib or as is; LZMA results cached in
# build/lzma_cache by content) and the Windows kit's volumes are appended inside assets.pak (volume 0) instead of being
# separate wine-<n>.pak files. app_paths.c reads by offset, decodes codec 2 (LZMA) and tells the kit by its name.
import json, lzma, shutil
lz_cache = os.path.join(build, 'lzma_cache')
os.makedirs(lz_cache, exist_ok=True)
def smallest(raw):
    if not raw: return 0, raw
    h = hashlib.sha256(raw).hexdigest()
    cp = os.path.join(lz_cache, h + '.lz')
    if os.path.isfile(cp): lz = open(cp, 'rb').read()
    else:
        lz = lzma.compress(raw, format=lzma.FORMAT_ALONE, preset=6)
        open(cp, 'wb').write(lz)
    zl = zlib.compress(raw, 6) if len(raw) < (64 << 20) else raw
    best = min((len(lz), 2, lz), (len(zl), 0, zl), (len(raw), 0, raw), key=lambda x: x[0])
    return best[1], best[2]
with open(blob_path, 'wb') as blob:
    for rel in files + sorted(extra):
        raw = extra[rel] if rel in extra else open(os.path.join(adir, rel), 'rb').read()
        codec, data = smallest(raw)
        blob.write(data)
        entries.append('    {"%s", (const unsigned char *)(uintptr_t)%du, %du, %du, %du, 0, 0, %d},' % (
            rel.replace('"', '\\"'), off, len(data), len(raw), zlib.crc32(raw) & 0xffffffff, codec))
        off += len(data)
main_bytes = off
# the Windows kit: each distinct file once (955 of 4349 are duplicates), LZMA when smaller, packed in volumes cached per
# kit (build/winekit_cache/<signature>; LZMA runs at ~1 MB/s), then APPENDED to assets.pak
for old in [f for f in os.listdir(build) if f.startswith('wine-') and f.endswith('.pak')]:
    os.remove(os.path.join(build, old))
kit = os.environ.get('PSPLAY_WINE_KIT', '')
kit_files, kit_bytes, volumes, packed = 0, 0, 0, 0
if kit and os.path.isdir(kit):
    kid = os.path.basename(os.path.normpath(kit))
    names = []
    for d, _, fs in os.walk(kit):
        for f in fs:
            full = os.path.join(d, f)
            if not os.path.islink(full) and os.path.isfile(full):
                names.append(os.path.relpath(full, kit).replace(os.sep, '/'))
    names.sort()
    # v10.02: PS Play's OWN Wine - PSPLAY_WINE_OWN=<folder with ntdll.prx, win32u.prx, wineserver.prx> (built from
    # official Wine + the PS5 patch series by tools/wine_own/) replaces the kit's Unix modules of the same name.
    own = os.environ.get('PSPLAY_WINE_OWN', '')
    def src_of(rel):
        if own and '/lib/wine/x86_64-unix/' in rel:
            o = os.path.join(own, os.path.basename(rel))
            if os.path.isfile(o):
                return o
        for arch in ('x86_64-windows', 'i386-windows'): # the Windows DLLs the PS5 patches change, ours too
            if own and ('/lib/wine/%s/' % arch) in rel:
                o = os.path.join(own, arch, os.path.basename(rel))
                if os.path.isfile(o):
                    return o
        return os.path.join(kit, rel)
    if own: # v10.03: modules of ours the kit does not have at all (a newer Wine: new DLLs) are added beside the others
        base = next((n.split('/lib/wine/')[0] for n in names if '/lib/wine/x86_64-unix/' in n), None)
        if base:
            have = set(names)
            extra = [('x86_64-unix', f) for f in os.listdir(own) if f.endswith('.prx')]
            for arch in ('x86_64-windows', 'i386-windows'):
                if os.path.isdir(os.path.join(own, arch)):
                    extra += [(arch, f) for f in os.listdir(os.path.join(own, arch))]
            added = [base + '/lib/wine/%s/%s' % (a, f) for a, f in extra if base + '/lib/wine/%s/%s' % (a, f) not in have]
            names = sorted(names + added)
            print('embedded_assets: %d own Wine files not in the kit added' % len(added))
        print('embedded_assets: own Wine modules from %s: %s' % (own, ', '.join(sorted(f for f in os.listdir(own) if f.endswith('.prx')))))
    sig = hashlib.sha256(('v3|' + kid + '|' + own + '|' + '|'.join('%s:%d:%d' % (n, os.path.getsize(src_of(n)),
                         int(os.path.getmtime(src_of(n)))) for n in names)).encode()).hexdigest()[:16]
    cache = os.path.join(build, 'winekit_cache', sig)
    table = os.path.join(cache, 'table.json')
    if not os.path.isfile(table):
        shutil.rmtree(os.path.join(build, 'winekit_cache'), ignore_errors=True)
        os.makedirs(cache)
        rows, by_hash, vol, voff, vf = [], {}, 0, 0, None
        for i, rel in enumerate(names):
            full = src_of(rel)
            raw = open(full, 'rb').read()
            h = hashlib.sha256(raw).hexdigest()
            mode = os.stat(full).st_mode & 0o7777
            if h in by_hash:
                v, o, c, codec = by_hash[h]
            else:
                comp = lzma.compress(raw, format=lzma.FORMAT_ALONE, preset=6) if raw else b''
                codec, data = (2, comp) if comp and len(comp) < len(raw) else (0, raw)
                if vf is None or voff + len(data) > (90 << 20):
                    if vf: vf.close()
                    vol += 1
                    vf = open(os.path.join(cache, 'wine-%d.pak' % vol), 'wb')
                    voff = 0
                vf.write(data)
                v, o, c = vol, voff, len(data)
                voff += len(data)
                by_hash[h] = (v, o, c, codec)
            rows.append([rel, v, o, c, len(raw), zlib.crc32(raw) & 0xffffffff, mode, codec])
            if i % 400 == 0:
                print('  kit %d/%d' % (i, len(names)), flush=True)
        if vf: vf.close()
        json.dump({'kid': kid, 'volumes': vol, 'rows': rows}, open(table, 'w'))
    t = json.load(open(table))
    base = {}
    with open(blob_path, 'ab') as blob: # the volumes, one after the other, inside assets.pak
        for n in range(1, t['volumes'] + 1):
            base[n] = off
            with open(os.path.join(cache, 'wine-%d.pak' % n), 'rb') as vf:
                shutil.copyfileobj(vf, blob, 8 << 20)
            sz = os.path.getsize(os.path.join(cache, 'wine-%d.pak' % n))
            off += sz
            packed += sz
    for rel, v, o, c, size, crc, mode, codec in t['rows']:
        entries.append('    {"%s", (const unsigned char *)(uintptr_t)%du, %du, %du, %du, 0, %d, %d},' % (
            ('wine-kit/%s/%s' % (kid, rel)).replace('"', '\\"'), base[v] + o, c, size, crc, mode, codec))
        kit_files += 1
        kit_bytes += size
    volumes = t['volumes']
digest = hashlib.sha256(open(blob_path, 'rb').read()).hexdigest()
out = ['/* GENERATED by tools/gen_embedded_assets.py at build time: do not edit */',
       '/* blob sha256 %s (recompiles this file when an asset changes) */' % digest,
       '#include <stddef.h>',
       'typedef struct { const char *name; const unsigned char *data; unsigned int csize; unsigned int size; unsigned int crc; int vol; int mode; int codec; } ppemb_entry;',
       '#include <stdint.h>',
       '/* v9.59: data = offset in /app0/assets.pak (copied next to the eboot by tools/build.sh) */',
       'const ppemb_entry g_ppemb[] = {'] + entries + ['};', 'const int g_ppemb_count = %d;' % len(entries), '']
open(os.path.join(root, 'src/ppcore/embedded_assets.c'), 'w').write('\n'.join(out))
print('embedded_assets: %d files, %.1f MB (compressed) + Windows kit %.1f MB = %.1f MB in one pak -> %s' % (len(entries) - kit_files, main_bytes / 1048576.0, packed / 1048576.0, off / 1048576.0, blob_path))
if kit_files:
    print('embedded_assets: Windows kit %d files, %.1f MB -> %.1f MB inside assets.pak' % (kit_files, kit_bytes / 1048576.0, packed / 1048576.0))
else:
    print('embedded_assets: no Windows kit (set PSPLAY_WINE_KIT to the kit folder)')
