# v8.74 (b): Emulators page.
#  1) Circle in a console's game list still went to the home: the page set emu_level_ = 0 but did not mark Circle as used
#     (page_ate_back_), so in the same frame the general Circle handler saw level 0 and closed the page. Marked as used now.
#  2) The Homebrew Shop is visible on the page itself: a strip under the console row with the free games of the selected
#     console (Game Boy or NES; other consoles show Game Boy, the systems Homebrew Hub covers). Down moves into the strip,
#     Left/Right browse, Cross opens that game in the shop, Up or Circle go back to the consoles. Square still opens the shop.
#     The 3D row is a little lower (440 px instead of 560) to make room.
#  3) v8.68 wrote the RetroAchievements line with a broken middle dot ("A-circumflex" + dot): fixed.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1) Circle in the game list
s = rep(s, r'''                if (input.is_pressed(Action::back))
                {
                    emu_level_ = 0;
                    feedback.play(audio::Cue::back, 0.8f);
                }''', r'''                if (input.is_pressed(Action::back))
                {
                    emu_level_ = 0;
                    page_ate_back_ = true; // v8.74: or the general Circle handler closed the page in the same frame
                    feedback.play(audio::Cue::back, 0.8f);
                }''')
# 3) broken middle dot from v8.68
bad = '\u00c2\u00b7'
assert s.count(bad) == 3, s.count(bad)  # two lines: the English and Italian halves of one T() plus the signed-in line
s = s.replace(bad, r'\xC2\xB7')
# 2) shop strip: input
s = rep(s, r'''            if (emu_level_ == 0 && input.is_pressed(Action::jump_next) && !hh_open_) // v8.68: RetroAchievements here
            {
                ra_account(feedback);
                break;
            }''', r'''            if (emu_level_ == 0 && input.is_pressed(Action::jump_next) && !hh_open_) // v8.68: RetroAchievements here
            {
                ra_account(feedback);
                break;
            }
            if (emu_level_ == 0 && !hh_open_ && !emus_.empty()) // v8.74: the Homebrew Shop strip under the consoles
            {
                hh_strip_sync();
                const int n = std::min(static_cast<int>(hh_items_.size()), 40);
                if (emu_focus_ == 1)
                {
                    if (input.nav == Direction::up || input.is_pressed(Action::back))
                    {
                        emu_focus_ = 0;
                        if (input.is_pressed(Action::back)) page_ate_back_ = true;
                        feedback.play(audio::Cue::focus, 0.8f);
                    }
                    else if (input.nav == Direction::left && hh_strip_sel_ > 0) { --hh_strip_sel_; feedback.play(audio::Cue::focus, 0.8f); }
                    else if (input.nav == Direction::right && hh_strip_sel_ + 1 < n) { ++hh_strip_sel_; feedback.play(audio::Cue::focus, 0.8f); }
                    else if (input.is_pressed(Action::confirm) && n > 0)
                    {
                        const int keep = hh_strip_sel_;
                        if (!hh_list_ready_) hh_open(hh_strip_plat_);
                        hh_open_ = true;
                        hh_list_.set_focus(keep, true);
                        feedback.play(audio::Cue::modal_open, 0.85f);
                    }
                    break;
                }
                if (input.nav == Direction::down && n > 0)
                {
                    emu_focus_ = 1;
                    hh_strip_sel_ = std::clamp(hh_strip_sel_, 0, n - 1);
                    feedback.play(audio::Cue::focus, 0.8f);
                    break;
                }
            }''')
# 2) strip: drawing, and room for it
a = s.index('    void draw_emu_row(gfx::DrawList &list) const // v7.41')
b = s.index('\n    }\n', a)
fn = s[a:b]
fn2 = fn.replace('const Rect area{0, 280, gfx::kVirtualWidth, 560};', 'const Rect area{0, 280, gfx::kVirtualWidth, 440}; // v8.74: room for the shop strip')
for y_old, y_new in (('924', '742'), ('956', '768'), ('992', '796')):
    assert y_old in fn2, y_old
    fn2 = fn2.replace(', ' + y_old + ',', ', ' + y_new + ',')
assert fn2.count('440}') == 1
s = s[:a] + fn2 + s[b:]
s = rep(s, r'''        if (emu_level_ == 0) // v7.41: console 3D in una riga
            draw_emu_row(list);''', r'''        if (emu_level_ == 0) // v7.41: console 3D in una riga
        {
            draw_emu_row(list);
            draw_hh_strip(list); // v8.74: the Homebrew Shop on the page itself
        }''')
impl = r'''    // ================= v8.74: Homebrew Shop strip on the Emulators page =================
    int emu_focus_ = 0;       // 0 console row, 1 shop strip
    int hh_strip_sel_ = 0;
    int hh_strip_plat_ = -1;
    mutable float hh_strip_scroll_ = 0.0f;
    int hh_plat_for_console() const // Game Boy and NES are the systems Homebrew Hub covers; others show Game Boy
    {
        if (emus_.empty()) return 0;
        const std::string &nm = emus_[static_cast<std::size_t>(std::clamp(grid_sel_, 0, static_cast<int>(emus_.size()) - 1))].name;
        return nm == "NES" ? 2 : 0;
    }
    void hh_strip_sync()
    {
        const int plat = hh_plat_for_console();
        if (plat != hh_strip_plat_)
        {
            hh_strip_plat_ = plat;
            hh_plat_ = plat;
            hhub_.start(hh_plat_name(plat));
            hh_count_ = -1;
            hh_strip_sel_ = 0;
        }
        hh_refresh();
    }
    void draw_hh_strip(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const bool foc = emu_focus_ == 1;
        const float top = 832.0f;
        const char *pn = hh_strip_plat_ == 2 ? "NES" : "Game Boy";
        ui::text(list, fonts.semibold, T("HOMEBREW SHOP", "SHOP HOMEBREW"), kMargin, top, 20, foc ? page_accent_ : kWhite.with_alpha(0.7f), gfx::Align::left, 2.0f);
        ui::text(list, fonts.regular, (std::string(pn) + T("  \xC2\xB7  free games  \xC2\xB7  Down: browse  \xC2\xB7  Square: whole shop",
                                                        "  \xC2\xB7  giochi gratuiti  \xC2\xB7  Giu': sfoglia  \xC2\xB7  Quadrato: tutto lo shop")).c_str(),
                 kMargin + 230, top, 18, kWhite.with_alpha(0.5f));
        const int n = std::min(static_cast<int>(hh_items_.size()), 40);
        if (n == 0)
        {
            ui::text(list, fonts.regular, hh_loading_ ? T("Loading the free games...", "Carico i giochi gratuiti...") : hh_err_.c_str(), kMargin, top + 70, 20,
                     kWhite.with_alpha(0.5f));
            return;
        }
        constexpr float cw = 232.0f, chh = 168.0f, gap = 16.0f;
        const float want = foc ? std::max(0.0f, (hh_strip_sel_ - 3) * (cw + gap)) : 0.0f;
        hh_strip_scroll_ += (want - hh_strip_scroll_) * 0.2f;
        list.push_clip({0, top + 14, 1920, chh + 30});
        for (int i = 0; i < n; ++i)
        {
            const Rect r{kMargin + i * (cw + gap) - hh_strip_scroll_, top + 24, cw, chh};
            if (r.x > 1920 || r.x + r.w < 0) continue;
            const auto &e = hh_items_[static_cast<std::size_t>(i)];
            const bool sel = foc && i == hh_strip_sel_;
            if (sel) list.glow(r, 16, 22, page_accent_.with_alpha(0.45f));
            list.rounded_rect(r, 14, Color::rgb(0x0b0e17, 0.95f));
            const Rect pic{r.x, r.y, r.w, 124};
            std::uint32_t tex = 0;
            if (!e.shot.empty())
            {
                auto &cc = psplay::CoverCache::get();
                const std::string u = psplay::hhub::file_url(e, e.shot);
                tex = cc.texture_if_ready(u);
                if (!tex) cc.texture(u);
            }
            if (tex) list.image(tex, pic, gfx::kFullUv, kWhite, 14.0f);
            else list.gradient_rect(pic, 14, gfx::mix(page_accent_, Color::rgb(0x0b0e17), 0.4f), Color::rgb(0x0b0e17));
            const std::string t = fonts.semibold.font ? fonts.semibold.font->fit(e.title, 17, cw - 20) : e.title;
            ui::text(list, fonts.semibold, t.c_str(), r.x + 10, r.y + 150, 17, kWhite);
            if (sel) list.bordered_rect(r, 14, Color::rgb(0x000000, 0.0f), 3, page_accent_);
        }
        list.pop_clip();
    }
'''
s = rep(s, '    // ================= v8.73: DLNA renderer - what phones and PCs cast to the PS5 =================', impl + '    // ================= v8.73: DLNA renderer - what phones and PCs cast to the PS5 =================')
save('src/concepts/psplay.cpp', s)
print('patch_v874_b_emulators: ok')
