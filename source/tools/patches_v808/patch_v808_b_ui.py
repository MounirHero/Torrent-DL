# v8.08 (b): cuore accanto al titolo, Recenti in inglese e con copertine
#  1) il cuore dei preferiti e' ancorato alla PRIMA RIGA del titolo (prima la larghezza misurata
#     sull'intero titolo lo spingeva al bordo o restava in basso vicino al tasto scarica);
#     accanto compare anche "Preferito"/"Favourite".
#  2) pagina Recenti: titolo e testi in inglese come il resto dell'app.
#  3) Recenti con miniature: foto e video locali mostrano l'immagine (per i video la copertina
#     gia' in cache), gli stream l'iniziale su riquadro colorato. Tutto dalla cache asincrona.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) cuore sulla prima riga del titolo
s = rep(s, '''            // v8.06: preferiti a destra del titolo del gioco
            const float tw = fonts.display.measure(item.name.c_str(), art ? 64.0f : 42.0f);
            const float hx = std::min(x + tw + 60.0f, 1830.0f);
            const float hy = (art ? 330.0f : 336.0f) - (art ? 20.0f : 12.0f);
            const bool fav = shop_is_fav(item);
            list.circle(hx, hy, 32, kWhite.with_alpha(0.55f));
            list.circle(hx, hy, 30, Color::rgb(0x15171d, 0.85f));
            draw_heart(list, hx, hy + 1, 30, fav ? Color::rgb(0xff4d6d) : kWhite, fav);
            ui::draw_button(list, fonts, accent_glyphs(), ui::Button::triangle, hx, hy + 54, 22);''',
        '''            // v8.08: preferiti ancorati alla PRIMA riga del titolo
            const float tsz = art ? 64.0f : 42.0f;
            const float wrap = 1220.0f;
            const std::string first = fonts.display.font
                                          ? fonts.display.font->fit(item.name, tsz, wrap)
                                          : item.name;
            const float tw = fonts.display.measure(first.c_str(), tsz);
            const float hx = std::clamp(x + tw + 58.0f, x + 120.0f, 1848.0f);
            const float hy = (art ? 330.0f : 336.0f) - tsz * 0.33f;
            const bool fav = shop_is_fav(item);
            list.circle(hx, hy, 32, kWhite.with_alpha(0.55f));
            list.circle(hx, hy, 30, Color::rgb(0x15171d, 0.9f));
            draw_heart(list, hx, hy + 1, 30, fav ? Color::rgb(0xff4d6d) : kWhite, fav);
            ui::draw_button(list, fonts, ui::GlyphStyle::light(), ui::Button::triangle, hx, hy + 52, 20);
            ui::text(list, fonts.regular, fav ? T("Favourite", "Preferito") : T("Add", "Aggiungi"),
                     hx, hy + 76, 16, kWhite.with_alpha(0.5f), gfx::Align::center);''')

# 2+3) pagina Recenti
s = rep(s, '''        page_header(list, "Media", "Recenti");''',
        '''        page_header(list, "Media", T("Recent", "Recenti"));''')
s = rep(s, '''            ui::text(list, fonts.regular,
                     "Nessuna riproduzione recente: apri un file dal browser Video/Musica/Foto.",
                     kMargin, 340, 26, kWhite.with_alpha(0.5f));''',
        '''            ui::text(list, fonts.regular,
                     T("Nothing played yet: open a file from Video, Music or Photos.",
                       "Nessuna riproduzione recente: apri un file da Video, Musica o Foto."),
                     kMargin, 340, 26, kWhite.with_alpha(0.5f));''')
s = rep(s, '''            const auto &h = history_[static_cast<std::size_t>(i)];
            ui::text(list, sel ? fonts.semibold : fonts.regular, h.first.c_str(), row.x + 24,
                     row.y + 34, 26, kWhite.with_alpha(sel ? 1.0f : 0.8f));
            ui::text(list, fonts.regular, h.second.c_str(), row.x + row.w - 24, row.y + 34, 20,
                     kWhite.with_alpha(0.45f), gfx::Align::right);''',
        '''            const auto &h = history_[static_cast<std::size_t>(i)];
            // v8.08: miniatura (foto e video locali dalla cache; stream con l'iniziale)
            const Rect th{row.x + 18, row.y + 10, 112, 64};
            auto &cc = psplay::CoverCache::get();
            std::uint32_t tex = 0;
            const bool remote = h.second.rfind("http", 0) == 0;
            if (!remote && fm_type(h.second, false) == FType::image)
            {
                tex = cc.texture_if_ready(h.second);
                if (!tex) cc.texture(h.second);
            }
            else
            {
                const std::string cov = psplay::cover_path(h.second); // copertina gia' in cache
                struct stat cst {};
                if (::stat(cov.c_str(), &cst) == 0 && cst.st_size > 0)
                {
                    tex = cc.texture_if_ready(cov);
                    if (!tex) cc.texture(cov);
                }
            }
            if (tex)
                list.image(tex, th, gfx::kFullUv, kWhite, 10.0f);
            else
            {
                list.gradient_rect(th, 10, gfx::mix(Color::rgb(0x11162a), page_accent_, 0.28f),
                                   Color::rgb(0x0b0f1a));
                char ini[2] = {h.first.empty() ? '?' : h.first[0], 0};
                ui::text(list, fonts.display, ini, th.cx(), th.cy() + 12, 32,
                         kWhite.with_alpha(0.55f), gfx::Align::center);
            }
            const std::string shown = fonts.semibold.font
                                          ? fonts.semibold.font->fit(h.first, 26, row.w - 420)
                                          : h.first;
            ui::text(list, sel ? fonts.semibold : fonts.regular, shown.c_str(), th.x + th.w + 22,
                     row.y + 34, 26, kWhite.with_alpha(sel ? 1.0f : 0.8f));
            const std::string sub = remote ? h.second.substr(0, h.second.find('/', 8))
                                           : h.second.substr(0, h.second.rfind('/') + 1);
            ui::text(list, fonts.regular, sub.c_str(), th.x + th.w + 22, row.y + 64, 18,
                     kWhite.with_alpha(0.4f));
            ui::text(list, fonts.regular, remote ? T("stream", "stream") : T("local", "locale"),
                     row.x + row.w - 24, row.y + 34, 20, kWhite.with_alpha(0.45f), gfx::Align::right);''')
save('src/concepts/psplay.cpp', s)
print('patch_v808_b_ui: ok')
