import sys, hashlib, pathlib
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
from ps5bp.core.rules import frostbite_8ch as FB
out = pathlib.Path('/tmp/rv/corpus4'); out.mkdir(exist_ok=True)
orig = FB.scan
def rec(b, base):
    (out / f'fb_{hashlib.sha1(bytes(b.data)).hexdigest()[:12]}_{base:x}.bin').write_bytes(bytes(b.data)); return orig(b, base)
FB.scan = rec
sys.argv = ['run'] + sys.argv[1:]
exec(open('/tmp/pt/run.py').read())
