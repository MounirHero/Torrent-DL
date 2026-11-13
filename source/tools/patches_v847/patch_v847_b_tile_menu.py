# v8.47 (b): Options on a home tile opens a small menu
# On the home, Options over a tile opens a menu: Open, Move (starts the v8.44 drag), Hide tile,
# Show hidden tiles. Up/Down choose, Cross runs, Circle/Options close. Settings cannot be hidden.
# The Square shortcut from v8.26 still hides directly.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# dispatch: run the menu when open (true = open the focused tile); Options opens it
s = rep(s, '''        if (input.is_pressed(Action::north) && !kbd_open_) // v8.18: global search
        {
            kbd_open(60, feedback);
            return;''', '''        if (tilemenu_open_) { if (!tilemenu_update(input, feedback)) return; } // v8.47: true -> open the tile below
        else if (input.is_pressed(Action::menu) && !kbd_open_ && !zone_tabs_ && tab_ >= 0 &&
                 tab_ < static_cast<int>(tabs_.size()) && tabs_[static_cast<std::size_t>(tab_)].column >= 0)
        {
            tilemenu_open_ = true;
            tilemenu_sel_ = 0;
            feedback.play(audio::Cue::modal_open, 0.85f);
            return;
        }
        if (input.is_pressed(Action::north) && !kbd_open_) // v8.18: global search
        {
            kbd_open(60, feedback);
            return;''')
# when the menu returned true, open the focused tile through the existing tap path
s = rep(s, '''        if (tile_tap) // v8.44: opens on release of a short press (a long press drags)
        {''', '''        if (tilemenu_want_open_) { tilemenu_want_open_ = false; tile_tap = true; } // v8.47: menu Open
        if (tile_tap) // v8.44: opens on release of a short press (a long press drags)
        {''')
impl = '''    // ================= v8.47: tile Options menu =================
    bool tilemenu_open_ = false, tilemenu_want_open_ = false;
    int tilemenu_sel_ = 0;
    const Tile *tilemenu_tile() const
    {
        if (tab_ < 0 || tab_ >= static_cast<int>(tabs_.size())) return nullptr;
        const Tab &t = tabs_[static_cast<std::size_t>(tab_)];
        if (t.column < 0 || t.column >= static_cast<int>(t.tiles.size())) return nullptr;
        return &t.tiles[static_cast<std::size_t>(t.column)];
    }
    std::vector<std::pair<int, std::string>> tilemenu_items() const
    {
        std::vector<std::pair<int, std::string>> v;
        const Tile *t = tilemenu_tile();
        v.push_back({0, T("Open", "Apri")});
        v.push_back({1, T("Move", "Sposta")});
        if (t && t->page != Page::settings) v.push_back({2, T("Hide tile", "Nascondi riquadro")});
        if (!home_hidden_.empty()) v.push_back({3, T("Show hidden tiles", "Mostra riquadri nascosti")});
        return v;
    }
    bool tilemenu_update(const InputFrame &input, app::Feedback &feedback) // true -> caller opens the tile
    {
        page_ate_back_ = true;
        const auto items = tilemenu_items();
        const int n = static_cast<int>(items.size());
        if (input.is_pressed(Action::back) || input.is_pressed(Action::menu))
        { tilemenu_open_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return false; }
        if (input.nav == Direction::down && tilemenu_sel_ < n - 1) { ++tilemenu_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && tilemenu_sel_ > 0) { --tilemenu_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::confirm) && tilemenu_sel_ < n)
        {
            const int act = items[static_cast<std::size_t>(tilemenu_sel_)].first;
            tilemenu_open_ = false;
            if (act == 0) { tilemenu_want_open_ = true; return true; }
            if (act == 1) { tile_drag_ = true; feedback.rumble(0.35f, 0.06f); feedback.play(audio::Cue::select, 0.8f); return false; }
            if (act == 2)
            {
                const Tile *t = tilemenu_tile();
                if (t && t->page != Page::settings)
                {
                    home_hidden_.insert(t->name);
                    home_save();
                    rebuild_home_tiles();
                    store_note_ = std::string(T("Hidden: ", "Nascosto: ")) + t->name;
                    feedback.play(audio::Cue::toggle, 0.85f);
                }
                return false;
            }
            if (act == 3)
            {
                home_hidden_.clear();
                home_save();
                rebuild_home_tiles();
                store_note_ = T("Every tile is back on the home", "Tutti i riquadri sono tornati nella home");
                feedback.play(audio::Cue::toggle, 0.85f);
                return false;
            }
        }
        return false;
    }
    void draw_tilemenu(gfx::DrawList &list) const
    {
        if (!tilemenu_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.55f));
        const auto items = tilemenu_items();
        const float w = 460, rh = 76, h = 40 + rh * static_cast<float>(items.size()) + 70;
        const Rect c{(1920 - w) / 2, (1080 - h) / 2, w, h};
        list.shadow({c.x, c.y + 10, c.w, c.h}, 28, 30, Color::rgb(0x000000, 0.55f));
        list.rounded_rect(c, 26, Color::rgb(0x111522, 0.98f));
        const Tile *t = tilemenu_tile();
        ui::text(list, fonts.semibold, t ? tile_label(*t).c_str() : "", c.x + 32, c.y + 50, 26, kWhite);
        float y = c.y + 84;
        for (int i = 0; i < static_cast<int>(items.size()); ++i)
        {
            const bool sel = i == tilemenu_sel_;
            if (sel) list.rounded_rect({c.x + 14, y, c.w - 28, rh - 10}, 14, page_accent_.with_alpha(0.3f));
            ui::text(list, sel ? fonts.semibold : fonts.regular, items[static_cast<std::size_t>(i)].second.c_str(),
                     c.x + 36, y + 44, 25, kWhite.with_alpha(sel ? 1.0f : 0.8f));
            y += rh;
        }
        draw_hint_line(list, fonts.regular, T("X: choose  \\xC2\\xB7  O: close", "X: scegli  \\xC2\\xB7  O: chiudi"),
                       c.cx(), c.y + c.h - 24, 19, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.44: drag tiles =================', impl + '    // ================= v8.44: drag tiles =================')
# draw the menu over the home
s = rep(s, '''        draw_nextep(frame.overlay);    // v8.26''', '''        draw_nextep(frame.overlay);    // v8.26
        draw_tilemenu(frame.overlay);  // v8.47''')
save('src/concepts/psplay.cpp', s)
print('patch_v847_b_tile_menu: ok')
