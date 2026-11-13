# v10.00: version (log/boot strings, param.json 01.100.000, HTTP User-Agent PSPlay/10.00)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
for a, b in [('psplay::log::init("PS Play Native GL v9.99");', 'psplay::log::init("PS Play Native GL v10.00");'),
             ('"PS Play Native GL v9.99 avviato, root="', '"PS Play Native GL v10.00 avviato, root="')]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
save('src/concepts/psplay.cpp', s)
UA_OLD = 'User-Agent: PSPlay/9.99 (+https://ko-fi.com/insidematrixdev)'
UA_NEW = 'User-Agent: PSPlay/10.00 (+https://ko-fi.com/insidematrixdev)'
n = load('src/psplay/net.hpp')
assert n.count(UA_OLD) == 3, n.count(UA_OLD)
save('src/psplay/net.hpp', n.replace(UA_OLD, UA_NEW))
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.099.000"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.099.000"', '"contentVersion": "01.100.000"'))
h = load('src/psplay/version.hpp')
assert h.count('#define PSPLAY_VERSION "9.99"') == 1
save('src/psplay/version.hpp', h.replace('#define PSPLAY_VERSION "9.99"', '#define PSPLAY_VERSION "10.00"'))
print('patch_v1000_z_version: ok')
