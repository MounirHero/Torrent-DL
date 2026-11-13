# v8.29 (c): second English pass - queue and payload states, tile features, BIOS and network messages
# Words the first scan did not know (in coda, in pausa, annullato, invio, ...). Same rules: exact
# positions only; not touched: T() pairs, the five-language tables ({"it","en","es","fr","de"}),
# the Italian halves of T(kX, kXi) arrays, debug page names, logs and button-name tables.
import io, os, re, bisect
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
MAP = {
 "prima accensione: in prova": "first start: testing",
 "Invio bin/elf alla console": "Send bin/elf to the console",
 "Invio TCP porta 9020/9021": "TCP send on port 9020/9021",
 "Invio URL dal Web Panel (/api/browse)": "Send a URL from the Web Panel (/api/browse)",
 "Invio a elfldr :9021": "Send to elfldr :9021",
 "sconosciuta": "unknown",
 "/data/ps_play/catalogs, o dal Web Panel (:2124). X su un catalogo scarica ": "/data/ps_play/catalogs, or from the Web Panel (:2124). X on a catalog downloads ",
 "Rete non disponibile": "Network not available",
 "Invio a ": "Sending to ",
 "  (inviato)": "  (sent)",
 "Inviato: ": "Sent: ",
 "In attesa": "Waiting",
 "caricare file direttamente su /data/ps_play oppure ": "upload files straight to /data/ps_play or ",
 "Coda vuota. Aggiungi download dal Payload Store o dallo Shop.": "Empty queue. Add downloads from the Payload Store or the Shop.",
 "in coda": "queued",
 "analisi link...": "checking link...",
 "in download": "downloading",
 "  \\xC2\\xB7  ancora ": "  \\xC2\\xB7  still ",
 "BIOS trovato in ": "BIOS found in ",
 "BIOS PS2 trovato in /data/PCSX2/bios": "PS2 BIOS found in /data/PCSX2/bios",
 "BIOS PS2 mancante: /data/PCSX2/bios (serve PS5SX2)": "PS2 BIOS missing: /data/PCSX2/bios (PS5SX2 needs it)",
 "rete non disponibile": "network not available",
 "non ancora nota": "not known yet",
 "Contenuto vuoto": "Empty content",
 "PS Play (update in download)": "PS Play (downloading update)",
 "In pausa:  ": "Paused:  ",
 "in pausa": "paused",
 "annullato": "canceled",
 "Annullato: ": "Canceled: ",
 "si guarda mentre scarica  \\xC2\\xB7  file in /data/ps_play/downloads": "watch while it downloads  \\xC2\\xB7  files in /data/ps_play/downloads",
 "IN INVIO": "SENDING",
 "IN DOWNLOAD": "DOWNLOADING",
 "AGGIORNA": "UPDATE",
 "Invio": "Send",
 "Aggiorna il catalogo": "Refresh the catalog",
 "Coda piena (16 payload)": "Queue full (16 payloads)",
 "Coda vuota": "Empty queue",
 " (in invio ": " (sending ",
 "vuoto": "empty",
 "Svuota cache traduzioni": "Clear translation cache",
 "Utile dopo aver cambiato lingua": "Useful after changing language",
}
s = load('src/concepts/psplay.cpp')
ok = set()
for m in re.finditer(r'\bT\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+),\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', s):
    for g in (1, 2):
        for lm in re.finditer(r'"(?:[^"\\]|\\.)*"', m.group(g)): ok.add(m.start(g) + lm.start())
lines = s.split('\n'); starts = []; off = 0
for l in lines: starts.append(off); off += len(l) + 1
edits = []
five = re.compile(r'^\s*\{"(?:[^"\\]|\\.)*", "(?:[^"\\]|\\.)*", "(?:[^"\\]|\\.)*", "(?:[^"\\]|\\.)*", "(?:[^"\\]|\\.)*"\}')
for m in re.finditer(r'"(?:[^"\\]|\\.)*"', s):
    if m.start() in ok: continue
    ln = bisect.bisect_right(starts, m.start()) - 1; line = lines[ln]
    if line.strip().startswith(('//', '*', '/*', '#')): continue
    if re.search(r'(PPL_|plog\(|crumb\(|fprintf\(|ui::Button::|SCREEN_|const kHi|const kIt|const kAccIt)', line) or five.match(line): continue
    t = m.group(0)[1:-1]
    if t in MAP: edits.append((m.start() + 1, m.end() - 1, MAP[t]))
for a, b, en in sorted(edits, reverse=True): s = s[:a] + en + s[b:]
save('src/concepts/psplay.cpp', s)
print('patch_v829_c_english2: ok (%d strings)' % len(edits))
