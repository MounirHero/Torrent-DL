# v7.9: versione (param.json contentVersion + intestazione dei log)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
for rel, old, new in [
    ('sce_sys/param.json', '"contentVersion": "01.007.008"', '"contentVersion": "01.007.009"'),
    ('src/concepts/psplay.cpp', 'psplay::log::init("PS Play Native GL v7.8");',
     'psplay::log::init("PS Play Native GL v7.9");'),
]:
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    assert s.count(old) == 1, (rel, s.count(old))
    io.open(p, 'w', encoding='utf-8').write(s.replace(old, new))
print('patch_v79_d_version: ok')
