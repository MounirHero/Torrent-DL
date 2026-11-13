import sys; sys.path.insert(0, '/tmp/bk/ps5-backport-toolkit-master')
from ps5bp.core.binary import Binary
from ps5bp.core.rules import gamepresets, savedata_prepare
path, which, base = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)
b = Binary.load(path)
rows = (gamepresets if which == 'gp' else savedata_prepare).sites(b, base)
for r in rows:
    print('%s %x %x %d %d' % (r['status'], r['call'], r.get('va', 0), r.get('len', 0), r.get('imm', 0) if which == 'sdp' else 0))
