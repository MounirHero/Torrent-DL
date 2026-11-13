# ps5bp's OWN code (binary.py, sdk.py, pipeline.patch_param_json) applied in place, as the reference
import sys, os; sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from ref.core.binary import Binary, sniff
from ref.core import sdk
from ref.core.pj import patch_param_json
root, target = sys.argv[1], sys.argv[2]
major, minor = sdk.parse_target(target) if int(target.split('.')[0]) >= 4 else (int(target.split('.')[0]), int((target.split('.') + ['0'])[1].rjust(2, '0'), 16))
ps5, ps4 = sdk.target_pair(major, minor)
for dp, dn, fn in os.walk(root):
    for f in fn:
        p = os.path.join(dp, f); rel = os.path.relpath(p, root)
        if os.path.splitext(f)[1].lower() not in {'.bin', '.elf', '.self', '.prx', '.sprx'} or sniff(p) not in ('elf', 'self'): continue
        if rel.split(os.sep)[0] == 'fakelib': continue
        b = Binary.load(p); cur = sdk.find(b)
        if cur and cur.ps5 > ps5: sdk.set_sdk(b, ps5, ps4); open(p, 'wb').write(b.data)
pj = os.path.join(root, 'sce_sys', 'param.json')
if os.path.exists(pj):
    t, ch = patch_param_json(open(pj, newline='').read(), major, minor)
    open(pj, 'w', newline='').write(t)
