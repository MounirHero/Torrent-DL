import json, subprocess, os, sys, re
D = os.path.dirname(os.path.abspath(__file__))
page = sys.argv[1] if len(sys.argv) > 1 else 'page1'
ref = json.load(open(f'{D}/ref{page[-1]}.json'))
ours = json.loads(subprocess.run([D + '/style_run', f'{D}/{page}.html', D + '/props.txt', D + '/../../src/ua.css'], capture_output=True, text=True).stdout)
def close(a, b):
    if a == b: return True
    na = re.findall(r'-?[\d.]+', a); nb = re.findall(r'-?[\d.]+', b)
    if re.sub(r'-?[\d.]+', '#', a) != re.sub(r'-?[\d.]+', '#', b) or len(na) != len(nb): return False
    return all(abs(float(x) - float(y)) <= 1e-3 * max(1, abs(float(x))) for x, y in zip(na, nb))
tot = ok = 0; bad = {}
for i, (r, o) in enumerate(zip(ref, ours)):
    for p, v in r.items():
        tot += 1
        if close(v, o.get(p, '<none>')): ok += 1
        else: bad.setdefault(p, []).append((i, v, o.get(p)))
print(f'computed styles vs reference: {ok}/{tot} ({len(ref)} elements, {len(ref[0])} properties)' + ('' if len(ref) == len(ours) else f'  ELEMENT COUNT {len(ours)} vs {len(ref)}'))
for p, l in sorted(bad.items(), key=lambda x: -len(x[1]))[:int(sys.argv[2]) if len(sys.argv) > 2 else 40]:
    print(f'  {p:22} {len(l):3} wrong, e.g. ' + '; '.join(f'#{i}: ref {v!r} ours {o!r}' for i, v, o in l[:3]))
