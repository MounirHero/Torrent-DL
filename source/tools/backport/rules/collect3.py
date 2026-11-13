import sys, hashlib, pathlib
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
from ps5bp.core.rules import savedata_mount as SM
out = pathlib.Path('/tmp/rv/corpus3'); out.mkdir(exist_ok=True)
orig = SM.SavedataMount.detect
def rec(self, ctx):
    for bi in ctx.gs.binaries:
        if bi.role == 'fakelib' or bi.error: continue
        b = ctx.load(bi.path); base = ctx.base_for(bi.path)
        name = 'SaveData.prx' if SM.is_unity_savedata(bi.path) else ('eboot.bin' if base == 0x400000 else 'mod.prx')
        d = out / f'{hashlib.sha1(bytes(b.data)).hexdigest()[:12]}'; d.mkdir(exist_ok=True); (d / name).write_bytes(bytes(b.data))
    return orig(self, ctx)
SM.SavedataMount.detect = rec
sys.argv = ['run'] + sys.argv[1:]
exec(open('/tmp/pt/run.py').read())
