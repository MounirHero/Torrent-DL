# v7.92 (a): internazionalizzazione - tutte le stringhe visibili in T("en","it")
# Il sistema usa T(en,it): l'inglese e' il testo base (default) e la chiave per le altre
# lingue; scegliendo italiano nelle impostazioni si ottiene la traduzione. Molte stringhe
# erano scritte in una sola lingua: le avvolgo in T(...) con inglese come base.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
pairs = [
    ('fonts.semibold, "Ricerca"',                       'fonts.semibold, T("Search", "Ricerca")'),
    ('fonts.regular, "Title ID trovati in /user/app"',  'fonts.regular, T("Title IDs found in /user/app", "Title ID trovati in /user/app")'),
    ('fonts.regular, "Dati condivisi: /data/ps_play"',  'fonts.regular, T("Shared data: /data/ps_play", "Dati condivisi: /data/ps_play")'),
    ('fonts.semibold, "DALLA CRONOLOGIA"',              'fonts.semibold, T("FROM HISTORY", "DALLA CRONOLOGIA")'),
    ('s.online ? "online" : "offline"',                 's.online ? T("online", "online") : T("offline", "offline")'),
    ('fonts.semibold, "DAL TELEFONO"',                  'fonts.semibold, T("FROM PHONE", "DAL TELEFONO")'),
    ('fonts.semibold, "RISULTATI RICERCA"',             'fonts.semibold, T("SEARCH RESULTS", "RISULTATI RICERCA")'),
    ('d.connected ? "X: DISCONNETTI" : "X: CONNETTI"',  'd.connected ? T("X: DISCONNECT", "X: DISCONNETTI") : T("X: CONNECT", "X: CONNETTI")'),
    ('fonts.regular, "Carico liste, link remoti e account Xtream..."', 'fonts.regular, T("Loading lists, remote links and Xtream accounts...", "Carico liste, link remoti e account Xtream...")'),
    ('fonts.regular, "Buffering..."',                   'fonts.regular, T("Buffering...", "Buffering...")'),
    ('("Dopo: " + next)',                               '(std::string(T("Next: ", "Dopo: ")) + next)'),
    ('fonts.semibold, "Guarda"',                        'fonts.semibold, T("Watch", "Guarda")'),
    ('fonts.semibold, "VIDEO OPTIONS"',                 'fonts.semibold, T("VIDEO OPTIONS", "OPZIONI VIDEO")'),
    ('fonts.semibold, "Invia"',                         'fonts.semibold, T("Send", "Invia")'),
    ('fonts.semibold, "RICEVITORE"',                    'fonts.semibold, T("RECEIVER", "RICEVITORE")'),
    ('fonts.semibold, "SERVER E RENDERER IN RETE"',     'fonts.semibold, T("NETWORK SERVERS AND RENDERERS", "SERVER E RENDERER IN RETE")'),
    ('"MEDIA RECENTI \\xE2\\x80\\x94 CASTA AL RENDERER"', 'T("RECENT MEDIA \\xE2\\x80\\x94 CAST TO RENDERER", "MEDIA RECENTI \\xE2\\x80\\x94 CASTA AL RENDERER")'),
    ('fonts.regular, "CAST", row.x',                    'fonts.regular, T("CAST", "CASTA"), row.x'),
    ('fonts.regular, "Backup verso /data/ps_play/saves in integrazione"', 'fonts.regular, T("Backup to /data/ps_play/saves being integrated", "Backup verso /data/ps_play/saves in integrazione")'),
    ('fonts.regular, "foto"',                           'fonts.regular, T("photo", "foto")'),
    ('fonts.semibold, "EMULATOR"',                      'fonts.semibold, T("EMULATOR", "EMULATORE")'),
    ('ps2 ? "PS5SX2 Installer"',                        'ps2 ? T("PS5SX2 Installer", "PS5SX2 Installer")'),
    ('"Dati in /data/ps_play \\xC2\\xB7 O: torna"',      'T("Data in /data/ps_play \\xC2\\xB7 O: back", "Dati in /data/ps_play \\xC2\\xB7 O: torna")'),
    ('fonts.regular, "QR: aggiungi addon dal telefono"', 'fonts.regular, T("QR: add addon from phone", "QR: aggiungi addon dal telefono")'),
    ('fonts.semibold, "AGGIUNGI DAL TELEFONO"',         'fonts.semibold, T("ADD FROM PHONE", "AGGIUNGI DAL TELEFONO")'),
    ('fonts.semibold, "CARICA PAYLOAD DAL TELEFONO"',   'fonts.semibold, T("UPLOAD PAYLOAD FROM PHONE", "CARICA PAYLOAD DAL TELEFONO")'),
    ('fonts.regular, "ANTEPRIMA"',                      'fonts.regular, T("PREVIEW", "ANTEPRIMA")'),
    ('"X: play/pausa  \\xC2\\xB7  </>: -10s/+10s  \\xC2\\xB7  O: esci"', 'T("X: play/pause  \\xC2\\xB7  </>: -10s/+10s  \\xC2\\xB7  O: exit", "X: play/pausa  \\xC2\\xB7  </>: -10s/+10s  \\xC2\\xB7  O: esci")'),
]
done = 0
for old, new in pairs:
    if s.count(old) == 1:
        s = s.replace(old, new); done += 1
    else:
        print("  ATTENZIONE, %d occorrenze: %s" % (s.count(old), old[:60]))
save('src/concepts/psplay.cpp', s)
print('patch_v792_a_i18n: ok (%d/%d)' % (done, len(pairs)))
