import json, subprocess, os, sys
D = os.path.dirname(os.path.abspath(__file__))
tot = ok = 0
for d in ['doc1', 'doc2']:
    ref = json.load(open(f'{D}/ref_{d}.json'))
    ours = json.loads(subprocess.run([D + '/sel_run', f'{D}/{d}.html', D + '/selectors.txt'], capture_output=True, text=True).stdout)
    for k, v in ref.items():
        tot += 1
        if ours.get(k) == v: ok += 1
        else: print(f'  {d} {k!r:48} ref {str(v)[:60]:60} ours {str(ours.get(k))[:60]}')
print(f'selectors vs reference: {ok}/{tot}')
