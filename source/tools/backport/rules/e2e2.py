import sys, random, subprocess, tempfile, pathlib, shutil
argv = list(sys.argv)
exec(open('/tmp/rv/fuzz2.py').read().split('rng = random.Random(int(sys.argv[1]))')[0])
from ps5bp.core.pipeline import BuildOptions, build
from ps5bp.core.evidence import EvidenceDB
rng = random.Random(int(argv[1])); NC = int(argv[2]); tmp = pathlib.Path(tempfile.mkdtemp())
same = diff = 0; kinds = {}; applied = {}
for n in range(NC):
    kind = ['ww', 'ww-nomod', 'mf'][n % 3]
    if kind.startswith('ww'):
        code = asm(ww_fn(rng))
        if code is None: continue
        spec = T.mkspec(['rTXw65xmLIA'], {0x100: code}, size=0x100 + len(code) + 0x40)
        extra = {'sce_module/aktest.prx': T.spec_with(['rTXw65xmLIA'])} if kind == 'ww' else None
        g = T.game(tmp / f'g{n}', spec, extra=extra)
    else:
        parts = b''; at = 0x100
        for f in range(rng.randint(1, 3)):
            pre = asm(mf_fn(rng)) or b''
            fn = pre + T.call(at + len(pre), T.PLT0) + bytes.fromhex('5dc3') + b'\xcc' * rng.choice([0, 2, 16]); parts += fn; at += len(fn)
        g = T.game(tmp / f'g{n}', T.mkspec(['4h6F1LLbTiw'], {0x100: parts}, size=0x100 + len(parts) + 0x40))
    out = tmp / f'o{n}'
    rep = build(g, BuildOptions(target=4, out=out, rules={'wwise-71', 'mapflex-flags'}, force=True), EvidenceDB(tmp / f'h{n}'), log=lambda m: None)
    for f in rep.findings:
        if f.get('applied'): applied[f['rule']] = applied.get(f['rule'], 0) + 1
    mine = tmp / f'm{n}'; shutil.copytree(g, mine)
    subprocess.run(['/tmp/ufs/mkffpkg', '--bp-folder', '4', str(mine), str(tmp / f'm{n}.orig')], capture_output=True)
    ok = True
    for rel in ['eboot.bin'] + (['sce_module/aktest.prx'] if kind == 'ww' else []):
        ref = (out / rel) if (out / rel).exists() else (g / rel)
        if ref.read_bytes() != (mine / rel).read_bytes(): ok = False; bad = rel
    kinds[kind] = kinds.get(kind, 0) + 1
    if ok: same += 1
    else:
        diff += 1
        if diff <= 3:
            a, b = ((out / bad) if (out / bad).exists() else (g / bad)).read_bytes(), (mine / bad).read_bytes()
            print('DIFF', kind, bad, [hex(i) for i in range(min(len(a), len(b))) if a[i] != b[i]][:8], len(a), len(b))
print(f'end to end seed {argv[1]}: identical {same}, different {diff}; games {kinds}; edits applied by ps5bp {applied}')
