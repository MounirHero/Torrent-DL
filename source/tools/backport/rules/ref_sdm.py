# ps5bp's REAL SavedataMount.detect() on one binary, printed in the CLI's canonical form
import sys, re, types; sys.path.insert(0, '/tmp/bk/ps5-backport-toolkit-master')
from ps5bp.core.binary import Binary
from ps5bp.core import dynamic
from ps5bp.core.rules.savedata_mount import SavedataMount
path, base = sys.argv[1], int(sys.argv[2], 16); name = path.split('/')[-1]
b = Binary.load(path); d = dynamic.parse(b)
bi = types.SimpleNamespace(path=name, role='game', error=None, imports_by_module=d.imports_by_module() if d else {})
ctx = types.SimpleNamespace(gs=types.SimpleNamespace(binaries=[bi]), load=lambda p: b, base_for=lambda p: base, declared_sdk=4, target=4, options={})
def va_of(title):
    m = re.match(r'(?:\[\w+\] )?(0x[0-9a-f]+):', title); return int(m.group(1), 16) if m else 0
for f in SavedataMount().detect(ctx):
    st, t = f.data.get('status'), f.title
    if f.data.get('readonly'): print('R %x' % f.data['va'])
    elif st is None and f.applicable: print('P %x' % f.data['va'])                      # direct -1 store
    elif st is None: print('O %x' % int(re.search(r'call (0x[0-9a-f]+)', t).group(1), 16))   # built outside
    elif 'Unity' in t:
        if st == 'PATCH': print('Q %x %s' % (f.data['edits'][0][0], f.data['edits'][0][2]))
        elif st == 'DONE': print('E %x' % va_of(t))
        elif 'not recognised' in t: print('N 0')
        else: print('V 0')
    elif st == 'PATCH': print('P %x' % va_of(t))
    elif st == 'DONE': print('D %x' % va_of(t))
    else: print('U 0')
