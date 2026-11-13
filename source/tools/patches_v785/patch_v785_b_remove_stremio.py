# v7.85 (b): rimuove il servizio "Stremio" dalla pagina Streaming
# Nuvio e' gia' un addon Stremio (vedi v7.30) e copre lo stesso uso: il tile Stremio separato
# e' ridondante. Si toglie solo dalla lista dei servizi mostrati; il motore stremio (usato da
# Nuvio) resta intatto.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {"Stremio", "Addon community", Color::rgb(0x8e44ad), "stremio", "", "", false},
            {"Kodi", "Remote JSON-RPC", Color::rgb(0x2874a6), "kodi", "", "", false},''',
        '''            {"Kodi", "Remote JSON-RPC", Color::rgb(0x2874a6), "kodi", "", "", false},''')
# aggiorna i sottotitoli dei tile che elencano i servizi (tolgono "Stremio,")
s = s.replace('"Stremio, Nuvio, Kodi, Emby, Xtream, Jellyfin"', '"Nuvio, Kodi, Emby, Xtream, Jellyfin"')
save('src/concepts/psplay.cpp', s)
print('patch_v785_b_remove_stremio: ok')
