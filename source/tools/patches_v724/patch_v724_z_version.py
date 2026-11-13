# v7.24: contentVersion
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.007.023"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.007.023"', '"contentVersion": "01.007.024"'))
print('patch_v724_z_version: ok')
