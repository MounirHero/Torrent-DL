import json, subprocess, sys, os
E = os.path.dirname(os.path.abspath(__file__)); T = E + '/css-parsing-tests'
files = ['component_value_list', 'one_component_value', 'declaration_list', 'one_declaration', 'rule_list', 'one_rule', 'stylesheet', 'blocks_contents']
cases = []
for f in files:
    d = json.load(open(f'{T}/{f}.json'))
    for i in range(0, len(d), 2): cases.append((f, d[i], d[i + 1]))
def enc(s): return s.encode('utf-8', 'surrogatepass')
payload = b''.join(f.encode() + b'\n' + str(len(enc(i))).encode() + b'\n' + enc(i) + b'\n' for f, i, _ in cases)
r = subprocess.run([E + '/css_run'], input=payload, capture_output=True, timeout=60)
lines = r.stdout.decode('utf-8', 'surrogatepass').splitlines()
ok = 0; fails = []; per = {}
for k, (f, i, want) in enumerate(cases):
    try: got = json.loads(lines[k])
    except Exception: got = '<bad output>'
    good = got == want
    per.setdefault(f, [0, 0]); per[f][1] += 1
    if good: ok += 1; per[f][0] += 1
    else: fails.append((f, i, want, got))
print(f"css syntax: {ok}/{len(cases)} cases pass" + ('' if r.returncode == 0 else f' (exit {r.returncode})'))
print('  ' + ', '.join(f'{f} {a}/{b}' for f, (a, b) in per.items()))
for f, i, w, g in fails[:int(sys.argv[1]) if len(sys.argv) > 1 else 5]:
    print(f"--- {f}: {i!r}\n  want {json.dumps(w)[:300]}\n  got  {json.dumps(g)[:300]}")
