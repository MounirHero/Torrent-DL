# v8.44 (a): move home tiles by dragging
#  - Cross tapped (released within 0.4 s): opens the tile, as before.
#  - Cross held: the tile lifts (12% bigger, glow, a short rumble). While Cross is held, Left/Right
#    move it among the tiles; past the first/last tile, or with L1/R1, it moves to the other section
#    (Games <-> Media & Tools). Releasing Cross drops it and saves the layout.
#  - The saved layout now also remembers which section a tile is in (home_customize moves a tile to
#    the section whose saved order lists it). L2/R2 and Square from v8.26 keep working.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# ---- input: tap vs hold, drag moves (before the normal L1/R1 + arrows handling) ----
n = s.find('    void update_home(')
anchor = '''        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            const int n_tabs = static_cast<int>(tabs_.size());'''
a = s.find(anchor, n)
assert a > n
s = s[:a] + '''        // v8.44: Cross tapped opens, Cross held drags the tile (also to the other section)
        bool tile_tap = false;
        if (page_ == Page::home && !zone_tabs_ && !kbd_open_)
        {
            const bool held = input.is_held(Action::confirm);
            if (input.is_pressed(Action::confirm)) { xhold_on_ = true; xhold_start_ = clock_; }
            if (xhold_on_ && held && !tile_drag_ && clock_ - xhold_start_ >= 0.4)
            {
                tile_drag_ = true;
                feedback.rumble(0.35f, 0.06f);
                feedback.play(audio::Cue::select, 0.8f);
            }
            if (xhold_on_ && !held)
            {
                xhold_on_ = false;
                if (tile_drag_) { tile_drag_ = false; tile_drag_save(); feedback.play(audio::Cue::toggle, 0.9f); return; }
                tile_tap = true;
            }
            if (tile_drag_) { tile_drag_update(input, feedback); return; }
        }
''' + s[a:]
s = rep(s, '''        if (input.is_pressed(Action::confirm))
        {
            const Tile &ft = focused_tile();
            if (ft.page == Page::games && !ft.data.empty())''', '''        if (tile_tap) // v8.44: opens on release of a short press (a long press drags)
        {
            const Tile &ft = focused_tile();
            if (ft.page == Page::games && !ft.data.empty())''')
impl = r'''    // ================= v8.44: drag tiles =================
    bool tile_drag_ = false, xhold_on_ = false;
    double xhold_start_ = 0;
    void tile_drag_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (tab_ < 0 || tab_ >= static_cast<int>(tabs_.size())) return;
        Tab &cur = tabs_[static_cast<std::size_t>(tab_)];
        const int c = cur.column, cnt = static_cast<int>(cur.tiles.size());
        if (c < 0 || c >= cnt) return;
        int dir = 0;          // within the section
        int to_tab = 0;       // -1 previous section, +1 next
        if (input.nav == Direction::left) { if (c > 0) dir = -1; else to_tab = -1; }
        if (input.nav == Direction::right) { if (c < cnt - 1) dir = 1; else to_tab = 1; }
        if (input.is_pressed(Action::page_prev)) to_tab = -1;
        if (input.is_pressed(Action::page_next)) to_tab = 1;
        if (dir)
        {
            std::swap(cur.tiles[static_cast<std::size_t>(c)], cur.tiles[static_cast<std::size_t>(c + dir)]);
            cur.column = c + dir;
            feedback.play(audio::Cue::focus, 0.9f);
            feedback.rumble(0.15f, 0.02f);
            return;
        }
        const int nt = tab_ + to_tab;
        if (!to_tab || nt < 0 || nt >= static_cast<int>(tabs_.size())) return;
        if (cnt <= 1) return; // a section is never left empty
        Tile moving = cur.tiles[static_cast<std::size_t>(c)];
        cur.tiles.erase(cur.tiles.begin() + c);
        cur.column = std::clamp(c, 0, static_cast<int>(cur.tiles.size()) - 1);
        Tab &dst = tabs_[static_cast<std::size_t>(nt)];
        const int at = to_tab > 0 ? 0 : static_cast<int>(dst.tiles.size()); // enter from the side it came
        dst.tiles.insert(dst.tiles.begin() + at, moving);
        dst.column = at;
        tab_ = nt;
        feedback.play(audio::Cue::tab, 1.0f);
        feedback.rumble(0.3f, 0.05f);
    }
    void tile_drag_save()
    {
        for (int ti = 0; ti < static_cast<int>(tabs_.size()); ++ti)
        {
            std::vector<std::string> names;
            for (const Tile &t : tabs_[static_cast<std::size_t>(ti)].tiles) names.push_back(t.name);
            home_order_[ti] = names;
        }
        home_save();
        store_note_ = T("Layout saved", "Disposizione salvata");
    }
'''
s = rep(s, '    // ================= v8.41: two-pane file manager =================', impl + '    // ================= v8.41: two-pane file manager =================')
# ---- section membership when the home is rebuilt ----
s = rep(s, '''    void home_customize()
    {
        if (!home_loaded_) home_load();''', '''    void home_customize()
    {
        if (!home_loaded_) home_load();
        // v8.44: a tile listed in another section's saved order moves to that section
        for (int ti = 0; ti < static_cast<int>(tabs_.size()); ++ti)
        {
            const auto o = home_order_.find(ti);
            if (o == home_order_.end()) continue;
            for (const std::string &nm : o->second)
                for (int tj = 0; tj < static_cast<int>(tabs_.size()); ++tj)
                {
                    if (tj == ti) continue;
                    auto &src = tabs_[static_cast<std::size_t>(tj)].tiles;
                    for (std::size_t k = 0; k < src.size(); ++k)
                        if (src[k].name == nm && src.size() > 1)
                        {
                            tabs_[static_cast<std::size_t>(ti)].tiles.push_back(src[k]);
                            src.erase(src.begin() + static_cast<std::ptrdiff_t>(k));
                            break;
                        }
                }
        }''')
# ---- drawing: the dragged tile is lifted ----
s = rep(s, '''            const bool focused = c == tab.column;
            Rect r = tile_rect(c, focused);
            if (focused)
                r.x += nudge;''', '''            const bool focused = c == tab.column;
            Rect r = tile_rect(c, focused);
            if (focused)
                r.x += nudge;
            if (focused && tile_drag_) // v8.44: lifted while dragged
            {
                const float g = 0.12f;
                r = {r.x - r.w * g * 0.5f, r.y - r.h * g * 0.5f - 12.0f, r.w * (1.0f + g), r.h * (1.0f + g)};
                list.glow(r, 22, 28, page_accent_.with_alpha(0.6f));
            }''')
# ---- hints ----
s = rep(s, '''        case Page::home:
            add(B::cross, T("Open", "Apri"));''', '''        case Page::home:
            if (tile_drag_) // v8.44
            {
                add(B::dpad, T("Move", "Sposta"));
                add(B::l1, T("Other section", "Altra sezione"), B::r1);
                status = T("Release X to drop", "Rilascia X per posare");
                return;
            }
            add(B::cross, T("Open  (hold: move)", "Apri  (tieni: sposta)"));''')
save('src/concepts/psplay.cpp', s)
print('patch_v844_a_tile_drag: ok')
