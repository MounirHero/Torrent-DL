# v8.63 (a): English everywhere, second pass. The v8.29 detector looked for Italian sentences; short labels and
# single words ("Emulatori", "Strumenti", "Galleria", "Interfaccia e coda", ...) slipped through - that is what the
# Emulators and Payload Hub pages still showed. A wider scan (Italian UI vocabulary, English-homograph words such as
# video/audio/file/server excluded) found 200 strings outside T(); 197 are translated (it_strings.json +
# it_en_table.py; 3 Spanish/German entries of a multi-language table are left). Same rules as v8.29: replaced only
# at the exact positions found, never inside T() pairs, comments or log calls.
import io, os, re, json, bisect, glob
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
exec(open(os.path.join(HERE, 'it_en_table.py'), encoding='utf-8').read())
UNIQ = json.load(open(os.path.join(HERE, 'it_strings.json'), encoding='utf-8'))
IDX = {t: i for i, t in enumerate(UNIQ)}
SKIP = re.compile(r'(PPL_[IWED]|plog\(|crumb\(|log::|fprintf\(|static_assert|elog\(|PLOG|ui::Button::|Direction::none, "|kPageNames|is_hint_word|kBtnWords)')
def fix(p):
    s = io.open(p, encoding='utf-8').read()
    ok = set()
    for m in re.finditer(r'\bT\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+),\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', s):
        for g in (1, 2):
            for lm in re.finditer(r'"(?:[^"\\]|\\.)*"', m.group(g)): ok.add(m.start(g) + lm.start())
    lines = s.split('\n'); starts = []; off = 0
    for l in lines: starts.append(off); off += len(l) + 1
    edits = []
    for m in re.finditer(r'"(?:[^"\\]|\\.)*"', s):
        if m.start() in ok: continue
        ln = bisect.bisect_right(starts, m.start()) - 1; line = lines[ln]
        before = line[:m.start() - starts[ln]]
        if '//' in before.replace('"//', '').replace('://', ''): continue
        if line.strip().startswith(('//', '*', '/*', '#')) or SKIP.search(line): continue
        t = m.group(0)[1:-1]
        i = IDX.get(t)
        if i is None or i not in EN: continue
        edits.append((m.start() + 1, m.end() - 1, EN[i]))
    for a, b, en in sorted(edits, reverse=True): s = s[:a] + en + s[b:]
    io.open(p, 'w', encoding='utf-8').write(s)
    return len(edits)
tot = 0
for f in ['src/concepts/psplay.cpp'] + sorted(glob.glob(os.path.join(ROOT, 'src/psplay/*.hpp')) + glob.glob(os.path.join(ROOT, 'src/psplay/*.cpp'))):
    p = f if f.startswith('/') else os.path.join(ROOT, f)
    if p.endswith(('plog.cpp', 'log.hpp')): continue
    tot += fix(p)
print('patch_v863_a_english: ok (%d replacements)' % tot)
