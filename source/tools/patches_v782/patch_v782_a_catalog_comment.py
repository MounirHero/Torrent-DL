# v7.82 (a): pulisce il commento obsoleto in load_shop_catalogs e il messaggio
# "Nessun catalogo" (citavano i sei nomi fissi, non piu' veri dopo v7.81). Nessun file
# viene mai cancellato: la riga che lo faceva e' gia' sparita in v7.81.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        // v7.60: nessun catalogo integrato ne' lista predefinita. Solo i file dell'utente, con
        // questi nomi (maiuscole indifferenti), nella cartella dati o su chiavetta.''',
        '''        // v7.82: nessun catalogo integrato. Solo i file .json dell'utente, con QUALSIASI nome,
        // nella cartella dati o su chiavetta. Nessun file viene mai cancellato dall'app.''')
# messaggio "Nessun catalogo": non piu' nomi fissi
s = rep(s, '''                              ? T("No catalogs. Put your own in /data/ps_play/catalogs (or catalogs on a USB drive) named "
                                  "PS5.json, PS4.json, PS3.json, PS2.json, PS1.json or EVOX.json.",
                                  "Nessun catalogo. Metti i tuoi in /data/ps_play/catalogs (o in catalogs sulla chiavetta) "
                                  "con questi nomi: PS5.json, PS4.json, PS3.json, PS2.json, PS1.json o EVOX.json.")''',
        '''                              ? T("No catalogs. Put your .json catalog files in /data/ps_play/catalogs "
                                  "(or in a catalogs folder on a USB drive). Any filename works.",
                                  "Nessun catalogo. Metti i tuoi file .json in /data/ps_play/catalogs "
                                  "(o nella cartella catalogs su chiavetta). Va bene qualsiasi nome.")''')
save('src/concepts/psplay.cpp', s)
print('patch_v782_a_catalog_comment: ok')
