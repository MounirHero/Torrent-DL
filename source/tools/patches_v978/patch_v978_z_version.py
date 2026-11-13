# v9.78: version (log/boot strings, param.json 01.078.000, HTTP User-Agent PSPlay/9.78)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
for a, b in [('psplay::log::init("PS Play Native GL v9.77");', 'psplay::log::init("PS Play Native GL v9.78");'),
             ('"PS Play Native GL v9.77 avviato, root="', '"PS Play Native GL v9.78 avviato, root="')]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
save('src/concepts/psplay.cpp', s)
UA_OLD = 'User-Agent: PSPlay/9.77 (+https://ko-fi.com/insidematrixdev)'
UA_NEW = 'User-Agent: PSPlay/9.78 (+https://ko-fi.com/insidematrixdev)'
n = load('src/psplay/net.hpp')
assert n.count(UA_OLD) == 3, n.count(UA_OLD)
save('src/psplay/net.hpp', n.replace(UA_OLD, UA_NEW))
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.077.000"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.077.000"', '"contentVersion": "01.078.000"'))
h = load('src/psplay/version.hpp')
assert h.count('#define PSPLAY_VERSION "9.77"') == 1
save('src/psplay/version.hpp', h.replace('#define PSPLAY_VERSION "9.77"', '#define PSPLAY_VERSION "9.78"'))
print('patch_v978_z_version: ok')
