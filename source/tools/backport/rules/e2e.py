# end to end: ps5bp's real build (rules gamepresets-28 + savedata-prepare, target 4) vs PS Play's --bp-folder 4
import sys, random, subprocess, tempfile, pathlib, shutil
sys.argv_saved = list(sys.argv)
exec(open('/tmp/rv/fuzz.py').read().split('rng = random.Random(int(sys.argv[1]))')[0])
from ps5bp.core.pipeline import BuildOptions, build
from ps5bp.core.evidence import EvidenceDB
rng = random.Random(int(sys.argv_saved[1])); N = int(sys.argv_saved[2])
tmp = pathlib.Path(tempfile.mkdtemp()); same = diff = edits = 0
for n in range(N):
    which = 'gp' if n % 2 == 0 else 'sdp'
    pre = asm(rnd_fn(rng, which))
    if pre is None: continue
    code = T.gp_code(pre) if which == 'gp' else T.prep(pre)
    g = T.game(tmp / f'g{n}', T.mkspec([T.GP if which == 'gp' else T.PREP], {0x100: code}))
    out = tmp / f'o{n}'
    rep = build(g, BuildOptions(target=4, out=out, rules={'gamepresets-28', 'savedata-prepare'}, force=True), EvidenceDB(tmp / f'h{n}'), log=lambda m: None)
    mine = tmp / f'm{n}'; shutil.copytree(g, mine)
    subprocess.run(['/tmp/ufs/mkffpkg', '--bp-folder', '4', str(mine), str(tmp / f'm{n}.orig')], capture_output=True)
    ref_eb = (out / 'eboot.bin') if (out / 'eboot.bin').exists() else (g / 'eboot.bin')
    a, b = ref_eb.read_bytes(), (mine / 'eboot.bin').read_bytes()
    edits += sum(1 for f in rep.findings if f.get('applied') and f['rule'] in ('gamepresets-28', 'savedata-prepare'))
    if a == b: same += 1
    else:
        diff += 1
        if diff <= 3: print('DIFF', which, [i for i in range(len(a)) if a[i] != b[i]][:8], [f['rule'] + ':' + str(f.get('status')) for f in rep.findings])
print(f'end to end seed {sys.argv_saved[1]}: eboot.bin identical {same}, different {diff}; ps5bp applied {edits} rule edits')
