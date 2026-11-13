# v8.26 (a): customizable home + next episode
# Home:
#  - Square hides the focused tile (Settings can't be hidden); L2/R2 move it left/right.
#    Saved in /data/ps_play/config/home_hidden.txt and home_order.txt.
#  - Settings > System > Show hidden tiles (setting 72) brings every tile back.
# Next episode:
#  - When an episode file ends (name with SxxEyy) and the next one is in the same folder
#    (next episode, or E01 of the next season), a "Next episode in 10 s" card appears:
#    Cross plays it now, Circle cancels; when the count reaches 0 it starts by itself.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# ---------- home customization ----------
s = rep(s, '''                            {{"Tutte le opzioni", d}}, "Sistema", ""});
        for (Tab &tab : tabs_)
        {
            if (tab.column >= static_cast<int>(tab.tiles.size()))''', '''                            {{"Tutte le opzioni", d}}, "Sistema", ""});
        home_customize(); // v8.26: hidden tiles and saved order
        for (Tab &tab : tabs_)
        {
            if (tab.column >= static_cast<int>(tab.tiles.size()))''')
s = rep(s, '''        if (input.is_pressed(Action::north) && !kbd_open_) // v8.18: global search''', '''        if (!kbd_open_ && tab_ >= 0 && tab_ < static_cast<int>(tabs_.size())) // v8.26: customize the home
        {
            Tab &ct = tabs_[static_cast<std::size_t>(tab_)];
            const int c = ct.column;
            if (c >= 0 && c < static_cast<int>(ct.tiles.size()))
            {
                if (input.is_pressed(Action::west) && ct.tiles[static_cast<std::size_t>(c)].page != Page::settings)
                {
                    const std::string nm = ct.tiles[static_cast<std::size_t>(c)].name;
                    home_hidden_.insert(nm);
                    home_save();
                    rebuild_home_tiles();
                    store_note_ = std::string(T("Hidden: ", "Nascosto: ")) + nm +
                                  T("  (Settings > System > Show hidden tiles)", "  (Impostazioni > Sistema > Mostra riquadri nascosti)");
                    feedback.play(audio::Cue::toggle, 0.85f);
                    return;
                }
                const int dir = input.is_pressed(Action::jump_next) ? 1 : input.is_pressed(Action::jump_prev) ? -1 : 0;
                if (dir && c + dir >= 0 && c + dir < static_cast<int>(ct.tiles.size()))
                {
                    std::swap(ct.tiles[static_cast<std::size_t>(c)], ct.tiles[static_cast<std::size_t>(c + dir)]);
                    ct.column = c + dir;
                    std::vector<std::string> names;
                    for (const Tile &t : ct.tiles) names.push_back(t.name);
                    home_order_[tab_] = names;
                    home_save();
                    feedback.play(audio::Cue::focus, 0.9f);
                    return;
                }
            }
        }
        if (input.is_pressed(Action::north) && !kbd_open_) // v8.18: global search''')
# setting 72
s = rep(s, '''            {T("Daily video limit", "Limite video giornaliero"), &day_limit_, 0, 5, nullptr},         // v8.23''',
        '''            {T("Daily video limit", "Limite video giornaliero"), &day_limit_, 0, 5, nullptr},         // v8.23
            {T("Show hidden tiles", "Mostra riquadri nascosti"), &tool_row_, 0, 0, kJbNames},          // v8.26''')
s = rep(s, '''            {20, 49, 62, 68, 70, 71, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.23: + 70, 71)''',
        '''            {20, 49, 62, 68, 70, 71, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 72, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.26: + 72)''')
s = rep(s, '''        Row rows[72]; // v8.10..v8.21 + v8.23: PIN, daily limit''', '''        Row rows[73]; // v8.10..v8.23 + v8.26: show hidden tiles''')
s = rep(s, '''        rows[70] = {T("Parental PIN", "PIN genitori"), ""}; // v8.23''', '''        rows[72] = {T("Show hidden tiles", "Mostra riquadri nascosti"), ""}; // v8.26
        std::snprintf(rows[72].value, 32, "%d", static_cast<int>(home_hidden_.size()));
        rows[70] = {T("Parental PIN", "PIN genitori"), ""}; // v8.23''')
s = rep(s, '''            else if (settings_sel_ == 68) stats_open(feedback);       // v8.16: your stats''', '''            else if (settings_sel_ == 72)                              // v8.26: show hidden tiles
            {
                home_hidden_.clear();
                home_save();
                rebuild_home_tiles();
                store_note_ = T("Every tile is back on the home", "Tutti i riquadri sono tornati nella home");
            }
            else if (settings_sel_ == 68) stats_open(feedback);       // v8.16: your stats''')

impl = r'''    // ================= v8.26: home + next episode =================
    std::set<std::string> home_hidden_;
    std::map<int, std::vector<std::string>> home_order_;
    bool home_loaded_ = false;
    void home_load()
    {
        home_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_hidden.txt"), "rb"))
        {
            char ln[300];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (ln[0]) home_hidden_.insert(ln); }
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_order.txt"), "rb"))
        {
            char ln[400];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                const char *bar = std::strchr(ln, '|');
                if (bar) home_order_[std::atoi(ln)].push_back(bar + 1);
            }
            std::fclose(f);
        }
    }
    void home_save()
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_hidden.txt"), "wb"))
        { for (const auto &n : home_hidden_) std::fprintf(f, "%s\n", n.c_str()); std::fclose(f); }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/home_order.txt"), "wb"))
        { for (const auto &kv : home_order_) for (const auto &n : kv.second) std::fprintf(f, "%d|%s\n", kv.first, n.c_str()); std::fclose(f); }
    }
    void home_customize()
    {
        if (!home_loaded_) home_load();
        for (int ti = 0; ti < static_cast<int>(tabs_.size()); ++ti)
        {
            auto &tiles = tabs_[static_cast<std::size_t>(ti)].tiles;
            tiles.erase(std::remove_if(tiles.begin(), tiles.end(), [this](const Tile &t) {
                            return t.page != Page::settings && home_hidden_.count(t.name) != 0; }), tiles.end());
            auto o = home_order_.find(ti);
            if (o == home_order_.end()) continue;
            std::stable_sort(tiles.begin(), tiles.end(), [&o](const Tile &a, const Tile &b) {
                auto pos = [&o](const std::string &n) {
                    const auto it = std::find(o->second.begin(), o->second.end(), n);
                    return it == o->second.end() ? 100000 : static_cast<int>(it - o->second.begin());
                };
                return pos(a.name) < pos(b.name);
            });
        }
    }
    // next episode
    std::string nextep_path_, nextep_done_for_;
    double nextep_t_ = -1;
    static std::string next_episode(const std::string &cur)
    {
        const MItem c = parse_name(cur);
        if (!c.series || c.se.size() < 6) return "";
        int cs = 0, ce = 0;
        if (std::sscanf(c.se.c_str(), "S%dE%d", &cs, &ce) != 2) return "";
        const std::string dir = cur.substr(0, cur.rfind('/'));
        std::string best;
        int best_s = 1 << 30, best_e = 1 << 30;
        if (DIR *d = ::opendir(dir.c_str()))
        {
            while (dirent *e = ::readdir(d))
            {
                if (e->d_name[0] == '.') continue;
                const std::string p = dir + "/" + e->d_name;
                if (!has_ext(e->d_name, {"mp4", "mkv", "avi", "m4v", "mov", "ts", "webm"}) || p == cur) continue;
                const MItem m = parse_name(p);
                int s2 = 0, e2 = 0;
                if (!m.series || kbd_lower(m.title) != kbd_lower(c.title) || std::sscanf(m.se.c_str(), "S%dE%d", &s2, &e2) != 2) continue;
                if (s2 < cs || (s2 == cs && e2 <= ce)) continue;          // only later episodes
                if (s2 < best_s || (s2 == best_s && e2 < best_e)) { best_s = s2; best_e = e2; best = p; }
            }
            ::closedir(d);
        }
        return best;
    }
    void nextep_tick(double dt, app::Feedback &feedback)
    {
        if (page_ != Page::video || from_iptv_) { nextep_t_ = -1; return; }
        if (nextep_t_ < 0)
        {
            if (!video_.eof() || nextep_done_for_ == media_path_) return;
            nextep_done_for_ = media_path_;
            nextep_path_ = next_episode(media_path_);
            if (!nextep_path_.empty()) nextep_t_ = 10.0;
            return;
        }
        nextep_t_ -= dt;
        if (nextep_t_ <= 0) nextep_play(feedback);
    }
    void nextep_play(app::Feedback &feedback)
    {
        nextep_t_ = -1;
        if (nextep_path_.empty() || !context_.mixer) return;
        const std::string p = nextep_path_;
        nextep_path_.clear();
        if (video_.open(p))
        {
            if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
            context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
            media_path_ = p;
            const MItem m = parse_name(p);
            media_name_ = m.title + " " + m.se;
            play_time_ = 0.0f;
            playing_ = true;
            resume_checked_ = false;
            record_history("video", media_name_, p);
            feedback.play(audio::Cue::open, 0.9f);
        }
    }
    void draw_nextep(gfx::DrawList &list) const
    {
        if (nextep_t_ < 0 || page_ != Page::video) return;
        const ui::Fonts &fonts = context_.fonts;
        const Rect c{1920 - 80 - 560, 760, 560, 190};
        list.shadow({c.x, c.y + 10, c.w, c.h}, 24, 28, Color::rgb(0x000000, 0.55f));
        list.rounded_rect(c, 24, Color::rgb(0x111318, 0.96f));
        char t[64];
        std::snprintf(t, sizeof(t), T("Next episode in %d s", "Prossimo episodio tra %d s"), static_cast<int>(nextep_t_) + 1);
        ui::text(list, fonts.semibold, t, c.x + 32, c.y + 52, 26, kWhite);
        const MItem m = parse_name(nextep_path_);
        const std::string nm = m.title + "  " + m.se;
        ui::text(list, fonts.regular, nm.c_str(), c.x + 32, c.y + 96, 22, kWhite.with_alpha(0.7f));
        list.rounded_rect({c.x + 32, c.y + 120, (c.w - 64) * static_cast<float>(1.0 - nextep_t_ / 10.0), 6}, 3, page_accent_);
        draw_hint_line(list, fonts.regular, T("X: play now  \xC2\xB7  O: cancel", "X: guarda ora  \xC2\xB7  O: annulla"),
                       c.x + 32, c.y + 166, 20, kWhite.with_alpha(0.6f));
    }
'''
s = rep(s, '    // ================= v8.25: movie & series library =================', impl + '    // ================= v8.25: movie & series library =================')
s = rep(s, '''                vol_apply_t_ = 0.0f; // altri punti riportano lo slot 1 a 1.0: si riapplica''', '''                vol_apply_t_ = 0.0f; // altri punti riportano lo slot 1 a 1.0: si riapplica''')
s = rep(s, '''            if (vexit_open_)
            {
                page_ate_back_ = true;''', '''            if (nextep_t_ >= 0) // v8.26: next-episode card
            {
                if (input.is_pressed(Action::confirm)) { nextep_play(feedback); break; }
                if (input.is_pressed(Action::back)) { nextep_t_ = -1; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); break; }
            }
            if (vexit_open_)
            {
                page_ate_back_ = true;''')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        nextep_tick(dt, feedback); // v8.26: next episode''')
s = rep(s, '''        draw_mlib(frame.overlay);      // v8.25''', '''        draw_mlib(frame.overlay);      // v8.25
        draw_nextep(frame.overlay);    // v8.26''')
save('src/concepts/psplay.cpp', s)
print('patch_v826_a_home_nextep: ok')
