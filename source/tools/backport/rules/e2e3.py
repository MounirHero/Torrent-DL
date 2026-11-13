import sys, random, subprocess, tempfile, pathlib, shutil
argv = list(sys.argv)
sys.argv = ['x']; exec(open('/tmp/rv/fuzz3.py').read().split("if __name__ == '__main__':")[0])
from ps5bp.core.pipeline import BuildOptions, build
from ps5bp.core.evidence import EvidenceDB
def both(g, tmp, n, rels):
    out = tmp / f'o{n}'
    rep = build(g, BuildOptions(target=4, out=out, rules={'savedata-mount'}, force=True), EvidenceDB(tmp / f'h{n}'), log=lambda m: None)
    mine = tmp / f'm{n}'; shutil.copytree(g, mine)
    subprocess.run(['/tmp/ufs/mkffpkg', '--bp-folder', '4', str(mine), str(tmp / f'm{n}.orig')], capture_output=True)
    same = all(((out / r) if (out / r).exists() else (g / r)).read_bytes() == (mine / r).read_bytes() for r in rels)
    return same, sum(1 for f in rep.findings if f.get('applied') and f['rule'] == 'savedata-mount')
tmp = pathlib.Path(tempfile.mkdtemp()); rng = random.Random(int(argv[1])); ok = bad = edits = 0
for n in range(int(argv[2])):
    code = asm(program(rng))
    if code is None: continue
    g = T.game(tmp / f'g{n}', T.mkspec([T.MOUNT3], {0x100: code}, size=0x100 + len(code) + 0x40))
    s, e = both(g, tmp, n, ['eboot.bin']); edits += e
    if s: ok += 1
    else: bad += 1
print(f'end to end (random games): identical {ok}, different {bad}; savedata-mount edits applied by ps5bp {edits}')
uok = ubad = uedits = 0
for d in sorted(pathlib.Path('/tmp/rv/corpus3').iterdir()):
    if not (d / 'SaveData.prx').exists(): continue
    g = T.game(tmp / f'u{d.name}', T.spec_with(['rTXw65xmLIA']))
    (g / 'sce_module').mkdir(exist_ok=True); shutil.copy(d / 'SaveData.prx', g / 'sce_module/SaveData.prx')
    s, e = both(g, tmp, 'u' + d.name, ['eboot.bin', 'sce_module/SaveData.prx']); uedits += e
    if s: uok += 1
    else: ubad += 1
print(f'end to end (Unity SaveData.prx from ps5bp tests): identical {uok}, different {ubad}; edits applied by ps5bp {uedits}')
