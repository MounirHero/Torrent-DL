# v8.06 (d): quattro accorgimenti di interfaccia
#  1) Shop: il cuore dei preferiti sta a destra del TITOLO del gioco (prima accanto al tasto
#     scarica, in basso).
#  2) IPTV: a player aperto lo zapping Su/Giu' e' invertito (Su = canale successivo).
#  3) Notifiche: si scorre anche con la levetta sinistra (prima solo con le frecce) e i
#     download in corso mostrano il tempo rimanente.
#  4) Payload Store: i titoli delle categorie sono piu' grandi, in grassetto e colorati.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# 1) cuore accanto al titolo
s = rep(s, '''        {
            // v7.73: pulsante rotondo dei preferiti accanto alla pillola
            const float hx = b.x + b.w + 54, hy = b.cy();
            const bool fav = shop_is_fav(item);
            list.circle(hx, hy, 32, kWhite.with_alpha(0.55f));
            list.circle(hx, hy, 30, Color::rgb(0x15171d, 0.85f));
            draw_heart(list, hx, hy + 1, 30, fav ? Color::rgb(0xff4d6d) : kWhite, fav);
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::triangle, hx, hy + 54, 22);
        }''', '''        {
            // v8.06: preferiti a destra del titolo del gioco
            const float tw = fonts.display.measure(item.name.c_str(), art ? 64.0f : 42.0f);
            const float hx = std::min(x + tw + 60.0f, 1830.0f);
            const float hy = (art ? 330.0f : 336.0f) - (art ? 20.0f : 12.0f);
            const bool fav = shop_is_fav(item);
            list.circle(hx, hy, 32, kWhite.with_alpha(0.55f));
            list.circle(hx, hy, 30, Color::rgb(0x15171d, 0.85f));
            draw_heart(list, hx, hy + 1, 30, fav ? Color::rgb(0xff4d6d) : kWhite, fav);
            ui::draw_button(list, fonts, accent_glyphs(), ui::Button::triangle, hx, hy + 54, 22);
        }''')

# 2) zapping invertito
s = rep(s, '                    iptv_zap(input.nav == Direction::up ? -1 : 1, feedback);',
        '                    iptv_zap(input.nav == Direction::up ? 1 : -1, feedback); // v8.06: invertito')

# 3a) notifiche con la levetta
s = rep(s, '''        if (input.is_pressed(Action::down) && notif_focus_ < n - 1)''',
        '''        if ((input.is_pressed(Action::down) || (input.nav == Direction::down && input.nav_from_stick)) &&
            notif_focus_ < n - 1)''')
s = rep(s, '''        if (input.is_pressed(Action::up) && notif_focus_ > 0)''',
        '''        if ((input.is_pressed(Action::up) || (input.nav == Direction::up && input.nav_from_stick)) &&
            notif_focus_ > 0)''')
# 3b) tempo rimanente
s = rep(s, '''                if (d.state == PP_DL_ACTIVE && d.kbps > 0)
                    std::snprintf(sub, sizeof(sub), "%s  %.0f%%  %.1f MB/s", st, frac > 0 ? frac * 100 : 0.0f, d.kbps / 1024.0f);''',
        '''                if (d.state == PP_DL_ACTIVE && d.kbps > 0)
                {
                    // v8.06: tempo rimanente
                    char eta[32] = {0};
                    if (d.total > 0 && d.have >= 0 && d.kbps > 1.0f)
                    {
                        const double left_s = (double)(d.total - d.have) / (d.kbps * 1024.0);
                        if (left_s > 0 && left_s < 86400 * 2)
                        {
                            const int ls = (int)left_s;
                            if (ls >= 3600) std::snprintf(eta, sizeof(eta), "  %dh%02dm", ls / 3600, (ls % 3600) / 60);
                            else if (ls >= 60) std::snprintf(eta, sizeof(eta), "  %dm%02ds", ls / 60, ls % 60);
                            else std::snprintf(eta, sizeof(eta), "  %ds", ls);
                        }
                    }
                    std::snprintf(sub, sizeof(sub), "%s  %.0f%%  %.1f MB/s%s", st,
                                  frac > 0 ? frac * 100 : 0.0f, d.kbps / 1024.0f, eta);
                }''')

# 4) categorie del Payload Store piu' evidenti
s = rep(s, '''            const float w = fonts.semibold.measure(store_cats_[static_cast<std::size_t>(i)].c_str(), 24) + 46;
            const Rect pill{tx, 284, w, 54};''',
        '''            const float w = fonts.display.measure(store_cats_[static_cast<std::size_t>(i)].c_str(), 30) + 60;
            const Rect pill{tx, 280, w, 62}; // v8.06: piu' grandi''')
s = rep(s, '''            ui::text(list, fonts.semibold, store_cats_[static_cast<std::size_t>(i)].c_str(),
                     pill.cx(), pill.cy() + 8, 24,
                     active ? on_accent() : catc.with_alpha(0.9f),''',
        '''            ui::text(list, fonts.display, store_cats_[static_cast<std::size_t>(i)].c_str(),
                     pill.cx(), pill.cy() + 10, 30,
                     active ? (color_is_dark(catc) ? Color::rgb(0xf2f4f8) : Color::rgb(0x0b0d16))
                            : catc.with_alpha(0.95f),''')
save('src/concepts/psplay.cpp', s)
print('patch_v806_d_ui_bits: ok')
