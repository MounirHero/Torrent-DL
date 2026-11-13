import sys, random, subprocess, tempfile, pathlib, shutil
argv = list(sys.argv); sys.argv = ['x', '0', '0']
src = open('/tmp/rv/fuzz4.py').read(); exec(src.split('rng = random.Random(int(sys.argv[1]))')[0])
from ps5bp.core.pipeline import BuildOptions, build
from ps5bp.core.evidence import EvidenceDB
rng = random.Random(int(argv[1])); tmp = pathlib.Path(tempfile.mkdtemp()); ok = bad = edits = refused = 0
for n in range(int(argv[2])):
    text = bytearray()
    for k in range(rng.randint(1, 3)):
        v = rng.choice(FB.VARIANTS); blob, a = template(v, rng.random() < 0.3, rng)
        if rng.random() < 0.2: i = rng.randrange(len(blob)); blob[i] ^= 1 << rng.randrange(8)
        text += bytes(rng.randrange(256) for _ in range(rng.randint(0, 40))) + blob
    g = T.game(tmp / f'g{n}', T.mkspec(['rTXw65xmLIA'], {0x100: bytes(text)}, size=0x100 + len(text) + 0x40))
    out = tmp / f'o{n}'
    rep = build(g, BuildOptions(target=4, out=out, rules={'frostbite-8ch'}, force=True), EvidenceDB(tmp / f'h{n}'), log=lambda m: None)
    edits += sum(len(f['edits']) for f in rep.findings if f.get('applied') and f['rule'] == 'frostbite-8ch' and 'edits' in f) if rep.findings and isinstance(rep.findings[0], dict) else 0
    refused += sum(1 for f in rep.findings if f['rule'] == 'frostbite-8ch' and 'refused' in str(f))
    mine = tmp / f'm{n}'; shutil.copytree(g, mine)
    subprocess.run(['/tmp/ufs/mkffpkg', '--bp-folder', '4', str(mine), str(tmp / f'm{n}.orig')], capture_output=True)
    ref = (out / 'eboot.bin') if (out / 'eboot.bin').exists() else (g / 'eboot.bin')
    if ref.read_bytes() == (mine / 'eboot.bin').read_bytes(): ok += 1
    else: bad += 1
print(f'end to end frostbite: identical {ok}, different {bad}; findings mentioning a refused binary {refused}')
