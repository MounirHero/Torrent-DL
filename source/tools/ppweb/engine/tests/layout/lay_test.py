import json, subprocess, os, sys
D = os.path.dirname(os.path.abspath(__file__)); page = sys.argv[1]
ref = json.load(open(f'{D}/ref_{page}.json'))
ours = json.loads(subprocess.run([D + '/lay_run', f'{D}/{page}.html', D + '/../../src'], capture_output=True, text=True).stdout)
tol = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
ok = 0; bad = []
for k, r in ref.items():
    if k.startswith('html>head'): continue
    o = ours.get(k)
    if o and all(abs(a - b) <= tol for a, b in zip(r, o)): ok += 1
    else: bad.append((k, r, o))
n = sum(1 for k in ref if not k.startswith('html>head'))
print(f'layout {page}: {ok}/{n} boxes within {tol}px of the reference')
for k, r, o in bad[:int(sys.argv[2]) if len(sys.argv) > 2 else 20]: print(f'  {k:24} ref {r}  ours {o}')
