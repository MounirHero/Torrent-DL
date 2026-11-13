# v7.71 (a): Shop in stile "Orbit" (solo l'aspetto grafico, nessun servizio esterno)
#  - cache delle immagini: modalita' HD (fino a 1280 px) per le artwork a schermo intero, con
#    un tetto suo (al massimo 4 immagini grandi in GPU) che non tocca quello delle copertine;
#    stesso file su disco della versione piccola
#  - sfondo: artwork HD a tutto schermo, sfumata a sinistra (dove sta il testo) e in basso,
#    invece del velo uniforme
#  - pagina del titolo: se c'e' un'artwork vera niente riquadro copertina, testo a sinistra;
#    titolo grande; pulsante principale a pillola bianca con testo scuro
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''    static constexpr int kMaxSide = 360;      // la cella dello shop e' ~290 px''',
        '''    static constexpr int kMaxSide = 360;      // la cella dello shop e' ~290 px
    static constexpr int kMaxSideHd = 1280;   // v7.71: artwork a schermo intero
    static constexpr std::size_t kMaxHd = 4;  // v7.71: al massimo 4 immagini grandi in GPU''')
c = rep(c, '''    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)''',
        '''    // v7.71: versione grande (sfondi). Chiave "hd|<url>", stesso file su disco.
    std::uint32_t texture_hd(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        return url.empty() ? 0 : texture("hd|" + url, w, h);
    }
    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)''')
c = rep(c, '''        std::uint32_t h = 2166136261u; // stessa funzione di cover_path(): cache esistente valida
        for (char c : url)''', '''        std::uint32_t h = 2166136261u; // stessa funzione di cover_path(): cache esistente valida
        const std::string &u0 = url;
        const std::string url_real = u0.rfind("hd|", 0) == 0 ? u0.substr(3) : u0; // v7.71
        for (char c : url_real)''')
c = rep(c, '''            const bool local = url.rfind("http", 0) != 0;
            // v7.68: i file locali passano dalla cache delle miniature (vedi decode_local)
            const bool ok = local ? decode_local(url, root_copy, rgba, w, h)
                                  : fetch(url, path) && decode_small(path, rgba, w, h);''', '''            // v7.71: "hd|<url>" = stessa immagine, ridotta a kMaxSideHd invece che a kMaxSide
            const bool hd = url.rfind("hd|", 0) == 0;
            const std::string src = hd ? url.substr(3) : url;
            const bool local = src.rfind("http", 0) != 0;
            // v7.68: i file locali passano dalla cache delle miniature (vedi decode_local)
            bool ok;
            if (hd)
            {
                // una decodifica grande alla volta (una 4K occupa ~33 MB prima della riduzione)
                static pthread_mutex_t hd_mx = PTHREAD_MUTEX_INITIALIZER;
                ok = local || fetch(src, path);
                if (ok)
                {
                    ::pthread_mutex_lock(&hd_mx);
                    ok = decode_small(local ? src : path, rgba, w, h, kMaxSideHd);
                    ::pthread_mutex_unlock(&hd_mx);
                }
            }
            else
                ok = local ? decode_local(src, root_copy, rgba, w, h)
                           : fetch(src, path) && decode_small(path, rgba, w, h);''')
c = rep(c, '''    static bool decode_small(const std::string &path, std::vector<std::uint8_t> &out, int &w,
                             int &h)
    {''', '''    static bool decode_small(const std::string &path, std::vector<std::uint8_t> &out, int &w,
                             int &h, int max_side = kMaxSide)
    {''')
c = rep(c, '''        if (big <= kMaxSide)
        {''', '''        if (big <= max_side)
        {''')
c = rep(c, '''        w = std::max(1, sw * kMaxSide / big);
        h = std::max(1, sh * kMaxSide / big);''', '''        w = std::max(1, sw * max_side / big);
        h = std::max(1, sh * max_side / big);''')
c = rep(c, '''            map_.erase(it); // dal disco tornera' in pochi millisecondi
            --textures_;
        }
    }''', '''            map_.erase(it); // dal disco tornera' in pochi millisecondi
            --textures_;
        }
        // v7.71: le immagini grandi hanno un tetto loro (4 MB l'una a 1280 px)
        std::vector<std::pair<std::uint64_t, std::string>> hds;
        for (auto &kv : map_)
            if (kv.second.state == State::ready && kv.first.rfind("hd|", 0) == 0)
                hds.push_back({kv.second.last_use, kv.first});
        if (hds.size() > kMaxHd)
        {
            std::sort(hds.begin(), hds.end());
            for (std::size_t i = 0; i + kMaxHd < hds.size(); ++i)
            {
                auto it = map_.find(hds[i].second);
                if (it == map_.end() || it->second.last_use + 2 >= frame_)
                    continue; // in uso in questo momento
                GLuint name = it->second.tex;
                if (name)
                    glDeleteTextures(1, &name);
                map_.erase(it);
                --textures_;
            }
        }
    }''')
# l'eviction parte solo oltre kMaxTextures: con le HD serve sempre
c = rep(c, '''        if (textures_ > kMaxTextures)
            evict_locked();''', '''        if (textures_ > kMaxTextures || hd_seen_)
            evict_locked();''')
c = rep(c, '''    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)
    {''', '''    bool hd_seen_ = false; // v7.71: almeno una richiesta HD (serve il controllo del tetto)
    std::uint32_t texture(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        if (!hd_seen_ && url.rfind("hd|", 0) == 0)
            hd_seen_ = true;''')
save('src/psplay/cover_cache.hpp', c)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const std::uint32_t t = psplay::CoverCache::get().texture(url, &w, &h);
        if (!t || w <= 0 || h <= 0)
            return;''', '''        // v7.71: versione HD; finche' non e' pronta, quella piccola (gia' in cache dalla griglia)
        std::uint32_t t = psplay::CoverCache::get().texture_hd(url, &w, &h);
        if (!t || w <= 0 || h <= 0)
            t = psplay::CoverCache::get().texture(url, &w, &h);
        if (!t || w <= 0 || h <= 0)
            return;''')
s = rep(s, '''        list.image(t, {0, 0, 1920, 1080}, uv, kWhite.with_alpha(alpha), 0.0f);
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.55f));
    }''', '''        list.image(t, {0, 0, 1920, 1080}, uv, kWhite.with_alpha(alpha), 0.0f);
        // v7.71: sfumature come negli store moderni: scuro a sinistra (testo) e in basso
        const Color dark = Color::rgb(0x07080b);
        list.gradient_rect_h({0, 0, 1300, 1080}, 0, dark.with_alpha(0.92f), dark.with_alpha(0.0f));
        list.gradient_rect({0, 560, 1920, 520}, 0, dark.with_alpha(0.0f), dark.with_alpha(0.95f));
        list.gradient_rect({0, 0, 1920, 220}, 0, dark.with_alpha(0.7f), dark.with_alpha(0.0f));
    }''')
s = rep(s, '''            draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(shop_item_idx_)]), 0.7f);''',
        '''            draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(shop_item_idx_)]), 1.0f);''')
s = rep(s, '''                draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(f)]), 0.55f);''',
        '''                draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(f)]), 0.85f);''')
# pagina del titolo: niente copertina se c'e' un'artwork vera
s = rep(s, '''        const StoreItem &item = shop_items_[static_cast<std::size_t>(shop_item_idx_)];
        // copertina
        const Rect cov{110, 320, 360, 540};
        list.shadow({cov.x, cov.y + 14, cov.w, cov.h}, 24, 34, Color::rgb(0x000000, 0.5f));
        psplay::crumb(std::string("shopitem:") + item.poster);
        const std::uint32_t t = psplay::load_cover(item.poster);
        if (t)''', '''        const StoreItem &item = shop_items_[static_cast<std::size_t>(shop_item_idx_)];
        const bool art = !item.bg.empty(); // v7.71: con un'artwork vera, niente riquadro copertina
        // copertina
        const Rect cov{110, 320, 360, 540};
        if (!art)
            list.shadow({cov.x, cov.y + 14, cov.w, cov.h}, 24, 34, Color::rgb(0x000000, 0.5f));
        psplay::crumb(std::string("shopitem:") + item.poster);
        const std::uint32_t t = art ? 0u : psplay::load_cover(item.poster);
        if (art)
        {
        }
        else if (t)''')
s = rep(s, '''        list.bordered_rect(cov, 18, Color::rgb(0x000000, 0.0f), 2, kWhite.with_alpha(0.2f));
        // info a destra (v7.25: colonna senza sovrapposizioni)
        const float x = 560.0f;
        ui::paragraph(list, fonts.display, item.name.c_str(), x, 336, 42, 1220, 52, kWhite, 2);''', '''        if (!art)
            list.bordered_rect(cov, 18, Color::rgb(0x000000, 0.0f), 2, kWhite.with_alpha(0.2f));
        // info a destra (v7.25: colonna senza sovrapposizioni); v7.71: a sinistra con l'artwork
        const float x = art ? 120.0f : 560.0f;
        ui::paragraph(list, fonts.display, item.name.c_str(), x, art ? 330.0f : 336.0f, art ? 64.0f : 42.0f, 1220,
                      art ? 70.0f : 52.0f, kWhite, art ? 1 : 2);''')
# pulsante principale a pillola bianca
s = rep(s, '''            list.glow(b, 32, 18, page_accent_.with_alpha(0.35f));
            list.rounded_rect(b, 32, page_accent_);
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::cross,
                            b.x + 34, b.cy(), 28);
            ui::text(list, fonts.semibold, T("Download", "Scarica"), b.x + 96, b.cy() + 11,
                     28, Color::rgb(0x0b0d16));''', '''            // v7.71: pillola bianca, testo scuro (stile store moderno)
            list.shadow({b.x, b.y + 8, b.w, b.h}, 32, 24, Color::rgb(0x000000, 0.45f));
            list.rounded_rect(b, 32, Color::rgb(0xf5f6f8));
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::cross,
                            b.x + 34, b.cy(), 28);
            ui::text(list, fonts.semibold, T("Download", "Scarica"), b.x + 96, b.cy() + 11,
                     28, Color::rgb(0x0b0d16));''')
save('src/concepts/psplay.cpp', s)
print('patch_v771_a_shop_orbit_style: ok')
