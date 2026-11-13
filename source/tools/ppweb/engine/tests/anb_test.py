import json, subprocess, os, sys
E = os.path.dirname(os.path.abspath(__file__))
d = json.load(open(E + '/css-parsing-tests/An+B.json')); cases = [(d[i], d[i + 1]) for i in range(0, len(d), 2)]
enc = lambda s: s.encode('utf-8', 'surrogatepass')
r = subprocess.run([E + '/anb_run'], input=b''.join(str(len(enc(i))).encode() + b'\n' + enc(i) + b'\n' for i, _ in cases), capture_output=True)
got = [json.loads(l) for l in r.stdout.decode().splitlines()]
fails = [(i, w, g) for (i, w), g in zip(cases, got) if w != g]
print(f"An+B: {len(cases) - len(fails)}/{len(cases)} cases pass")
for i, w, g in fails[:12]: print(f"  {i!r}: want {w} got {g}")
