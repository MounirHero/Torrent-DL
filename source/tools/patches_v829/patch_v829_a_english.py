# v8.29 (a): English everywhere by default
# A scan of every interface source found Italian text shown to the user with no English version
# (outside the T("English", "Italiano") pairs): home tile descriptions, keyboard keys (SPACE, SEARCH,
# CLOSE), CONFIRM/BACK, file manager labels, Payload Hub (INSTALLED, downloading...), Stremio,
# torrent, IPTV, PKG and network error messages, and more. Each one is replaced with English at the
# exact position the scan found (never a global search-and-replace, which would also break the
# Italian half of existing T() pairs). Not touched: the tables that recognise button names inside
# hints (they must also understand Italian words), log-only messages, a demo-script key and a French
# entry of a multi-language table. Strings: it_strings.json; translations: it_en_table.py.
import io, os, re, json, bisect, glob
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
exec(open(os.path.join(HERE, 'it_en_table.py'), encoding='utf-8').read())
UNIQ = json.load(open(os.path.join(HERE, 'it_strings.json'), encoding='utf-8'))
IDX = {t: i for i, t in enumerate(UNIQ)}
STRONG = re.compile(r"(\b(della|delle|dello|degli|nel|nella|sulla|nessun[ao]?|impossibile|caricamento|scaricando|scaricato|installato|installata|installazione|chiudi|indietro|cerca|attivo|attiva|spento|spenta|salvato|eliminato|riprendi|sottotitoli|impostazioni|errore|completato|completata|annulla|conferma|giochi|gioco|libreria|preferiti|aggiornamento|tutti|nuovo|nuova|questo|questa|premi|scegli|seleziona|cartella|velocit|riproduzione|avvia|spazio|liberi|memoria|dimensione|attendi|pronto|quadrato|triangolo|croce|cerchio|scansione|richiesta|fallit[oa]|riprova|telefono|dispositivo|canali|griglia|copia|incolla|tutto|programmi)\b|[àèìòù]|e'\b)", re.I)
def fix(path):
    s = io.open(path, encoding='utf-8').read()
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
        if line.strip().startswith(('//', '*', '/*', '#')): continue
        if re.search(r'(PPL_[IWED]|plog\(|crumb\(|log::|fprintf\(|static_assert|elog\(|PLOG|ui::Button::|Direction::none, ")', line): continue
        t = m.group(0)[1:-1]
        if '\n' in t or len(t) < 3 or not STRONG.search(t): continue
        i = IDX.get(t)
        if i is None or i not in EN: continue
        en = EN[i]
        dot = re.search(r'\\+x[cC]2\\+x[bB]7', t)
        en = en.replace('DOT', dot.group(0) if dot else '\\xC2\\xB7')
        en = en.replace('Q', '\\"') if '\\"' in t else en
        edits.append((m.start() + 1, m.end() - 1, en))
    for a, b, en in sorted(edits, reverse=True): s = s[:a] + en + s[b:]
    io.open(path, 'w', encoding='utf-8').write(s)
    return len(edits)
tot = 0
for f in ['src/concepts/psplay.cpp'] + sorted(glob.glob(os.path.join(ROOT, 'src/psplay/*.hpp')) + glob.glob(os.path.join(ROOT, 'src/psplay/*.cpp'))):
    p = f if f.startswith('/') else os.path.join(ROOT, f)
    if p.endswith(('plog.cpp', 'log.hpp')): continue
    tot += fix(p)
print('patch_v829_a_english: ok (%d strings)' % tot)
