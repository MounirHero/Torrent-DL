# v7.83 (c): Streaming - Nuvio come primo servizio
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# sposta Nuvio in testa alla lista dei servizi
s = rep(s, '''            {"Jellyfin", "Media server open source", Color::rgb(0x7b5ea7), "jellyfin", "", "", false},
            {"Emby", "Media server con Premiere", Color::rgb(0x52b54b), "emby", "", "", false},
            {"Xtream", "IPTV Xtream Codes API", Color::rgb(0x5499c7), "xtream", "", "", false},
            {"Stremio", "Addon community", Color::rgb(0x8e44ad), "stremio", "", "", false},
            {"Nuvio", "Streaming on demand", Color::rgb(0x2e86c1), "nuvio", "", "", false},
            {"Kodi", "Remote JSON-RPC", Color::rgb(0x2874a6), "kodi", "", "", false},
        };''', '''            {"Nuvio", "Streaming on demand", Color::rgb(0x2e86c1), "nuvio", "", "", false}, // v7.83: primo
            {"Jellyfin", "Media server open source", Color::rgb(0x7b5ea7), "jellyfin", "", "", false},
            {"Emby", "Media server con Premiere", Color::rgb(0x52b54b), "emby", "", "", false},
            {"Xtream", "IPTV Xtream Codes API", Color::rgb(0x5499c7), "xtream", "", "", false},
            {"Stremio", "Addon community", Color::rgb(0x8e44ad), "stremio", "", "", false},
            {"Kodi", "Remote JSON-RPC", Color::rgb(0x2874a6), "kodi", "", "", false},
        };''')
save('src/concepts/psplay.cpp', s)
print('patch_v783_c_nuvio_first: ok')
