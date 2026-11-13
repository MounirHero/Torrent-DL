import sys, random, subprocess, tempfile, pathlib, shutil
sys.argv = ['x', '0', '0']
src = open('/tmp/rv/fuzz4.py').read(); exec(src.split('rng = random.Random(int(sys.argv[1]))')[0])
from ps5bp.core.pipeline import BuildOptions, build
from ps5bp.core.evidence import EvidenceDB
rng = random.Random(71); tmp = pathlib.Path(tempfile.mkdtemp()); ok = bad = refused = 0
for n in range(40):
    parts = []
    for k in range(rng.randint(1, 2)):
        blob, a = template(rng.choice(FB.VARIANTS), False, rng); parts.append(bytes(blob))
    parts.insert(rng.randrange(len(parts) + 1), bytes.fromhex('c78514ffffff000c0000') + FB.ANCHOR12)   # the unproved anchor
    text = b''.join(bytes(rng.randrange(256) for _ in range(rng.randint(0, 40))) + p for p in parts)
    g = T.game(tmp / f'g{n}', T.mkspec(['rTXw65xmLIA'], {0x100: text}, size=0x100 + len(text) + 0x40))
    r = FB.scan(Binary.load(g / 'eboot.bin'), 0x400000)
    if r['unknown'] and any(s['status'] == 'PATCH' for s in r['sites']): refused += 1
    out = tmp / f'o{n}'
    build(g, BuildOptions(target=4, out=out, rules={'frostbite-8ch'}, force=True), EvidenceDB(tmp / f'h{n}'), log=lambda m: None)
    mine = tmp / f'm{n}'; shutil.copytree(g, mine)
    rep = subprocess.run(['/tmp/ufs/mkffpkg', '--bp-folder', '4', str(mine), str(tmp / f'm{n}.orig')], capture_output=True, text=True).stdout
    ref = (out / 'eboot.bin') if (out / 'eboot.bin').exists() else (g / 'eboot.bin')
    if ref.read_bytes() == (mine / 'eboot.bin').read_bytes() and 'frostbite-8ch fixed 0' in rep: ok += 1
    else: bad += 1; print('DIFF', n, rep.strip().split('\n')[-2:])
print(f'whole-binary refusal: {refused}/40 games had valid layouts plus an unproved anchor; identical to ps5bp {ok}, different {bad} (PS Play fixed 0 in all)')
