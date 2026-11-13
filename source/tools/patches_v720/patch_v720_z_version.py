# v7.20: versione
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'sce_sys/param.json'); s = io.open(p).read()
assert s.count('"contentVersion": "01.007.019"') == 1
io.open(p, 'w').write(s.replace('"contentVersion": "01.007.019"', '"contentVersion": "01.007.020"'))
p = os.path.join(ROOT, 'src/concepts/psplay.cpp'); s = io.open(p, encoding='utf-8').read()
assert s.count('psplay::log::init("PS Play Native GL v7.19");') == 1
s = s.replace('psplay::log::init("PS Play Native GL v7.19");', 'psplay::log::init("PS Play Native GL v7.20");')
s = s.replace('"PS Play Native GL v7.19 avviato, root="', '"PS Play Native GL v7.20 avviato, root="')
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v720_z_version: ok')
