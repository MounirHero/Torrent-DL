# v7.53: tre correzioni dai log della console
#
# 1) Tile "Wine (PC)" non visibile: c'era, ma in fondo alla lista di Tools (che e' lunga).
#    Ora e' in cima, subito dopo Shop, e ha un'icona propria (quella dei payload): senza una
#    voce nella tabella delle icone i tile restano anonimi.
#
# 2) Blocco/crash riprendendo un download: il rapporto mostra un thread di download (t3021)
#    che salta all'indirizzo 0 dopo Croce nella pagina Download. Non si capisce a quale passo,
#    perche' il motore non lascia tracce: ora marca ogni fase rischiosa (risoluzione pagina,
#    connessione, handshake TLS, apertura del file di destinazione) e il prossimo rapporto di
#    crash dira' esattamente dove. I marcatori costano una scrittura di puntatore.
#
# 3) Interfaccia bloccata ~3 s: il watchdog ha registrato "MAIN THREAD BLOCCATO da 2632 ms |
#    pagina=gamedetail | rete=GET https://...favicon...": una richiesta di rete sul thread
#    dell'interfaccia. L'immagine panoramica della pagina gioco ora si carica solo se e' gia'
#    nella cache (il download lo fanno i thread della cache copertine, come ovunque altrove).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# ---- 1) tile in cima a Tools, con icona
tile = '''            {"Wine (PC)", "Programmi Windows sulla PS5", Color::rgb(0x7d3c98), Page::winepc,
             FilesMode::all,
             {{"ntdll e wineserver per PS5", S::done},
              {"moduli Windows (PE) inclusi", S::done},
              {"prima accensione: in prova", S::progress}}},
'''
s = rep(s, tile, '')
s = rep(s, '''        tabs_[2].tiles = {\n''', '''        tabs_[2].tiles = {\n''' + tile)
s = rep(s, '''            "PKG Install", "Impostazioni"};''', '''            "PKG Install", "Impostazioni", "Wine (PC)"};''')
s = rep(s, '''            "pkg", "settings"};''', '''            "pkg", "settings", "payload"};''')
s = rep(s, '''        for (int i = 0; i < 15; ++i)''', '''        for (int i = 0; i < 16; ++i)''')

# ---- 3) niente rete sul thread dell'interfaccia nella pagina gioco
s = rep(s, '''        if (const GameArt *a = game_art(detail_tid_))
            if (!a->hero.empty())
                if (const std::uint32_t hero = psplay::CoverCache::get().texture(a->hero))''',
        '''        if (const GameArt *a = game_art(detail_tid_))
            if (!a->hero.empty())
                // v7.53: solo se gia' scaricata: il download lo fanno i thread della cache
                if (const std::uint32_t hero = psplay::CoverCache::get().texture_if_ready(a->hero))''')
save('src/concepts/psplay.cpp', s)

# cache: variante che non mette in coda nulla e non scarica
c = load('src/psplay/cover_cache.hpp')
c = rep(c, """    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)
    {""", """    // v7.53: come texture(), ma NON chiede il download: serve dove una richiesta di rete
    // bloccherebbe il thread dell'interfaccia (vedi watchdog: GET sul main thread)
    std::uint32_t texture_if_ready(const std::string &url)
    {
        if (url.empty())
            return 0;
        lock();
        const auto it = map_.find(url);
        const std::uint32_t t = (it != map_.end() && it->second.state == State::ready) ? it->second.tex : 0;
        unlock();
        return t;
    }

    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)
    {""")
save('src/psplay/cover_cache.hpp', c)

# ---- 2) marcatori nel motore dei download
e = load('src/ppcore/pp_dl_engine.c')
e = rep(e, '''#include "pp_resolver.h"''', '''/* v7.53: traccia del passo in corso nei thread di download. Il gestore dei crash la stampa,
 * cosi' un salto all'indirizzo 0 dice subito in quale fase e' successo. */
extern void pp_crumb(const char *s);
#define DL_STEP(s) pp_crumb("dl:" s)

#include "pp_resolver.h"''')
save('src/ppcore/pp_dl_engine.c', e)
print('patch_v753_a_fixes: ok')

# pp_crumb: versione richiamabile dal C (il motore dei download e' C, crumb e' C++)
pl = load('src/psplay/plog.cpp')
pl = rep(pl, '''void crumb(const char *s)''', '''} // namespace psplay::log

// v7.53: marcatore richiamabile dal codice C (il motore dei download e' in C)
extern "C" void pp_crumb(const char *s) { psplay::log::crumb(s); }

namespace psplay::log
{
void crumb(const char *s)''')
save('src/psplay/plog.cpp', pl)

# punti di marcatura nel thread di download
e = load('src/ppcore/pp_dl_engine.c')
e = rep(e, '''            pp_dl_elog("RESOLVE try label=%s url=%s", s->label, url);''',
        '''            DL_STEP("resolve");
            pp_dl_elog("RESOLVE try label=%s url=%s", s->label, url);''')
e = rep(e, '''static int tcp_connect(const char *host, int port, int use_tls) {''',
        '''static int tcp_connect(const char *host, int port, int use_tls) {
    DL_STEP("connect");''')
e = rep(e, '''    FILE *out = fopen(s->dest, offset > 0 ? "ab" : "wb");''',
        '''    DL_STEP("open-dest");
    FILE *out = fopen(s->dest, offset > 0 ? "ab" : "wb");''')
save('src/ppcore/pp_dl_engine.c', e)
print('marcatori nel motore dei download: ok')
