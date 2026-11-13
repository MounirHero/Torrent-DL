import sys, hashlib, pathlib
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
from ps5bp.core.rules import wwise71, mapflex_flags
out = pathlib.Path('/tmp/rv/corpus2'); out.mkdir(exist_ok=True)
def wrap(mod, tag):
    orig = mod.sites
    def rec(b, base):
        (out / f'{tag}_{hashlib.sha1(bytes(b.data)).hexdigest()[:12]}_{base:x}.bin').write_bytes(bytes(b.data))
        return orig(b, base)
    mod.sites = rec
wrap(wwise71, 'ww'); wrap(mapflex_flags, 'mf')
sys.argv = ['run'] + sys.argv[1:]
exec(open('/tmp/pt/run.py').read())
