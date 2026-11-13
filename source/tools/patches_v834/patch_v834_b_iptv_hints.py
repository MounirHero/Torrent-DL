# v8.34 (b): IPTV footer hints match the new behaviour (they still spoke of the preview, partly in
# Italian) and list the v8.17 keys (Square favourite, R2 TV guide).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            add(B::dpad, T("Channels", "Canali"));
            add(B::cross, iptv_preview_ ? "Cambia canale" : "Anteprima");
            if (iptv_preview_)
                add(B::options, T("Fullscreen", "Schermo intero"));
            add(B::triangle, T("Refresh guide", "Aggiorna guida"));
            add(B::circle, iptv_preview_ ? "Ferma anteprima" : "Back");''', '''            add(B::dpad, T("Channels", "Canali"));
            add(B::cross, T("Watch", "Guarda"));                       // v8.34: straight to full screen
            add(B::square, T("Favourite", "Preferito"));               // v8.17
            add(B::r2, T("TV guide", "Guida TV"));                     // v8.17
            add(B::triangle, T("Refresh guide", "Aggiorna guida"));
            add(B::circle, T("Back", "Indietro"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v834_b_iptv_hints: ok')
