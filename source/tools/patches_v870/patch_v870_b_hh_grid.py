# v8.70 (b): Emulators > Homebrew Shop as a store grid. The text list becomes cards (3 columns) with the game's screenshot
# as cover, title, developer and an INSTALLED badge; the detail pane on the right is unchanged. Arrows move in the grid,
# Cross downloads. (Homebrew Hub entries carry no file size, so none is shown.)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        list_theme(hh_list_);
        hh_list_.update(1.0f / 60.0f);
        if (hh_list_.handle(input, feedback) == ui::Event::activated && !hh_busy_)
        {''', '''        list_theme(hh_list_);
        hh_list_.update(1.0f / 60.0f);
        { // v8.70: grid navigation (3 columns); the list keeps the focus for the detail pane
            const int n = static_cast<int>(hh_items_.size());
            int f = std::clamp(hh_list_.focus(), 0, std::max(0, n - 1));
            const int old = f;
            if (input.nav == Direction::right && f + 1 < n) ++f;
            if (input.nav == Direction::left && f > 0) --f;
            if (input.nav == Direction::down && f + 3 < n) f += 3;
            if (input.nav == Direction::up && f >= 3) f -= 3;
            if (f != old) { hh_list_.set_focus(f, true); feedback.play(audio::Cue::focus, 0.8f); }
        }
        if (input.is_pressed(Action::confirm) && !hh_busy_)
        {''')
s = rep(s, '''        ui::Canvas canvas{list, fonts, 0, clock_};
        hh_list_.draw(canvas);
        if (hh_items_.empty())''', '''        { // v8.70: store grid - screenshot as cover, title, developer, INSTALLED badge
            constexpr float cw = 300.0f, chh = 268.0f, gx = 20.0f, gy = 22.0f, top = 300.0f;
            const int f = hh_list_.focus();
            const float want = std::max(0.0f, (f / 3) * (chh + gy) - (chh + gy));
            hh_scroll_ += (want - hh_scroll_) * 0.2f;
            list.push_clip({0, top - 8, 1010, 1000 - top + 8});
            for (int i = 0; i < static_cast<int>(hh_items_.size()); ++i)
            {
                const Rect r{kMargin + (i % 3) * (cw + gx), top + (i / 3) * (chh + gy) - hh_scroll_, cw, chh};
                if (r.y > 1000 || r.y + r.h < top - 10) continue;
                const auto &e = hh_items_[static_cast<std::size_t>(i)];
                const bool sel = i == f;
                if (sel) list.glow(r, 18, 24, page_accent_.with_alpha(0.45f));
                list.rounded_rect(r, 16, Color::rgb(0x0b0e17, 0.95f));
                const Rect pic{r.x, r.y, r.w, 190};
                std::uint32_t tex = 0;
                if (!e.shot.empty())
                {
                    auto &cc = psplay::CoverCache::get();
                    const std::string u = psplay::hhub::file_url(e, e.shot);
                    tex = cc.texture_if_ready(u);
                    if (!tex) cc.texture(u);
                }
                if (tex) list.image(tex, pic, gfx::kFullUv, kWhite, 16.0f);
                else
                {
                    list.gradient_rect(pic, 16, gfx::mix(page_accent_, Color::rgb(0x0b0e17), 0.4f), Color::rgb(0x0b0e17));
                    char ini[2] = {e.title.empty() ? '?' : e.title[0], 0};
                    ui::text(list, fonts.display, ini, pic.cx(), pic.cy() + 26, 72, kWhite.with_alpha(0.6f), gfx::Align::center);
                }
                const std::string t = fonts.semibold.font ? fonts.semibold.font->fit(e.title, 21, cw - 28) : e.title;
                ui::text(list, fonts.semibold, t.c_str(), r.x + 14, r.y + 222, 21, kWhite);
                const std::string dv = fonts.regular.font ? fonts.regular.font->fit(e.developer, 16, cw - 28) : e.developer;
                ui::text(list, fonts.regular, dv.c_str(), r.x + 14, r.y + 250, 16, kWhite.with_alpha(0.5f));
                if (::access(hh_rom_path(e).c_str(), F_OK) == 0)
                {
                    list.rounded_rect({r.x + r.w - 128, r.y + 12, 116, 30}, 15, Color::rgb(0x27ae60));
                    ui::text(list, fonts.semibold, T("INSTALLED", "INSTALLATO"), r.x + r.w - 70, r.y + 33, 14, kWhite, gfx::Align::center);
                }
                if (sel) list.bordered_rect(r, 16, Color::rgb(0x000000, 0.0f), 3, page_accent_);
            }
            list.pop_clip();
        }
        if (hh_items_.empty())''')
s = rep(s, '''    int pc_tab_ = 0;''', '''    int pc_tab_ = 0;
    mutable float hh_scroll_ = 0.0f; // v8.70: homebrew shop grid''')
save('src/concepts/psplay.cpp', s)
print('patch_v870_b_hh_grid: ok')
