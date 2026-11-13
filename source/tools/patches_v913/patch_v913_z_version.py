# v9.13: version
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
for a, b in [('psplay::log::init("PS Play Native GL v9.12");', 'psplay::log::init("PS Play Native GL v9.13");'),
             ('"PS Play Native GL v9.12 avviato, root="', '"PS Play Native GL v9.13 avviato, root="')]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
save('src/concepts/psplay.cpp', s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.012.000"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.012.000"', '"contentVersion": "01.013.000"'))
print('patch_v913_z_version: ok')
