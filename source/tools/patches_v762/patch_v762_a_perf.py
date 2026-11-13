# v7.62: misure per i rallentamenti di Shop e Download
# Segnalati: l'app rallenta e si "incanta" scorrendo i cataloghi, e quando si avvia un download
# con altri download fermi rimasti dai riavvii. Nei log della v7.61 non c'e' nessun fotogramma
# lento ne' blocco registrato, e nel codice non c'e' una causa certa: invece di correggere a
# caso, si misura.
#  - Shop, scheda gioco, Download: ogni 10 s una riga [perf] con fotogramma medio e peggiore e
#    quanti fotogrammi superano 33 ms (sotto la soglia del watchdog, ma visibili come scatti)
#  - Downloader::add: se l'accodamento nel motore dura piu' di 50 ms, riga [dl] con la durata
#    (il motore prende un lucchetto globale condiviso con i thread di download)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''',
        '''        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker
        if (page_ == Page::shop || page_ == Page::shopitem || page_ == Page::downloads) // v7.62
        {
            perf_t_ += dt;
            perf_sum_ += dt;
            perf_max_ = std::max(perf_max_, dt);
            ++perf_n_;
            perf_slow_ += dt > 0.033f ? 1 : 0;
            if (perf_t_ >= 10.0f)
            {
                PPL_I("perf", "pagina %s: fotogramma medio %.1f ms, peggiore %.0f ms, %d su %d oltre 33 ms",
                      page_name(page_), 1000.0f * perf_sum_ / std::max(1, perf_n_), 1000.0f * perf_max_, perf_slow_,
                      perf_n_);
                perf_t_ = perf_sum_ = perf_max_ = 0.0f;
                perf_n_ = perf_slow_ = 0;
            }
        }''')
s = rep(s, '''    std::string wine_trace_;             // v7.61: passi dentro Wine''', '''    std::string wine_trace_;             // v7.61: passi dentro Wine
    float perf_t_ = 0.0f, perf_sum_ = 0.0f, perf_max_ = 0.0f; // v7.62: misure Shop/Download
    int perf_n_ = 0, perf_slow_ = 0;''')
save('src/concepts/psplay.cpp', s)

d = load('src/psplay/download.hpp')
d = rep(d, '''        ensure();
        const int id = pp_dl_add_ex(url.c_str(), kDir(), nullptr, name.c_str(), "APP", 1);''', '''        ensure();
        const auto t0 = std::chrono::steady_clock::now(); // v7.62: durata dell'accodamento
        const int id = pp_dl_add_ex(url.c_str(), kDir(), nullptr, name.c_str(), "APP", 1);
        const long ms = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::steady_clock::now() - t0).count());
        if (ms > 50)
            PPL_W("dl", "accodamento lento: %ld ms per %s (lucchetto del motore occupato)", ms, name.c_str());''')
if '#include <chrono>' not in d:
    d = d.replace('#pragma once', '#pragma once\n#include <chrono>', 1)
save('src/psplay/download.hpp', d)
print('patch_v762_a_perf: ok')
