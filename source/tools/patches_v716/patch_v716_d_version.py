# v7.16: versione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.015"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.015"', '"contentVersion": "01.007.016"'))
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()
assert s.count('psplay::log::init("PS Play Native GL v7.15");') == 1
io.open(P, 'w', encoding='utf-8').write(s.replace('psplay::log::init("PS Play Native GL v7.15");',
                                                  'psplay::log::init("PS Play Native GL v7.16");'))
print('patch_v716_d_version: ok')
