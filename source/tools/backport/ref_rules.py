# ps5bp's own code: retarget_imports (pipeline.py) + tls-atexit site() (rules/tls_atexit.py), applied to a file
import sys, struct; sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from ref.core.binary import Binary
from ref.core import dynamic, sdk
from ref.core.asm import plt_stubs, stub_for
from ref.core.nid import split as nid_split_full
def nid_split(n): return nid_split_full(n)
src = open('/tmp/bk/ps5-backport-toolkit-master/ps5bp/core/pipeline.py').read()
exec(src[src.index('def retarget_imports('):src.index('# ---- param.json')])
tsrc = open('/tmp/bk/ps5-backport-toolkit-master/ps5bp/core/rules/tls_atexit.py').read()
UNKNOWN, DONE, PATCH = 'unknown', 'done', 'patch'
exec(tsrc[tsrc.index('IMPL = '):tsrc.index('class TlsAtexit')])
path, target = sys.argv[1], int(sys.argv[2])
b = Binary.load(path)
ps5, ps4 = sdk.target_pair(target)
cur = sdk.find(b)
if cur and cur.ps5 > ps5: sdk.set_sdk(b, ps5, ps4)
edits = retarget_imports(b, target, [("4h6F1LLbTiw", "IWIBBdTHit4", 7, "")])
s = site(b, 0) if target < 11 else None
if s and s['status'] == PATCH: b.patch(s['va'], bytes.fromhex(s['old']), bytes.fromhex(s['new']))
open(path, 'wb').write(b.data)
print('ref: retargets %d, tls %s' % (len(edits), s and s['status']))
