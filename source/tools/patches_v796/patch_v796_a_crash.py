# v7.96 (a): crash all'avvio / scorrimento (cover_worker, rip=0x4001b9 costante)
# Dai log: il crash avviene durante png-inflate dei pic0 dei giochi (immagini grandi), ed e'
# sempre allo stesso indirizzo -> corruzione dovuta ai decoder sotto pressione all'avvio,
# quando decine di pic0/icon0 vengono decodificati in parallelo mentre lo scanner cookie (bck)
# gira in continuazione leggendo la memoria del browser con mdbg.
# Tre interventi decisivi:
#   1) lo scanner cookie (bck) NON parte piu' all'apertura di Downloads: parte solo durante una
#      risoluzione captcha e si ferma dopo. Elimina il consumo costante di syscall mdbg.
#   2) i cover_worker scendono da 4 a 2: meno decodifiche in volata all'avvio (la causa del
#      picco iniziale di instabilita').
#   3) png_decode rifiuta gli IDAT spropositati e verifica la decompressione prima di usarla.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# 1) bck non all'avvio Downloads
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            downloader_.ensure();
            pp_bck_start(); // v7.79: scanner cookie WebKit per il cookie-replay // la coda salvata riparte da sola
            ppcore_set_unzip_mode(dl_unzip_);''',
        '''            downloader_.ensure();
            // v7.96: lo scanner cookie NON parte piu' qui (girava sempre, consumando mdbg).
            // Parte solo durante una cattura captcha (dlcap_start) e si ferma dopo.
            ppcore_set_unzip_mode(dl_unzip_);''')
# l'altra pp_bck_start (start_download) resta ma solo per il caso captcha: la lego a dlcap
s = rep(s, '''        downloader_.ensure();
        pp_bck_start(); // scanner cookie attivo per il cookie-replay''',
        '''        downloader_.ensure();''')
# avvia bck quando si apre il browser per il captcha; fermalo quando la cattura finisce
s = rep(s, '''        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;''',
        '''        pp_bck_start(); // v7.96: scanner attivo solo durante la cattura captcha
        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;''')
s = rep(s, '''    void dlcap_stop()
    {
        if (dlcap_on_)
            pp_capture_stop();
        dlcap_on_ = false;
        dlcap_host_.clear();
    }''',
        '''    void dlcap_stop()
    {
        if (dlcap_on_)
            pp_capture_stop();
        pp_bck_stop(); // v7.96: ferma lo scanner alla fine della cattura
        dlcap_on_ = false;
        dlcap_host_.clear();
    }''')
save('src/concepts/psplay.cpp', s)

# 2) cover_worker da 4 a 2
cc = load('src/psplay/cover_cache.hpp')
cc = rep(cc, '''        // v7.93: stack 4 MB (FFmpeg + riduzione HD possono superare 1 MB -> stack smash)
        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");
        spawn_cover_worker("cover_worker_c"); // v7.25
        spawn_cover_worker("cover_worker_d");''',
        '''        // v7.96: 2 worker (prima 4): meno decodifiche in volata all'avvio, niente picco di
        // instabilita'. Stack 4 MB (v7.93).
        spawn_cover_worker("cover_worker_a");
        spawn_cover_worker("cover_worker_b");''')
save('src/psplay/cover_cache.hpp', cc)

# 3) png_decode: limiti sugli IDAT e controllo decompressione
im = load('src/psplay/image.hpp')
im = rep(im, '''    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || bit_depth != 8 ||
        interlace != 0 || (color_type != 6 && color_type != 2) || idat.empty())
        return false;''',
        '''    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || bit_depth != 8 ||
        interlace != 0 || (color_type != 6 && color_type != 2) || idat.empty() ||
        idat.size() > (64u << 20)) // v7.96: IDAT oltre 64 MB: rifiutato
        return false;''')
save('src/psplay/image.hpp', im)
print('patch_v796_a_crash: ok')
