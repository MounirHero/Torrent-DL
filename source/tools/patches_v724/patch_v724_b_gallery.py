# v7.24: Galleria - l'app si bloccava aprendo una cartella con tante foto.
# Dai log (crash_last: pagina gallery, SIGILL con rsp=0 durante njDecode di una foto USB):
# la griglia dell'album chiamava psplay::load_texture(foto) = decodifica a PIENA risoluzione
# sul thread UI per ogni foto visibile (fino a 15, file fino a 8 MB -> ~100 MB RGBA l'una).
# La pagina degli album usava gia' la CoverCache (per questo "sembrava ok").
#  - griglia: miniature dalla CoverCache (thread secondari, ridotte a 360 px), segnaposto
#    finche' non sono pronte; le foto vicine allo schermo vengono pre-caricate
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''                const std::uint32_t thumb =
                    big ? psplay::load_texture("/app0/assets/icons/gallery.jpg")
                        : psplay::load_texture(full);
                if (thumb)
                    list.image(thumb, r.inset(2), gfx::kFullUv, kWhite, 12.0f);''',
        '''                // v7.24: miniatura asincrona e ridotta (prima decodifica piena sul thread UI)
                const std::uint32_t thumb =
                    big ? psplay::load_texture("/app0/assets/icons/gallery.jpg")
                        : psplay::CoverCache::get().texture(full);
                if (thumb)
                    list.image(thumb, r.inset(2), gfx::kFullUv, kWhite, 12.0f);
                else if (!big)
                    list.rounded_rect(r.inset(2), 12, kWhite.with_alpha(0.04f)); // in caricamento''')
save('src/concepts/psplay.cpp', s)
print('patch_v724_b_gallery: ok')
