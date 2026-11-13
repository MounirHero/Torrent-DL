# v8.82 (a): navigation history, wider global search, notification center, high contrast.
#  - Circle goes back to the previous page (close_page used to go home every time). The history is kept by watching page
#    changes every frame (many pages switch by assigning page_, not through open_page); playback pages (video, player,
#    emulator in game) and the first-run wizard are never return targets; going home clears it; at most 12. Holding Circle
#    0.6 s goes home.
#  - Global search also finds music (plays it), settings (opens the settings on that row, in its section and subpage) and
#    the app's sections (opens them). The result colour table grows with the new kinds (it was indexed by kind).
#  - Notification center: events - download finished / failed, torrent finished, new Jailbreak News story - appear as a
#    short note and in an "Events" section of the notification panel (Cross opens the page, Square removes the event).
#  - High contrast (Settings > General > Accessibility): faint text drawn solid everywhere (ui::text and ui::paragraph) and a
#    darker home background.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
f = load('src/ui/fonts.hpp')
f = rep(f, '''inline float text(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                  float baseline, float size, gfx::Color color, gfx::Align align = gfx::Align::left,
                  float tracking = 0.0f)
{''', '''inline bool g_high_contrast = false; // v8.82: Settings > Accessibility > High contrast
inline gfx::Color hc_color(gfx::Color c) { if (g_high_contrast && c.a < 0.9f) c.a = 0.9f; return c; }
inline float text(gfx::DrawList &list, const FontRef &font, std::string_view value, float x,
                  float baseline, float size, gfx::Color color, gfx::Align align = gfx::Align::left,
                  float tracking = 0.0f)
{
    color = hc_color(color);''')
f = rep(f, '''                       float y, float size, float width, float line_height, gfx::Color color,
                       int max_lines = 99, gfx::Align align = gfx::Align::left)
{''', '''                       float y, float size, float width, float line_height, gfx::Color color,
                       int max_lines = 99, gfx::Align align = gfx::Align::left)
{
    color = hc_color(color); // v8.82''')
save('src/ui/fonts.hpp', f)
s = load('src/concepts/psplay.cpp')
# ---- navigation history
s = rep(s, '''    void close_page(app::Feedback &feedback)
    {
        page_ = Page::home;
        apply_palette(false);
        feedback.play(audio::Cue::back);
    }''', '''    void close_page(app::Feedback &feedback)
    {
        while (!nav_stack_.empty()) // v8.82: back to the previous page
        {
            const Page p = nav_stack_.back();
            nav_stack_.pop_back();
            if (p != page_)
            {
                nav_popping_ = true;
                page_ = p;
                apply_palette(false);
                feedback.play(audio::Cue::back);
                return;
            }
        }
        page_ = Page::home;
        apply_palette(false);
        feedback.play(audio::Cue::back);
    }''')
s = rep(s, '''            voice_update(input, feedback); // v8.72: hold L3 to speak''', '''            nav_tick(input, feedback);     // v8.82: navigation history, hold Circle for home
            notif_events_tick();           // v8.82: notification center events
            voice_update(input, feedback); // v8.72: hold L3 to speak''')
# ---- global search: music, settings, sections
s = rep(s, '''                gsearch_res_.push_back({4, history_[static_cast<std::size_t>(i)].first, T("Recent", "Recenti"), "", i});''', '''                gsearch_res_.push_back({4, history_[static_cast<std::size_t>(i)].first, T("Recent", "Recenti"), "", i});
        for (int i = 0; i < static_cast<int>(music_.size()) && gsearch_res_.size() < 340; ++i) // v8.82: music
            if (hit(music_[static_cast<std::size_t>(i)].first))
                gsearch_res_.push_back({5, music_[static_cast<std::size_t>(i)].first, T("Music", "Musica"), "", i});
        if (set_index_.empty()) { sr_mute_ = true; gfx::DrawList scratch; draw_settings(scratch); sr_mute_ = false; } // v8.82: settings
        for (int i = 0; i < static_cast<int>(set_index_.size()) && gsearch_res_.size() < 380; ++i)
            if (hit(set_index_[static_cast<std::size_t>(i)].label))
                gsearch_res_.push_back({6, set_index_[static_cast<std::size_t>(i)].label, std::string(T("Setting", "Impostazione")) + "  \\xC2\\xB7  " + set_index_[static_cast<std::size_t>(i)].where, "", i});
        for (int ti = 0; ti < static_cast<int>(tabs_.size()); ++ti) // v8.82: the app's sections
            for (int k = 0; k < static_cast<int>(tabs_[static_cast<std::size_t>(ti)].tiles.size()) && gsearch_res_.size() < 400; ++k)
            {
                const Tile &t = tabs_[static_cast<std::size_t>(ti)].tiles[static_cast<std::size_t>(k)];
                if (t.data.empty() && (hit(tile_label(t)) || hit(t.name)))
                    gsearch_res_.push_back({7, tile_label(t), T("Section", "Sezione"), std::to_string(ti), k});
            }''')
s = rep(s, '''        else
        {
            files_sel_ = r.idx;
            page_ = Page::recenti;
        }
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);''', '''        else if (r.kind == 5) // v8.82: a song
        {
            if (r.idx >= 0 && r.idx < static_cast<int>(music_.size())) bgm_play(r.idx, &feedback);
            page_ = Page::music;
        }
        else if (r.kind == 6) // v8.82: a setting - its section, its subpage, the row itself
        {
            if (r.idx >= 0 && r.idx < static_cast<int>(set_index_.size()))
            {
                const SetIdx &x = set_index_[static_cast<std::size_t>(r.idx)];
                settings_section_ = x.section;
                set_sub_ = x.sub;
                settings_sel_ = x.id;
            }
            page_ = Page::settings;
        }
        else if (r.kind == 7) // v8.82: a section of the app
        {
            const int ti = std::atoi(r.key.c_str());
            if (ti >= 0 && ti < static_cast<int>(tabs_.size()) && r.idx >= 0 && r.idx < static_cast<int>(tabs_[static_cast<std::size_t>(ti)].tiles.size()))
            {
                tab_ = ti;
                tabs_[static_cast<std::size_t>(ti)].column = r.idx;
                gsearch_open_ = false;
                hero_force_tap_ = true; // the tile's own opening code, next frame
                return;
            }
        }
        else
        {
            files_sel_ = r.idx;
            page_ = Page::recenti;
        }
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);''')
s = rep(s, '''        static const unsigned kCol[] = {0, 0x3ddc84, 0x5dade2, 0xf5a623, 0xbb8fce};''',
        '''        static const unsigned kCol[] = {0, 0x3ddc84, 0x5dade2, 0xf5a623, 0xbb8fce, 0xf06292, 0x9aa5b1, 0x4dd0e1}; // v8.82: + music, setting, section''')
# settings index for the search, built where the rows are filled
s = rep(s, '''        if (ppw::wanted("settings") && clock_ - web_set_pub_t_ >= 0.5) // v8.79: the web panel's settings, exactly as shown here''', '''        if (set_index_.empty()) // v8.82: settings index for the global search
        {
            const int keep_sub = set_sub_;
            set_sub_ = -1;
            for (int gi = 0; gi < kSetGroups; ++gi)
            {
                const int *grp = set_group(gi);
                for (int k = 0; grp[k] >= 0; ++k)
                {
                    if (grp[k] >= 100)
                    {
                        const int sn = std::clamp(grp[k] - 100, 0, kSettingSubCount - 1);
                        for (int m = 0; kSettingSubs[sn][m] >= 0; ++m)
                        {
                            const int id = kSettingSubs[sn][m];
                            set_index_.push_back({rows[id].label ? rows[id].label : "", std::string(kSecNames[gi]) + " > " + set_sub_name(sn), gi, sn, id});
                        }
                    }
                    else
                        set_index_.push_back({rows[grp[k]].label ? rows[grp[k]].label : "", kSecNames[gi], gi, -1, grp[k]});
                }
            }
            set_sub_ = keep_sub;
        }
        if (ppw::wanted("settings") && clock_ - web_set_pub_t_ >= 0.5) // v8.79: the web panel's settings, exactly as shown here''')
# ---- notification center: events
s = rep(s, '''            notif_cache_ = notif_entries_build();''', '''            notif_cache_ = notif_entries_build();
            for (const NotifEvent &ev : notif_events_) // v8.82: events, newest first, after the live activity
            {
                NotifEntry e{T("EVENT", "EVENTO"), ev.title, ev.when, -1.0f, ev.col, ev.target};
                e.kind = 6;
                e.id = ev.id;
                e.removable = true;
                notif_cache_.push_back(std::move(e));
            }''')
s = rep(s, '''        else if (e.kind == 1) // v8.77: stop what is playing''', '''        else if (e.kind == 6) // v8.82: an event
            notif_events_.erase(std::remove_if(notif_events_.begin(), notif_events_.end(), [&](const NotifEvent &x) { return x.id == e.id; }), notif_events_.end());
        else if (e.kind == 1) // v8.77: stop what is playing''')
s = rep(s, '''            nw_state_.store(2);''', '''            nw_state_.store(2);
            nw_fresh_.store(true); // v8.82: the notification center checks for a new top story''')
# ---- high contrast setting (row 88, Accessibility)
s = rep(s, '''            {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), &tool_row_, 0, 0, kJbNames},          // v8.72
        };''', '''            {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), &tool_row_, 0, 0, kJbNames},          // v8.72
            {T("High contrast", "Alto contrasto"), &tool_row_, 0, 0, kJbNames},                                // v8.82
        };''')
s = rep(s, '''        {81, 87, 76, 8, 18, -1},            // 101 Accessibility (v8.72: + voice commands; 16 Swap X/O stays hidden)''',
        '''        {81, 87, 88, 76, 8, 18, -1},        // 101 Accessibility (v8.72: + voice; v8.82: + high contrast; 16 Swap X/O hidden)''')
s = rep(s, '''        Row rows[88]; // v8.10..v8.70 + v8.72: voice commands''', '''        Row rows[89]; // v8.10..v8.72 + v8.82: high contrast''')
s = rep(s, '''        rows[87] = {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), ""}; // v8.72 (ON/OFF pill)''', '''        rows[88] = {T("High contrast", "Alto contrasto"), ""}; // v8.82 (ON/OFF pill)
        std::snprintf(rows[88].value, 32, "%s", kOnOff[ui::g_high_contrast ? 1 : 0]);
        rows[87] = {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), ""}; // v8.72 (ON/OFF pill)''')
s = rep(s, '''            else if (settings_sel_ == 87)                               // v8.72: voice commands''', '''            else if (settings_sel_ == 88)                               // v8.82: high contrast
            {
                ui::g_high_contrast = !ui::g_high_contrast;
                if (FILE *hf = std::fopen(psplay::dp("/data/ps_play/config/high_contrast.txt"), "wb")) { std::fprintf(hf, "%d\\n", ui::g_high_contrast ? 1 : 0); std::fclose(hf); }
                feedback.play(audio::Cue::toggle, 0.85f);
            }
            else if (settings_sel_ == 87)                               // v8.72: voice commands''')
s = rep(s, '''            if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "rb")) // v8.77''', '''            if (FILE *hf = std::fopen(psplay::dp("/data/ps_play/config/high_contrast.txt"), "rb")) // v8.82
            { int h = 0; if (std::fscanf(hf, "%d", &h) == 1) ui::g_high_contrast = h != 0; std::fclose(hf); }
            if (FILE *bf = std::fopen(psplay::dp("/data/ps_play/config/brightness.txt"), "rb")) // v8.77''')
s = rep(s, '''        draw_wallpaper(list); // v6.4: sfondo personalizzato''', '''        draw_wallpaper(list); // v6.4: sfondo personalizzato
        if (ui::g_high_contrast) // v8.82: a calmer background behind solid text
            list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000, 0.45f));''')
impl = r'''    // ================= v8.82: navigation history, settings index, notification center =================
    std::vector<Page> nav_stack_;
    Page nav_seen_ = Page::home;
    bool nav_popping_ = false;
    double back_hold_ = 0.0;
    bool back_hold_fired_ = false;
    static bool nav_keepable(Page p) { return p != Page::home && p != Page::video && p != Page::player && p != Page::emuplay && p != Page::wizard; }
    void nav_tick(const InputFrame &input, app::Feedback &feedback)
    {
        if (page_ != nav_seen_)
        {
            if (page_ == Page::home) nav_stack_.clear();
            else if (!nav_popping_ && nav_keepable(nav_seen_) && (nav_stack_.empty() || nav_stack_.back() != nav_seen_))
            {
                nav_stack_.push_back(nav_seen_);
                if (nav_stack_.size() > 12) nav_stack_.erase(nav_stack_.begin());
            }
            nav_seen_ = page_;
            nav_popping_ = false;
        }
        if (input.is_held(Action::back) && page_ != Page::home && !kbd_open_) // hold Circle: straight home
        {
            back_hold_ += 1.0 / 60.0;
            if (back_hold_ >= 0.6 && !back_hold_fired_)
            {
                back_hold_fired_ = true;
                nav_stack_.clear();
                if (page_ == Page::video || page_ == Page::player) { video_.close(); playing_ = false; }
                page_ = Page::home;
                nav_seen_ = Page::home;
                apply_palette(false);
                feedback.play(audio::Cue::back, 0.9f);
            }
        }
        else { back_hold_ = 0.0; back_hold_fired_ = false; }
    }
    struct SetIdx { std::string label, where; int section, sub, id; };
    mutable std::vector<SetIdx> set_index_;
    struct NotifEvent { int id; std::string title, when; Color col; Page target; };
    std::vector<NotifEvent> notif_events_;
    int notif_event_seq_ = 1;
    std::map<int, int> notif_dl_seen_;   // download id -> last state
    int notif_bt_seen_[3] = {-1, -1, -1};
    std::atomic<bool> nw_fresh_{false};
    double notif_ev_t_ = -10.0;
    void notif_event(const std::string &title, Color col, Page target)
    {
        char when[16];
        const std::time_t now = std::time(nullptr);
        std::strftime(when, sizeof(when), "%H:%M", std::localtime(&now));
        notif_events_.insert(notif_events_.begin(), {notif_event_seq_++, title, when, col, target});
        if (notif_events_.size() > 20) notif_events_.pop_back();
        store_note_ = title;
        notif_cache_t_ = -1.0;
        PPL_I("notif", "event: %s", title.c_str());
    }
    void notif_events_tick() // downloads, torrents and news, checked every 2 s
    {
        if (clock_ - notif_ev_t_ < 2.0) return;
        notif_ev_t_ = clock_;
        pp_dl_info info[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = info[i];
            auto it = notif_dl_seen_.find(d.id);
            const int was = it == notif_dl_seen_.end() ? -1 : it->second;
            if (was >= 0 && was != d.state)
            {
                const std::string name = d.label[0] ? d.label : d.dest;
                if (d.state == PP_DL_DONE) notif_event(std::string(T("Download finished: ", "Download completato: ")) + name, Color::rgb(0x58d68d), Page::downloads);
                else if (d.state == PP_DL_ERROR) notif_event(std::string(T("Download failed: ", "Download fallito: ")) + name, Color::rgb(0xe74c3c), Page::downloads);
            }
            notif_dl_seen_[d.id] = d.state;
        }
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st;
            const int now_st = psplay::bt_slot_status(sl, &st) == 0 ? st.status : -1;
            if (notif_bt_seen_[sl] >= 0 && notif_bt_seen_[sl] != 4 && now_st == 4)
                notif_event(std::string(T("Torrent finished: ", "Torrent completato: ")) + (st.name[0] ? st.name : "torrent"), Color::rgb(0x58d68d), Page::torrent);
            notif_bt_seen_[sl] = now_st;
        }
        if (nw_fresh_.exchange(false))
        {
            std::string top_link, top_title;
            {
                std::lock_guard<std::mutex> lk(nw_mx_);
                if (!nw_items_.empty()) { top_link = nw_items_[0].link; top_title = nw_items_[0].title; }
            }
            std::string seen;
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/news_seen.txt"), "rb")) { char ln[1024] = ""; if (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; seen = ln; } std::fclose(f); }
            if (!top_link.empty() && top_link != seen)
            {
                if (!seen.empty()) notif_event(std::string(T("New on Jailbreak News: ", "Novita' su Jailbreak News: ")) + top_title, Color::rgb(0x2e86c1), Page::news);
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/news_seen.txt"), "wb")) { std::fprintf(f, "%s\n", top_link.c_str()); std::fclose(f); }
            }
        }
    }
'''
s = rep(s, '    // ================= v8.81: Homebrew Store - search, genres, favourites, sizes =================', impl + '    // ================= v8.81: Homebrew Store - search, genres, favourites, sizes =================')
save('src/concepts/psplay.cpp', s)
print('patch_v882_a_nav_search_notif: ok')
