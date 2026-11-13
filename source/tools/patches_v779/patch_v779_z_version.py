# v7.79: versione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
for a, b in [('psplay::log::init("PS Play Native GL v7.78");', 'psplay::log::init("PS Play Native GL v7.79");'),
             ('"PS Play Native GL v7.78 avviato, root="', '"PS Play Native GL v7.79 avviato, root="')]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
save('src/concepts/psplay.cpp', s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.007.078"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.007.078"', '"contentVersion": "01.007.079"'))
print('patch_v779_z_version: ok')
