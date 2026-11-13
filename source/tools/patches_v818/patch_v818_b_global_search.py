# v8.18 (b): global search from the home screen
# Triangle on the home opens the keyboard; the results come from every place PS Play knows:
# installed games, the Shop catalogs already loaded, IPTV channels and the Recent history.
# Up/Down choose, Cross opens (game page / the Shop catalog on that game / the IPTV channel /
# the Recent entry), Circle closes. Text sent from the phone works here too.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (kbd_target_ == 40) // v7.63: indirizzo per Ladybird
        {
            lb_navigate(q, feedback);
            return;
        }''', '''        if (kbd_target_ == 40) // v7.63: indirizzo per Ladybird
        {
            lb_navigate(q, feedback);
            return;
        }
        if (kbd_target_ == 60) // v8.18: global search
        {
            gsearch_run(q, feedback);
            return;
        }''')
s = rep(s, '''    void update_home(const InputFrame &input, app::Feedback &feedback)
    {''', '''    void update_home(const InputFrame &input, app::Feedback &feedback)
    {
        if (gsearch_open_) { gsearch_update(input, feedback); return; } // v8.18
        if (input.is_pressed(Action::north) && !kbd_open_) // v8.18: global search
        {
            kbd_open(60, feedback);
            return;
        }''')
s = rep(s, '''        draw_iptv_guide(frame.overlay); // v8.17''', '''        draw_iptv_guide(frame.overlay); // v8.17
        draw_gsearch(frame.overlay);    // v8.18''')
impl = r'''    // ================= v8.18: global search =================
    struct GResult { int kind = 0; std::string label, sub, key; int idx = -1; }; // 1 game 2 shop 3 iptv 4 recent
    bool gsearch_open_ = false;
    int gsearch_sel_ = 0;
    std::string gsearch_q_;
    std::vector<GResult> gsearch_res_;
    void gsearch_run(const std::string &q, app::Feedback &feedback)
    {
        gsearch_q_ = q;
        gsearch_res_.clear();
        gsearch_sel_ = 0;
        const std::string lq = kbd_lower(q);
        if (lq.empty()) return;
        auto hit = [&lq](const std::string &s) { return kbd_lower(s).find(lq) != std::string::npos; };
        for (const auto &g : games_)
            if (hit(g.first) || hit(g.second))
                gsearch_res_.push_back({1, g.first, std::string(T("Installed game", "Gioco installato")) + "  \xC2\xB7  " + g.second, g.second});
        for (const auto &mem : shop_mem_)
        {
            std::string cat;
            for (const auto &c : catalogs_) if (c.url == mem.first) cat = c.name;
            int i = 0;
            for (const StoreItem &it : mem.second)
            {
                if (gsearch_res_.size() >= 200) break;
                if (hit(it.name))
                    gsearch_res_.push_back({2, it.name, std::string(T("Shop", "Shop")) + "  \xC2\xB7  " + cat, mem.first, i});
                ++i;
            }
        }
        for (int i = 0; i < static_cast<int>(channels_.size()) && gsearch_res_.size() < 260; ++i)
            if (hit(channels_[static_cast<std::size_t>(i)].name))
                gsearch_res_.push_back({3, channels_[static_cast<std::size_t>(i)].name,
                                        std::string("IPTV  \xC2\xB7  ") + channels_[static_cast<std::size_t>(i)].group, "", i});
        for (int i = 0; i < static_cast<int>(history_.size()) && gsearch_res_.size() < 300; ++i)
            if (hit(history_[static_cast<std::size_t>(i)].first))
                gsearch_res_.push_back({4, history_[static_cast<std::size_t>(i)].first, T("Recent", "Recenti"), "", i});
        gsearch_open_ = true;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void gsearch_update(const InputFrame &input, app::Feedback &feedback)
    {
        const int n = static_cast<int>(gsearch_res_.size());
        if (input.is_pressed(Action::back)) { gsearch_open_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.nav == Direction::down && gsearch_sel_ < n - 1) { ++gsearch_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && gsearch_sel_ > 0) { --gsearch_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::north)) { gsearch_open_ = false; kbd_open(60, feedback, gsearch_q_); return; }
        if (!input.is_pressed(Action::confirm) || n == 0) return;
        const GResult r = gsearch_res_[static_cast<std::size_t>(gsearch_sel_)];
        gsearch_open_ = false;
        if (r.kind == 1)
        {
            load_game_detail(r.key);
            page_ = Page::gamedetail;
        }
        else if (r.kind == 2)
        {
            for (int pos = 0; pos < static_cast<int>(shop_order_.size()); ++pos)
            {
                const int ci = shop_order_[static_cast<std::size_t>(pos)];
                if (ci >= 0 && ci < static_cast<int>(catalogs_.size()) && catalogs_[static_cast<std::size_t>(ci)].url == r.key)
                {
                    shop_select(pos);
                    shop_focus_restore_ = r.idx;
                    break;
                }
            }
            page_ = Page::shop;
        }
        else if (r.kind == 3)
        {
            iptv_sel_ = r.idx;
            page_ = Page::iptv;
        }
        else
        {
            files_sel_ = r.idx;
            page_ = Page::recenti;
        }
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);
    }
    void draw_gsearch(gfx::DrawList &list) const
    {
        if (!gsearch_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.9f));
        char t[200];
        std::snprintf(t, sizeof(t), "%s \"%s\"  \xC2\xB7  %d", T("Search", "Cerca"), gsearch_q_.c_str(),
                      static_cast<int>(gsearch_res_.size()));
        ui::text(list, fonts.display, t, 120, 130, 40, kWhite);
        if (gsearch_res_.empty())
            ui::text(list, fonts.regular, T("Nothing found. Shop catalogs are searched once they have been opened.",
                                            "Nessun risultato. I cataloghi dello Shop si cercano dopo averli aperti."),
                     120, 230, 24, kWhite.with_alpha(0.6f));
        static const unsigned kCol[] = {0, 0x3ddc84, 0x5dade2, 0xf5a623, 0xbb8fce};
        const int n = static_cast<int>(gsearch_res_.size());
        const int vis = 11;
        const int first = std::clamp(gsearch_sel_ - vis / 2, 0, std::max(0, n - vis));
        for (int i = first; i < n && i < first + vis; ++i)
        {
            const GResult &r = gsearch_res_[static_cast<std::size_t>(i)];
            const float y = 190 + (i - first) * 72.0f;
            const bool sel = i == gsearch_sel_;
            if (sel) list.rounded_rect({100, y, 1720, 64}, 14, page_accent_.with_alpha(0.3f));
            list.rounded_rect({120, y + 22, 8, 22}, 4, Color::rgb(kCol[std::clamp(r.kind, 0, 4)]));
            const std::string lab = fonts.semibold.font ? fonts.semibold.font->fit(r.label, 26, 1100) : r.label;
            ui::text(list, sel ? fonts.semibold : fonts.regular, lab.c_str(), 150, y + 42, 26, kWhite);
            ui::text(list, fonts.regular, r.sub.c_str(), 1800, y + 42, 18, kWhite.with_alpha(0.5f), gfx::Align::right);
        }
        draw_hint_line(list, fonts.regular,
                       T("Up/Down: choose  \xC2\xB7  X: open  \xC2\xB7  Triangle: new search  \xC2\xB7  O: close",
                         "Su/Giu: scegli  \xC2\xB7  X: apri  \xC2\xB7  Triangolo: nuova ricerca  \xC2\xB7  O: chiudi"),
                       960, 1040, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.17: IPTV favourites + TV guide =================', impl + '    // ================= v8.17: IPTV favourites + TV guide =================')
save('src/concepts/psplay.cpp', s)
print('patch_v818_b_global_search: ok')
