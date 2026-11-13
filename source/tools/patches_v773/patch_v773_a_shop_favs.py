# v7.73 (a): Shop - preferiti (stile store moderno)
#  - Triangolo sulla griglia o nella pagina del titolo: aggiunge/toglie il preferito
#    (salvato in /data/ps_play/config/shop_favs.txt, chiave "sezione|titolo")
#  - cuore sulla copertina dei preferiti; nella pagina del titolo un pulsante rotondo con il
#    cuore accanto alla pillola "Scarica" (pieno se preferito)
#  - hint aggiornati e tradotti
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# stato e funzioni (accanto a draw_backdrop)
s = rep(s, '''    static const std::string &shop_art(const StoreItem &it)
    {''', '''    // ---- v7.73: preferiti dello Shop ----
    std::set<std::string> shop_favs_;
    bool shop_favs_loaded_ = false;
    std::string shop_fav_key(const StoreItem &it) const
    {
        std::string sec;
        if (shop_pos_ >= 0 && shop_pos_ < static_cast<int>(shop_order_.size()))
        {
            const int ci = shop_order_[static_cast<std::size_t>(shop_pos_)];
            if (ci >= 0 && ci < static_cast<int>(catalogs_.size()))
                sec = catalogs_[static_cast<std::size_t>(ci)].section;
        }
        return sec + "|" + it.name;
    }
    bool shop_is_fav(const StoreItem &it) const
    {
        return shop_favs_.count(shop_fav_key(it)) != 0;
    }
    void shop_favs_load()
    {
        if (shop_favs_loaded_)
            return;
        shop_favs_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/shop_favs.txt"), "rb"))
        {
            char line[512];
            while (std::fgets(line, sizeof(line), f))
            {
                line[std::strcspn(line, "\\r\\n")] = 0;
                if (line[0])
                    shop_favs_.insert(line);
            }
            std::fclose(f);
        }
    }
    void shop_fav_toggle(const StoreItem &it, app::Feedback &feedback)
    {
        shop_favs_load();
        const std::string k = shop_fav_key(it);
        const bool now = shop_favs_.count(k) == 0;
        if (now)
            shop_favs_.insert(k);
        else
            shop_favs_.erase(k);
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/shop_favs.txt"), "wb"))
        {
            for (const std::string &x : shop_favs_)
                std::fprintf(f, "%s\\n", x.c_str());
            std::fclose(f);
        }
        store_note_ = now ? std::string(T("Added to favourites: ", "Aggiunto ai preferiti: ")) + it.name
                          : std::string(T("Removed from favourites: ", "Tolto dai preferiti: ")) + it.name;
        feedback.play(now ? audio::Cue::open : audio::Cue::modal_close, 0.8f);
    }
    // cuore vettoriale (due cerchi e un triangolo); vuoto = solo contorno
    static void draw_heart(gfx::DrawList &list, float cx, float cy, float s, Color c, bool filled)
    {
        auto shape = [&](float k, Color col) {
            const float r = s * 0.28f * k;
            list.circle(cx - s * 0.22f * k, cy - s * 0.12f * k, r, col);
            list.circle(cx + s * 0.22f * k, cy - s * 0.12f * k, r, col);
            const float tri[6] = {cx - s * 0.48f * k, cy - s * 0.04f * k, cx + s * 0.48f * k, cy - s * 0.04f * k,
                                  cx, cy + s * 0.42f * k};
            list.polygon(tri, 3, col);
        };
        shape(1.0f, c);
        if (!filled)
            shape(0.72f, Color::rgb(0x111318, 0.92f));
    }
    static const std::string &shop_art(const StoreItem &it)
    {''')
# griglia: cuore sulla copertina
s = rep(s, '''                const StoreItem &si = shop_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);''', '''                const StoreItem &si = shop_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);
                if (shop_is_fav(si)) // v7.73: preferito
                {
                    canvas.list.circle(art.x + art.w - 26, art.y + 26, 18, Color::rgb(0x000000, 0.55f));
                    draw_heart(canvas.list, art.x + art.w - 26, art.y + 27, 22, Color::rgb(0xff4d6d), true);
                }''')
# griglia: Triangolo
s = rep(s, '''        if (input.is_pressed(Action::west))
            kbd_open(0, feedback);
        if (input.is_pressed(Action::menu))
        {
            shop_qr_ = true;''', '''        if (input.is_pressed(Action::north)) // v7.73: preferito
        {
            const int f = shop_grid_.focus();
            if (f >= 0 && f < static_cast<int>(shop_items_.size()))
                shop_fav_toggle(shop_items_[static_cast<std::size_t>(f)], feedback);
        }
        if (input.is_pressed(Action::west))
            kbd_open(0, feedback);
        if (input.is_pressed(Action::menu))
        {
            shop_qr_ = true;''')
s = rep(s, '''        case Page::shopitem:
            {
                const StoreItem &item =
                    shop_items_[static_cast<std::size_t>(shop_item_idx_)];''', '''        case Page::shopitem:
            {
                const StoreItem &item =
                    shop_items_[static_cast<std::size_t>(shop_item_idx_)];
                if (input.is_pressed(Action::north)) // v7.73: preferito
                    shop_fav_toggle(item, feedback);''')
# pagina del titolo: pulsante rotondo con il cuore
s = rep(s, '''            ui::text(list, fonts.semibold, T("Download", "Scarica"), b.x + 96, b.cy() + 11,
                     28, Color::rgb(0x0b0d16));
        }''', '''            ui::text(list, fonts.semibold, T("Download", "Scarica"), b.x + 96, b.cy() + 11,
                     28, Color::rgb(0x0b0d16));
        }
        {
            // v7.73: pulsante rotondo dei preferiti accanto alla pillola
            const float hx = b.x + b.w + 54, hy = b.cy();
            const bool fav = shop_is_fav(item);
            list.circle(hx, hy, 32, kWhite.with_alpha(0.55f));
            list.circle(hx, hy, 30, Color::rgb(0x15171d, 0.85f));
            draw_heart(list, hx, hy + 1, 30, fav ? Color::rgb(0xff4d6d) : kWhite, fav);
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::triangle, hx, hy + 54, 22);
        }''')
# hint
s = rep(s, '''            add(B::dpad, "Sfoglia");
            add(B::l1, "Catalogo", B::r1);
            add(B::cross, "Dettagli");
            add(B::square, "Cerca");''', '''            add(B::dpad, T("Browse", "Sfoglia"));
            add(B::l1, T("Catalog", "Catalogo"), B::r1);
            add(B::cross, T("Open game", "Apri gioco"));
            add(B::triangle, T("Favourite", "Preferito"));
            add(B::square, T("Search", "Cerca"));''')
s = rep(s, '''        case Page::shopitem:
            add(B::cross, "Scarica");
            add(B::circle, "Indietro");''', '''        case Page::shopitem:
            add(B::cross, T("Download", "Scarica"));
            add(B::triangle, T("Favourite", "Preferito"));
            add(B::circle, T("Back", "Indietro"));''')
if '#include <set>' not in s:
    s = rep(s, '#include <string>\n', '#include <set>\n#include <string>\n')
s = rep(s, '''    void shop_ui_tick()
    {
        if (!shop_ui_init_)''', '''    void shop_ui_tick()
    {
        shop_favs_load(); // v7.73: i cuori compaiono anche dopo un riavvio
        if (!shop_ui_init_)''')
save('src/concepts/psplay.cpp', s)
print('patch_v773_a_shop_favs: ok')
