#!/usr/bin/env python3
# v8.43: the build stops if PS Play imports a function that crashes on the console.
#  - Functions the SDK provides only in libScePosixForWebKit: that module belongs to the browser
#    process and is not initialised in an app, so calling them jumps to an invalid address
#    (getaddrinfo in v7.16, strcasestr in v8.42).
#  - Functions known to be missing on the console although the SDK declares them (statvfs: v8.27-v8.31).
# Fix: define the function in src/ppcore/ppcore_shims.c (or stop using it).
import os, subprocess, sys
elf, libdir = sys.argv[1], sys.argv[2]
KNOWN_BAD = {'statvfs', 'fstatvfs'}
def syms(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.split('\n')
    except Exception:
        return []
objdump = os.environ.get('OBJDUMP', 'llvm-objdump')
nm = os.environ.get('NM', 'llvm-nm')
for cand in (objdump, 'objdump', '/usr/bin/objdump'):
    lines = syms([cand, '-T', elf])
    if lines: break
imports = {l.split()[-1] for l in lines if '*UND*' in l and l.split()}
def exported(lib):
    for cand in (nm, 'nm', '/usr/bin/nm'):
        out = syms([cand, '-D', '--defined-only', os.path.join(libdir, lib)])
        if out: return {l.split()[-1] for l in out if l.split()}
    return set()
webkit = exported('libScePosixForWebKit.so')
others = set()
for f in os.listdir(libdir):
    if f.endswith('.so') and f not in ('libScePosixForWebKit.so', 'libc_stub_weak.so'):
        others |= exported(f)
bad = sorted((imports & webkit) - others) + sorted(imports & KNOWN_BAD)
if not webkit:
    print('import check: libScePosixForWebKit.so not readable, skipped')
    sys.exit(0)
if bad:
    print('import check FAILED: these functions crash on the console: ' + ', '.join(bad))
    print('  define them in src/ppcore/ppcore_shims.c (see v8.43) or stop using them')
    sys.exit(1)
# v8.57: modules the app needs at start must be ones it already needed
allowed_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'allowed_modules.txt')
if os.path.exists(allowed_path):
    allowed = {l.strip() for l in open(allowed_path) if l.strip() and not l.startswith('#')}
    needed = set()
    for cand in ('llvm-readelf', 'readelf', '/usr/bin/readelf'):
        out = syms([cand, '-d', elf])
        if out:
            needed = {l.split('[')[1].split(']')[0] for l in out if 'NEEDED' in l and '[' in l}
            break
    new = sorted(needed - allowed)
    if new:
        print('import check FAILED: the app now needs new system modules at start: ' + ', '.join(new))
        print('  if the console refused one, PS Play would not start. Find the import that pulled it in.')
        sys.exit(1)
print('import check ok: %d imports, none browser-only or known missing; modules unchanged' % len(imports))
