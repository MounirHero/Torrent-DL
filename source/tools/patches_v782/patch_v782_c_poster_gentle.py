# v7.82 (c): poster del catalogo gentili durante lo scorrimento
#  - GridView espone settling(): vero quando lo scorrimento e' quasi fermo
#  - draw_cover_fill mette in coda una NUOVA decodifica solo quando la griglia e' ferma;
#    mentre si scorre veloce usa solo le texture gia' pronte (texture_if_ready) e, se la
#    copertina non c'e' ancora, mostra il segnaposto: niente piu' decine di decodifiche al
#    volo che sovraccaricano l'app
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# --- GridView::settling() ---
g = load('src/ui/components/grid.hpp')
g = rep(g, '''    int focus() const
    {
        return focus_;
    }''', '''    int focus() const
    {
        return focus_;
    }
    // v7.82: vero quando lo scorrimento e' quasi fermo. Chi disegna le celle lo usa per
    // decidere se e' il momento di mettere in coda nuove decodifiche (solo da fermi).
    bool settling() const
    {
        return std::fabs(scroll_.velocity) < 40.0f;
    }''')
if '#include <cmath>' not in g:
    g = g.replace('#pragma once\n', '#pragma once\n\n#include <cmath>\n', 1)
save('src/ui/components/grid.hpp', g)

# --- draw_cover_fill: decodifica solo da fermi ---
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void draw_cover_fill(ui::Canvas &canvas, const gfx::Rect &art, float radius,
                         const std::string &url, const std::string &name, float focus) const
    {
        int w = 0, h = 0;
        const std::uint32_t tex = psplay::CoverCache::get().texture(url, &w, &h);
        if (tex && w > 0 && h > 0)''', '''    void draw_cover_fill(ui::Canvas &canvas, const gfx::Rect &art, float radius,
                         const std::string &url, const std::string &name, float focus) const
    {
        draw_cover_fill(canvas, art, radius, url, name, focus, true);
    }
    // v7.82: queue_ok=false mentre si scorre veloce -> non mette in coda nuove decodifiche
    void draw_cover_fill(ui::Canvas &canvas, const gfx::Rect &art, float radius,
                         const std::string &url, const std::string &name, float focus,
                         bool queue_ok) const
    {
        int w = 0, h = 0;
        auto &cc = psplay::CoverCache::get();
        std::uint32_t tex = cc.texture_if_ready(url); // mai bloccante
        if (!tex && queue_ok)
            tex = cc.texture(url, &w, &h); // da fermi: mettila in coda
        else if (tex)
            cc.texture(url, &w, &h); // gia' pronta: aggiorna last_use e prendi w/h
        if (tex && w > 0 && h > 0)''')
# la griglia dello shop passa settling()
s = rep(s, '''                const StoreItem &si = shop_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);
                if (shop_is_fav(si)) // v7.73: preferito''', '''                const StoreItem &si = shop_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus, shop_grid_.settling());
                if (shop_is_fav(si)) // v7.73: preferito''')
save('src/concepts/psplay.cpp', s)
print('patch_v782_c_poster_gentle: ok')
