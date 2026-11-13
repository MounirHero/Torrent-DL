# v7.92 (d): stringhe residue in T("en","it")
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
pairs = [
 ('= "Connettiti prima a un renderer dalla lista sopra"', '= T("Connect to a renderer from the list above first", "Connettiti prima a un renderer dalla lista sopra")'),
 ('" (" + std::to_string(refused) + " rifiutati: cartella dentro se stessa)"', 'std::string(" (") + std::to_string(refused) + T(" refused: folder inside itself)", " rifiutati: cartella dentro se stessa)")'),
 ('ok ? "Cartella creata: " + name : "Cartella non creata ("', 'ok ? T("Folder created: ", "Cartella creata: ") + name : std::string(T("Folder not created (", "Cartella non creata ("))'),
 ('files_cwd_.empty() ? "Indietro" : "Su"', 'files_cwd_.empty() ? T("Back", "Indietro") : T("Up", "Su")'),
 ('ph_.in_queue(path) ? "Aggiunto alla coda (salvata in config.txt)" : "Tolto dalla coda"', 'ph_.in_queue(path) ? T("Added to the queue (saved in config.txt)", "Aggiunto alla coda (salvata in config.txt)") : T("Removed from the queue", "Tolto dalla coda")'),
 ('stream_filtered_ ? "Tutti i titoli" : "Indietro"', 'stream_filtered_ ? T("All titles", "Tutti i titoli") : T("Back", "Indietro")'),
]
done = 0
for old, new in pairs:
    c = s.count(old)
    if c == 1: s = s.replace(old, new); done += 1
    else: print("  %d occorrenze: %s" % (c, old[:55]))
# "Ferma coda"/"Avvia coda" compaiono 2 volte identiche: traduci entrambe
s = s.replace('ph_.queue_running() ? "Ferma coda" : "Avvia coda"',
              'ph_.queue_running() ? T("Stop queue", "Ferma coda") : T("Start queue", "Avvia coda")')
save('src/concepts/psplay.cpp', s)
print('patch_v792_d_rest: ok (%d/%d + code coda)' % (done, len(pairs)))
