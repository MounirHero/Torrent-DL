import sys, random, subprocess, tempfile, pathlib, struct
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
import test_phase10cb as T
from ps5bp.core.binary import Binary
from ps5bp.core.rules import frostbite_8ch as FB
def template(v, post, rng):
    """bytes around one anchor satisfying layout v; returns (blob, anchor offset in blob)"""
    lo = min([r for r in v['guards']] + [e[0] for e in v['edits']] + list(v['branches'])) - 8
    hi = max([r + len(h) // 2 for r, h in v['guards'].items()] + [e[0] + len(e[1]) // 2 for e in v['edits']] + [r + 6 for r in v['branches']]) + 8
    a = -lo; blob = bytearray(rng.choice([b'\x90', b'\xcc', b'\x00']) * (hi - lo))
    for r, h in v['guards'].items(): blob[a + r:a + r + len(h) // 2] = bytes.fromhex(h)
    for r, old, new in v['edits']: x = bytes.fromhex(new if post else old); blob[a + r:a + r + len(x)] = x
    for r, t in v['branches'].items(): blob[a + r:a + r + 6] = b'\x0f\x84' + struct.pack('<i', (a + t) - (a + r + 6))
    return blob, a
rng = random.Random(int(sys.argv[1])); N = int(sys.argv[2]); tmp = pathlib.Path(tempfile.mkdtemp()); same = diff = 0; seen = {}
for n in range(N):
    text = bytearray(); 
    for k in range(rng.randint(1, 3)):
        kind = rng.random()
        if kind < 0.75:
            v = rng.choice(FB.VARIANTS); post = rng.random() < 0.3
            blob, a = template(v, post, rng)
            if rng.random() < 0.3:   # damage one byte somewhere in the layout
                i = rng.randrange(len(blob)); blob[i] ^= 1 << rng.randrange(8)
            text += bytes(rng.randrange(256) for _ in range(rng.randint(0, 40))) + blob
        elif kind < 0.88: text += bytes.fromhex('c78514ffffff000c0000') + bytes.fromhex(FB.ANCHOR12.hex())   # a bare anchor
        else: text += FB.ANCHOR8                                                                             # an ordinary 8 ch constant
    g = T.game(tmp / f'g{n}', T.mkspec(['rTXw65xmLIA'], {0x100: bytes(text)}, size=0x100 + len(text) + 0x40))
    eb = g / 'eboot.bin'
    r = FB.scan(Binary.load(eb), 0x400000)
    py = ''.join('%s %x %s\n' % (s['status'], s['va'], s['variant']) for s in r['sites']) + ''.join('UNKNOWN %x\n' % va for va, w in r['unknown'])
    c = subprocess.run(['/tmp/ufs/mkffpkg', '--bp-rules', str(eb), 'fb', '400000'], capture_output=True, text=True).stdout
    for l in py.split('\n'):
        if l: seen[l.split()[0]] = seen.get(l.split()[0], 0) + 1
    if py == c: same += 1
    else:
        diff += 1
        if diff <= 3: print('DIFF\n py:', py.strip().replace('\n', ' | '), '\n c :', c.strip().replace('\n', ' | '))
print(f'fuzz4 seed {sys.argv[1]}: {same} identical, {diff} different; rows {seen}')
