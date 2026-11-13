# v9.29 (a): JavaScript in the browser (user: "a complete port, done here"). The rebuilt libnetsurf_fb.a now contains
#  Duktape + NetSurf's JavaScript bindings (tools/netsurf/js/build_js_ps5.py: m4 1.4.19, bison 3.8.2, flex 2.6.4 built
#  from the user's GNU source uploads -> nsgenbind -> 226 generated binding units, all compiled for the PS5). This
#  script only turns JavaScript on in NetSurf's settings (written by PS Play at every browser start, and the packaged
#  Choices).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''                                 "enable_javascript:0\\n"''', '''                                 "enable_javascript:1\\n" // v9.29: Duktape built in''')
save('src/concepts/psplay.cpp', p)
for d in (os.path.join(HERE, '../netsurf/browser_assets/res'), os.path.join(ROOT, 'assets/browser/res')):
    ch = os.path.join(d, 'Choices')
    if os.path.exists(ch):
        t = io.open(ch, encoding='utf-8').read().replace('enable_javascript:0', 'enable_javascript:1')
        io.open(ch, 'w', encoding='utf-8', newline='\n').write(t)
print('patch_v929_a_browser_js: ok')
