# runs the WPT / html5lib tree-construction tests against ppengine's tree builder
import glob, subprocess, sys, os
E = os.path.dirname(os.path.abspath(__file__))
def parse_dat(path):
    # a test starts at "#data" (or "#description" just before it) after a blank line; "#document" ends at the blank line
    lines = open(path, encoding='utf-8', errors='surrogateescape', newline='').read().split('\n')
    tests = []; cur = None; sec = None
    for i, ln in enumerate(lines):
        starts = ln in ('#data', '#description') and (i == 0 or lines[i - 1] == '') and (sec in (None, 'document', 'description') or cur is None)
        if starts and not (ln == '#data' and sec == 'description'):
            if cur: tests.append(cur)
            cur = {}; sec = ln[1:]; cur[sec] = []; continue
        if cur is None: continue
        if ln in ('#data', '#errors', '#new-errors', '#document-fragment', '#script-off', '#script-on', '#document', '#description'):
            sec = ln[1:]; cur.setdefault(sec, []); continue
        cur.setdefault(sec, []).append(ln)
    if cur: tests.append(cur)
    out = []
    for p in tests:
        if 'data' not in p or 'document' not in p: continue
        doc = p['document']
        while doc and doc[-1] == '': doc = doc[:-1]
        frag = p['document-fragment'][0].strip() if p.get('document-fragment') else ''
        out.append(('\n'.join(p['data']), frag, ('script-off' in p, 'script-on' in p), '\n'.join(doc)))
    return out
cases = []
for f in sorted(glob.glob(E + '/html5lib/tree/*.dat')):
    for data, frag, (off, on), doc in parse_dat(f):
        scripting = '0' if off else '1'
        cases.append((os.path.basename(f), data, frag, scripting, doc))
def enc(s): return s.encode('utf-8', 'surrogateescape')
payload = b''.join(frag.encode() + b'\n' + scr.encode() + b'\n' + str(len(enc(d))).encode() + b'\n' + enc(d) + b'\n' for (_, d, frag, scr, _) in cases)
r = subprocess.run([E + '/tree_run'], input=payload, capture_output=True, timeout=120)
outs = r.stdout.decode('utf-8', 'surrogateescape').split('\x01END\n')
ok = 0; fails = []
for i, (fn, d, frag, scr, doc) in enumerate(cases):
    got = outs[i].rstrip('\n') if i < len(outs) else '<no output>'
    if got == doc: ok += 1
    else: fails.append((fn, d, frag, doc, got))
print(f"tree construction: {ok}/{len(cases)} cases pass" + ('' if r.returncode == 0 else f'  (runner exit {r.returncode})'))
by = {}
for f in fails: by[f[0]] = by.get(f[0], 0) + 1
print('  failures by file:', ', '.join(f'{k} {v}' for k, v in sorted(by.items(), key=lambda x: -x[1])[:14]))
for fn, d, frag, doc, got in fails[:int(sys.argv[1]) if len(sys.argv) > 1 else 3]:
    print(f"--- {fn} {('[fragment ' + frag + ']') if frag else ''}\n  data: {d[:120]!r}\n  want:\n{doc}\n  got:\n{got}")
