# v7.54: il tile "Wine (PC)" finalmente sulla home
# La scheda che si vede sulla home, "Media & tools", NON e' la lista costruita all'avvio
# (tabs_[2] "Tools"): viene svuotata e RICOSTRUITA dopo il caricamento delle app installate
# (tm.tiles, gruppi "Strumenti" e "Sistema"). Le v7.51 e v7.53 aggiungevano il tile alla lista
# che la home non mostra mai. Ora e' nella lista vera, nel gruppo "Strumenti", accanto a
# Torrent e Web Browser.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        tm.tiles.push_back({"Web Browser", "Cronologia web e apertura via QR",
                            Color::rgb(0xaf7ac5), Page::browser, FilesMode::all,
                            {{"Cronologia reale", d}, {"Invio URL dal Web Panel", d}}, "Strumenti", ""});''',
        '''        tm.tiles.push_back({"Web Browser", "Cronologia web e apertura via QR",
                            Color::rgb(0xaf7ac5), Page::browser, FilesMode::all,
                            {{"Cronologia reale", d}, {"Invio URL dal Web Panel", d}}, "Strumenti", ""});
        // v7.54: Wine, nella lista che la home mostra davvero (questa viene ricostruita qui)
        tm.tiles.push_back({"Wine (PC)", "Programmi Windows sulla PS5", Color::rgb(0x7d3c98),
                            Page::winepc, FilesMode::all,
                            {{"ntdll e wineserver per PS5", d}, {"Moduli Windows (PE) inclusi", d}},
                            "Strumenti", ""});''')
save('src/concepts/psplay.cpp', s)
print('patch_v754_a_wine_tile: ok')
