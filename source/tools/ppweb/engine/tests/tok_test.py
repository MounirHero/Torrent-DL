# runs the html5lib tokenizer tests against ppengine's tokenizer; prints pass / total and the first failures
import json, glob, subprocess, sys, os, re
E = os.path.dirname(os.path.abspath(__file__))
def undouble(s): return json.loads('"' + s.replace('"', '\\"') + '"') if isinstance(s, str) else s
def enc(s): return s.encode('utf-8', 'surrogatepass')
cases = []
for f in sorted(glob.glob(E + '/html5lib/tokenizer/*.test')):
    d = json.load(open(f))
    for t in d.get('tests', []) + d.get('xmlViolationTests', [])[:0]:
        dbl = t.get('doubleEscaped', False)
        inp = undouble(t['input']) if dbl else t['input']
        out = t['output']
        if dbl:
            def ud(x):
                if isinstance(x, str): return undouble(x)
                if isinstance(x, list): return [ud(y) for y in x]
                if isinstance(x, dict): return {undouble(k): undouble(v) for k, v in x.items()}
                return x
            out = ud(out)
        for st in t.get('initialStates', ['Data state']):
            cases.append((os.path.basename(f), t['description'], st, t.get('lastStartTag', ''), inp, out))
payload = b''.join(st.encode() + b'\n' + last.encode() + b'\n' + str(len(enc(inp))).encode() + b'\n' + enc(inp) + b'\n' for (_, _, st, last, inp, _) in cases)
r = subprocess.run([E + '/tok_run'], input=payload, capture_output=True)
lines = r.stdout.decode('utf-8', 'surrogatepass').splitlines()
def norm(tokens):   # merge adjacent Character tokens, as the expected output does
    o = []
    for t in tokens:
        if t[0] == 'Character' and o and o[-1][0] == 'Character': o[-1] = ['Character', o[-1][1] + t[1]]
        else: o.append(list(t))
    return o
ok = 0; fails = []
for i, (fn, desc, st, last, inp, out) in enumerate(cases):
    got = json.loads(lines[i]) if i < len(lines) else None
    exp = norm(out)
    if got is not None and norm(got) == exp: ok += 1
    else: fails.append((fn, desc, st, inp, exp, got))
print(f"tokenizer: {ok}/{len(cases)} html5lib cases pass")
for fn, desc, st, inp, exp, got in fails[:int(sys.argv[1]) if len(sys.argv) > 1 else 8]:
    print(f"  {fn} | {desc} | {st}\n    input {inp!r}\n    want  {exp}\n    got   {got}")
