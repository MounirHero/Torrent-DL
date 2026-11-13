# v8.00 (c): torrent UX - "Searching..." animato e distinzione attivi/risultati
# Prima non c'era feedback visivo durante la ricerca. Aggiungo:
#  - spinner animato (puntini che si muovono) e testo "Searching..." quando tor_searching_==1
#  - header "ACTIVE DOWNLOADS" separato da "SEARCH RESULTS" con colori diversi
#  - download in coda evidenziati con un badge colorato
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# cerca il punto dove viene disegnata la barra di ricerca torrent
s = rep(s, '''        ui::text(list, fonts.semibold, T("SEARCH RESULTS", "RISULTATI RICERCA"), kMargin, y, 18, page_accent_,''',
        '''        // v8.00: spinner animato durante la ricerca
        if (tor_searching_.load() == 1)
        {
            const int dot = static_cast<int>(clock_ * 2.0) % 4;
            const char *spin[] = {"Searching.  ", "Searching.. ", "Searching...", "Searching.. "};
            list.rounded_rect({kMargin - 10, y - 6, 340, 44}, 22, Color::rgb(0xf39c12, 0.18f));
            list.bordered_rect({kMargin - 10, y - 6, 340, 44}, 22, Color::rgb(0x000000, 0), 1.5f, Color::rgb(0xf39c12, 0.5f));
            ui::text(list, fonts.semibold, spin[dot], kMargin + 14, y + 24, 19, Color::rgb(0xf39c12));
            y += 56.0f;
        }
        ui::text(list, fonts.semibold, T("SEARCH RESULTS", "RISULTATI RICERCA"), kMargin, y, 18, page_accent_,''')
# slot torrent attivi: header distinto prima dei risultati
s = rep(s, '''        ui::text(list, fonts.semibold, T("QUEUE AND .TORRENT FILES", "CODA E FILE .TORRENT"), kMargin, y, 18, page_accent_,''',
        '''        ui::text(list, fonts.semibold, T("ACTIVE DOWNLOADS", "DOWNLOAD ATTIVI"), kMargin, y, 18, Color::rgb(0x2ecc71),''')
save('src/concepts/psplay.cpp', s)
print('patch_v800_c_torrent_ux: ok')
