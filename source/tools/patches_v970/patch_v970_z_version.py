# v9.70: version (log/boot strings, param.json 01.070.000, HTTP User-Agent PSPlay/9.70)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
for a, b in [('psplay::log::init("PS Play Native GL v9.69");', 'psplay::log::init("PS Play Native GL v9.70");'),
             ('"PS Play Native GL v9.69 avviato, root="', '"PS Play Native GL v9.70 avviato, root="')]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
save('src/concepts/psplay.cpp', s)
UA_OLD = 'User-Agent: PSPlay/9.69 (+https://ko-fi.com/insidematrixdev)'
UA_NEW = 'User-Agent: PSPlay/9.70 (+https://ko-fi.com/insidematrixdev)'
n = load('src/psplay/net.hpp')
assert n.count(UA_OLD) == 3, n.count(UA_OLD)
save('src/psplay/net.hpp', n.replace(UA_OLD, UA_NEW))
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.069.000"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.069.000"', '"contentVersion": "01.070.000"'))
print('patch_v970_z_version: ok')
