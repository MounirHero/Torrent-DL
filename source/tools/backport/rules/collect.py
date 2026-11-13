# run ps5bp's rule tests while recording every binary their gamepresets / savedata-prepare sites() are called on
import sys, os, hashlib, pathlib
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
from ps5bp.core.rules import gamepresets, savedata_prepare
out = pathlib.Path('/tmp/rv/corpus'); out.mkdir(exist_ok=True)
def wrap(mod, tag):
    orig = mod.sites
    def rec(b, base):
        h = hashlib.sha1(bytes(b.data)).hexdigest()[:12]
        (out / f'{tag}_{h}_{base:x}.bin').write_bytes(bytes(b.data))
        return orig(b, base)
    mod.sites = rec
wrap(gamepresets, 'gp'); wrap(savedata_prepare, 'sdp')
sys.argv = ['run'] + sys.argv[1:]
exec(open('/tmp/pt/run.py').read())
