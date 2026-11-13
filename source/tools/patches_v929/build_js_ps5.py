#!/usr/bin/env python3
"""v9.29: NetSurf with JavaScript (Duktape) for the PS5. Built here, no GitHub: m4/bison/flex from the user's GNU source
uploads -> nsgenbind -> Duktape<->DOM bindings (/home/claude/netsurf/jsgen/duktape). Compiles, with the flags of the
recorded NetSurf PS5 build + -DDUK_OPT_HAVE_CUSTOM_H (NetSurf's duktape Makefile): duktape.c, dukky.c, javascript
content.c and every generated binding; generics.js.inc / polyfill.js.inc made like NetSurf's xxd step. Then the
library = every NetSurf object except javascript/none (the no-JS stub) + these. Resumable; usage: build_js_ps5.py [secs]"""
import os, re, shlex, subprocess, sys, time
ROOT = '/home/claude/netsurf'; NS = ROOT + '/src/netsurf-all-3.11/netsurf'; PRJ = '/home/claude/nat/ps5-homebrew-ui'
GEN = ROOT + '/jsgen'; OUT = ROOT + '/ps5obj/js'
budget = float(sys.argv[1]) if len(sys.argv) > 1 else 270
os.makedirs(OUT, exist_ok=True)
# the two JS files dukky.c includes, as C arrays (same names as NetSurf's xxd + sed step)
for name in ('generics', 'polyfill'):
    data = open(NS + '/content/handlers/javascript/duktape/%s.js' % name, 'rb').read()
    var = name + '_js'
    lines = [', '.join('0x%02x' % b for b in data[i:i + 12]) for i in range(0, len(data), 12)]
    open(GEN + '/duktape/%s.js.inc' % name, 'w').write('unsigned char %s[] = {\n  %s\n};\nunsigned int %s_len = %d;\n'
                                                       % (var, ',\n  '.join(lines), var, len(data)))
ln = next(l for l in open(ROOT + '/v_netsurf_ps5.log') if re.search(r' -c \S*content/content\.c\b', l))
a = shlex.split(ln.strip()); keep = []; i = 1
while i < len(a):
    t = a[i]
    if t in ('-MMD', '-MP', '-Werror') or t.startswith('-Werror=') or t.startswith('-Wimplicit-fallthrough'): i += 1; continue
    if t in ('-o', '-MF', '-MT', '-c'): i += 2; continue
    keep.append(t); i += 1
flags = keep + ['-include', 'strings.h', '-DDUK_OPT_HAVE_CUSTOM_H', '-I' + GEN, '-I' + GEN + '/duktape', '-ffunction-sections', '-fdata-sections',
                '-fno-omit-frame-pointer', '-w']
gen_src = re.search(r'NSGENBIND_SOURCES:=(.*)', open(GEN + '/duktape/Makefile').read()).group(1).split()
units = [('js_duktape', NS + '/content/handlers/javascript/duktape/duktape.c'),
         ('js_dukky', NS + '/content/handlers/javascript/duktape/dukky.c'),
         ('js_content', NS + '/content/handlers/javascript/content.c')] + \
        [('jsb_' + s[:-2], GEN + '/duktape/' + s) for s in gen_src]
env = dict(os.environ, PS5_PAYLOAD_SDK=PRJ + '/.deps/native/ps5-payload-sdk', PS5_CLANG='/home/claude/hostbin/clang-18', USE_CCACHE='0',
           LD_LIBRARY_PATH='/home/claude/llvm18/compat', PATH='/home/claude/hostbin:' + os.environ.get('PATH', ''))
t0 = time.time(); done = 0; fails = []
for obj, src in units:
    o = os.path.join(OUT, obj + '.o')
    if os.path.exists(o) and os.path.getmtime(o) > os.path.getmtime(src): done += 1; continue
    if time.time() - t0 > budget: break
    r = subprocess.run(['sh', PRJ + '/tooling/prospero-clang18'] + flags + ['-c', src, '-o', o], cwd=NS, env=env, capture_output=True, text=True)
    if r.returncode: fails.append((obj, (r.stderr or r.stdout)[-600:]))
    else: done += 1
print('javascript: %d/%d objects%s' % (done, len(units), ' - complete' if done == len(units) and not fails else ''))
for o, e in fails[:5]: print('FAIL', o, '\n', e)
if done == len(units) and not fails:
    base = sorted(os.path.join(ROOT + '/ps5obj/netsurf', f) for f in os.listdir(ROOT + '/ps5obj/netsurf')
                  if f.endswith('.o') and 'javascript_none' not in f)
    lib = ROOT + '/ps5/lib/libnetsurf_fb.a'
    if os.path.exists(lib): os.remove(lib)
    subprocess.run(['/home/claude/llvm18/bin/llvm-ar', 'rcs', lib] + base + sorted(os.path.join(OUT, f) for f in os.listdir(OUT) if f.endswith('.o')),
                   check=True, env=dict(os.environ, LD_LIBRARY_PATH='/home/claude/llvm18/compat'))
    print('archive', lib, os.path.getsize(lib), 'bytes (%d NetSurf objects, javascript_none left out)' % len(base))
