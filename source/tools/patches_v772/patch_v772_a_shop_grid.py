# v7.72 (a): griglia dello Shop in stile "store moderno" (solo aspetto)
#  - copertine quadrate, titolo sotto, 6 per riga
#  - selezione: contorno bianco e leggero ingrandimento (prima bagliore colorato)
#  - badge della piattaforma sulla copertina (sezione del catalogo: PS5, PS4, ...)
#  - intestazione "Tutti i giochi  ·  N giochi" con la posizione corrente
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            grid_setup(shop_grid_, false);
            shop_grid_.art = [this](ui::Canvas &canvas, const gfx::Rect &art, float radius,''', '''            grid_setup(shop_grid_, false);
            // v7.72: copertine quadrate, contorno bianco sulla selezione
            shop_grid_.style.cell_height = 0.0f; // l'altezza la decide la copertina quadrata
            shop_grid_.style.gap_y = 34.0f;
            shop_grid_.style.card.art_aspect = 1.0f;
            shop_grid_.style.card.title_size = 21.0f;
            shop_grid_.style.card.glow = false;
            shop_grid_.style.card.ring = true;
            shop_grid_.style.card.focus_scale = 1.03f;
            shop_grid_.style.card.lift = 0.0f;
            shop_grid_.set_bounds({kMargin - 10, 300, 1920 - 2 * kMargin + 20, 730});
            shop_grid_.art = [this](ui::Canvas &canvas, const gfx::Rect &art, float radius,''')
s = rep(s, '''        grid_theme(shop_grid_);
        if (shop_grid_gen_ < 0)''', '''        grid_theme(shop_grid_);
        shop_grid_.style.theme.focus = Color::rgb(0xffffff, 0.95f); // v7.72: contorno bianco
        if (shop_grid_gen_ < 0)''')
s = rep(s, '''                ui::CardItem c;
                c.title = shop_items_[i].name;
                c.tag = static_cast<int>(i);
                cards.push_back(std::move(c));''', '''                ui::CardItem c;
                c.title = shop_items_[i].name;
                c.tag = static_cast<int>(i);
                // v7.72: badge della piattaforma (la sezione del catalogo)
                if (shop_pos_ >= 0 && shop_pos_ < static_cast<int>(shop_order_.size()))
                {
                    const int ci = shop_order_[static_cast<std::size_t>(shop_pos_)];
                    if (ci >= 0 && ci < static_cast<int>(catalogs_.size()))
                        c.badge = catalogs_[static_cast<std::size_t>(ci)].section;
                }
                cards.push_back(std::move(c));''')
s = rep(s, '''            char cnt[64];
            std::snprintf(cnt, sizeof(cnt), "%d / %d%s", shop_grid_.focus() + 1,''', '''            // v7.72: intestazione della griglia, come negli store moderni
            ui::text(list, fonts.display, shop_filtered_ ? T("Search results", "Risultati della ricerca")
                                                         : T("All games", "Tutti i giochi"),
                     kMargin, 280, 30, kWhite);
            char cnt[64];
            std::snprintf(cnt, sizeof(cnt), "%d / %d%s", shop_grid_.focus() + 1,''')
s = rep(s, '''            ui::text(list, fonts.regular, cnt, 48, 232, 18, kWhite.with_alpha(0.45f));''',
        '''            ui::text(list, fonts.regular, cnt, 1920 - kMargin, 280, 20, kWhite.with_alpha(0.55f), gfx::Align::right);''')
save('src/concepts/psplay.cpp', s)
print('patch_v772_a_shop_grid: ok')
