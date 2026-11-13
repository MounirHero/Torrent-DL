import json, glob, subprocess, os, sys
E = os.path.dirname(os.path.abspath(__file__))
cases = []
for f in sorted(glob.glob(E + '/css-parsing-tests/color_*.json')):
    lvl = '3' if f.endswith('_3.json') else '5' if f.endswith('_5.json') else '4'
    d = json.load(open(f)); cases += [(os.path.basename(f), lvl, d[i], d[i + 1]) for i in range(0, len(d), 2)]
enc = lambda s: s.encode('utf-8', 'surrogatepass')
r = subprocess.run([E + '/color_run'], input=b''.join(l.encode() + b'\n' + str(len(enc(i))).encode() + b'\n' + enc(i) + b'\n' for _, l, i, _ in cases), capture_output=True)
got = [json.loads(x) for x in r.stdout.decode().splitlines()]
per = {}; fails = []
for (f, l, i, w), g in zip(cases, got):
    per.setdefault(f, [0, 0]); per[f][1] += 1
    if g == w: per[f][0] += 1
    else: fails.append((f, i, w, g))
print(f"colors: {sum(a for a, b in per.values())}/{len(cases)}")
print('  ' + ', '.join(f'{k[6:-5]} {a}/{b}' for k, (a, b) in per.items()))
for f, i, w, g in fails[:int(sys.argv[1]) if len(sys.argv) > 1 else 10]: print(f'  {f[6:-5]:14} {i!r:46} want {w}  got {g}')
