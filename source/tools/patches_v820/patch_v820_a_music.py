# v8.20 (a): music - karaoke, synced lyrics, internet radio
#  - Karaoke (L2 on the Music page): the mixer removes the centre of the mix above ~150 Hz on the
#    music deck, where the lead voice usually sits; bass and kick drum stay.
#  - Synced lyrics: a .lrc file next to the song (same name) is shown on the Music page, the
#    current line large and the next one below.
#  - Radio (Options on the Music page): the most played MP3 stations from Radio Browser
#    (public, no key); Square switches between worldwide and Italy. Cross plays.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# --- mixer: karaoke on deck 0 ---
h = load('src/audio/mixer.hpp')
h = rep(h, '''    void set_eq(int preset); // 0 FLAT, 1 VOICE, 2 CINEMA, 3 NIGHT''',
        '''    void set_eq(int preset); // 0 FLAT, 1 VOICE, 2 CINEMA, 3 NIGHT
    void set_karaoke(bool on) { karaoke_.store(on); } // v8.20: remove the centre voice from deck 0
    bool karaoke() const { return karaoke_.load(); }''')
h = rep(h, '''    int eq_preset_ = 0;''', '''    int eq_preset_ = 0;
    std::atomic<bool> karaoke_{false}; // v8.20
    float kara_lp_ = 0.0f;''')
save('src/audio/mixer.hpp', h)
m = load('src/audio/mixer.cpp')
m = rep(m, '''            if (gain <= 0.0f)
                continue;
            ml += stream_buffer_[s][static_cast<std::size_t>(frame) * 2] * gain * music;
            mr += stream_buffer_[s][static_cast<std::size_t>(frame) * 2 + 1] * gain * music;''',
        '''            if (gain <= 0.0f)
                continue;
            float sl = stream_buffer_[s][static_cast<std::size_t>(frame) * 2];
            float sr = stream_buffer_[s][static_cast<std::size_t>(frame) * 2 + 1];
            if (s == 0 && karaoke_.load(std::memory_order_relaxed)) // v8.20: karaoke
            {
                const float mid = (sl + sr) * 0.5f;
                kara_lp_ += 0.0194f * (mid - kara_lp_); // ~150 Hz: keep bass and kick in the centre
                const float voice = mid - kara_lp_;
                sl -= voice * 0.92f;
                sr -= voice * 0.92f;
            }
            ml += sl * gain * music;
            mr += sr * gain * music;''')
save('src/audio/mixer.cpp', m)

s = load('src/concepts/psplay.cpp')
# --- keys on the Music page ---
n = s.find('        case Page::music:', s.find('        case Page::music:') + 1)
assert n > 0
s = s[:n] + '''        case Page::music:
            if (radio_open_) { radio_update(input, feedback); break; } // v8.20
            if (input.is_pressed(Action::jump_prev) && context_.mixer) // v8.20: karaoke
            {
                const bool on = !context_.mixer->karaoke();
                context_.mixer->set_karaoke(on);
                store_note_ = on ? T("Karaoke on: the lead voice is removed", "Karaoke attivo: la voce viene tolta")
                                 : T("Karaoke off", "Karaoke spento");
                feedback.play(audio::Cue::toggle, 0.85f);
            }
            if (input.is_pressed(Action::menu)) { radio_open(feedback); break; } // v8.20: radio
''' + s[n + len('        case Page::music:\n'):]
# --- lyrics + radio implementation ---
impl = r'''    // ================= v8.20: music =================
    // synced lyrics (.lrc next to the song); elapsed time counted by the app (pauses excluded)
    std::string lrc_for_;
    std::vector<std::pair<double, std::string>> lrc_;
    double music_elapsed_ = 0;
    void lyrics_tick(double dt)
    {
        const std::string cur = user_music_.current();
        if (cur != lrc_for_)
        {
            lrc_for_ = cur;
            music_elapsed_ = 0;
            lrc_.clear();
            const std::size_t dot = cur.rfind('.');
            if (!cur.empty() && dot != std::string::npos)
                if (FILE *f = std::fopen((cur.substr(0, dot) + ".lrc").c_str(), "rb"))
                {
                    char ln[512];
                    while (std::fgets(ln, sizeof(ln), f))
                    {
                        ln[std::strcspn(ln, "\r\n")] = 0;
                        // one or more [mm:ss.xx] tags, then the text
                        const char *p = ln;
                        std::vector<double> ts;
                        while (*p == '[')
                        {
                            int mm = 0; double ss = 0;
                            if (std::sscanf(p, "[%d:%lf]", &mm, &ss) == 2) ts.push_back(mm * 60.0 + ss);
                            const char *e = std::strchr(p, ']');
                            if (!e) break;
                            p = e + 1;
                        }
                        for (double t : ts) lrc_.push_back({t, p});
                    }
                    std::fclose(f);
                    std::sort(lrc_.begin(), lrc_.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
                }
        }
        if (!cur.empty() && !user_music_.paused()) music_elapsed_ += dt;
    }
    void draw_lyrics(gfx::DrawList &list) const
    {
        if (page_ != Page::music || lrc_.empty()) return;
        int at = -1;
        for (int i = 0; i < static_cast<int>(lrc_.size()); ++i)
            if (lrc_[static_cast<std::size_t>(i)].first <= music_elapsed_) at = i;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({360, 760, 1200, 150}, 24, Color::rgb(0x05070f, 0.55f));
        if (at >= 0)
            ui::text(list, fonts.display, lrc_[static_cast<std::size_t>(at)].second.c_str(), 960, 822, 36, kWhite, gfx::Align::center);
        if (at + 1 < static_cast<int>(lrc_.size()))
            ui::text(list, fonts.regular, lrc_[static_cast<std::size_t>(at + 1)].second.c_str(), 960, 878, 24,
                     kWhite.with_alpha(0.5f), gfx::Align::center);
    }
    // internet radio from Radio Browser
    struct Station { std::string name, url, info; };
    bool radio_open_ = false;
    int radio_sel_ = 0, radio_italy_ = 0;
    std::mutex radio_mx_;
    std::vector<Station> radio_;
    std::atomic<int> radio_state_{0};
    void radio_open(app::Feedback &feedback)
    {
        radio_open_ = true;
        radio_sel_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
        if (radio_state_.exchange(1) == 1) return;
        { std::lock_guard<std::mutex> lk(radio_mx_); radio_.clear(); }
        const bool italy = radio_italy_ != 0;
        std::thread([this, italy] {
            std::string body;
            const std::string url = std::string("https://de1.api.radio-browser.info/json/stations/search?codec=MP3&order=clickcount"
                                                "&reverse=true&limit=80&hidebroken=true") + (italy ? "&countrycode=IT" : "");
            std::vector<Station> v;
            if (psplay::http_get(url, body, 4 << 20) == 200)
            {
                cJSON *root = cJSON_Parse(body.c_str());
                for (int i = 0; root && i < cJSON_GetArraySize(root); ++i)
                {
                    const cJSON *e = cJSON_GetArrayItem(root, i);
                    const cJSON *nm = cJSON_GetObjectItem(e, "name"), *u = cJSON_GetObjectItem(e, "url_resolved");
                    const cJSON *cc = cJSON_GetObjectItem(e, "countrycode"), *br = cJSON_GetObjectItem(e, "bitrate");
                    if (!cJSON_IsString(nm) || !cJSON_IsString(u) || std::strncmp(u->valuestring, "http", 4) != 0) continue;
                    char inf[64];
                    std::snprintf(inf, sizeof(inf), "%s  \xC2\xB7  %d kbps", cJSON_IsString(cc) ? cc->valuestring : "",
                                  cJSON_IsNumber(br) ? br->valueint : 0);
                    v.push_back({nm->valuestring, u->valuestring, inf});
                }
                if (root) cJSON_Delete(root);
            }
            std::lock_guard<std::mutex> lk(radio_mx_);
            radio_.swap(v);
            radio_state_.store(2);
        }).detach();
    }
    void radio_update(const InputFrame &input, app::Feedback &feedback)
    {
        page_ate_back_ = true;
        if (input.is_pressed(Action::back) || input.is_pressed(Action::menu)) { radio_open_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.is_pressed(Action::west) && radio_state_.load() != 1) // worldwide / Italy
        {
            radio_italy_ = !radio_italy_;
            radio_state_.store(0);
            radio_open(feedback);
            return;
        }
        std::lock_guard<std::mutex> lk(radio_mx_);
        const int n = static_cast<int>(radio_.size());
        if (input.nav == Direction::down && radio_sel_ < n - 1) { ++radio_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && radio_sel_ > 0) { --radio_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::confirm) && n > 0 && context_.mixer)
        {
            const Station st = radio_[static_cast<std::size_t>(radio_sel_)];
            if (user_music_.play_stream(*context_.mixer, st.url, st.name))
            {
                user_music_.set_paused(false);
                store_note_ = std::string(T("Radio: ", "Radio: ")) + st.name;
                radio_open_ = false;
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
            {
                store_note_ = std::string(T("This station did not start: ", "Questa stazione non parte: ")) + st.name;
                feedback.play(audio::Cue::error, 0.8f);
            }
        }
    }
    void draw_radio(gfx::DrawList &list) const
    {
        if (!radio_open_ || page_ != Page::music) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.88f));
        ui::text(list, fonts.display, radio_italy_ ? T("Radio  \xC2\xB7  Italy", "Radio  \xC2\xB7  Italia")
                                                   : T("Radio  \xC2\xB7  Worldwide", "Radio  \xC2\xB7  Mondo"), 120, 130, 40, kWhite);
        std::vector<Station> v;
        { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(radio_mx_)); v = radio_; }
        if (v.empty())
            ui::text(list, fonts.regular, radio_state_.load() == 1 ? T("Loading stations...", "Caricamento delle stazioni...")
                                                                  : T("No stations: check the connection.", "Nessuna stazione: controlla la connessione."),
                     120, 220, 24, kWhite.with_alpha(0.6f));
        const int n = static_cast<int>(v.size()), vis = 11;
        const int first = std::clamp(radio_sel_ - vis / 2, 0, std::max(0, n - vis));
        for (int i = first; i < n && i < first + vis; ++i)
        {
            const float y = 180 + (i - first) * 72.0f;
            const bool sel = i == radio_sel_;
            if (sel) list.rounded_rect({100, y, 1720, 64}, 14, page_accent_.with_alpha(0.3f));
            const std::string nm = fonts.semibold.font ? fonts.semibold.font->fit(v[static_cast<std::size_t>(i)].name, 26, 1300) : v[static_cast<std::size_t>(i)].name;
            ui::text(list, sel ? fonts.semibold : fonts.regular, nm.c_str(), 130, y + 42, 26, kWhite);
            ui::text(list, fonts.regular, v[static_cast<std::size_t>(i)].info.c_str(), 1800, y + 42, 18, kWhite.with_alpha(0.5f), gfx::Align::right);
        }
        draw_hint_line(list, fonts.regular, T("X: play  \xC2\xB7  Square: worldwide/Italy  \xC2\xB7  O: close",
                                              "X: ascolta  \xC2\xB7  Quadrato: mondo/Italia  \xC2\xB7  O: chiudi"),
                       960, 1040, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.18: global search =================', impl + '    // ================= v8.18: global search =================')
s = rep(s, '''        draw_gsearch(frame.overlay);    // v8.18''', '''        draw_gsearch(frame.overlay);    // v8.18
        draw_lyrics(frame.overlay);     // v8.20
        draw_radio(frame.overlay);      // v8.20''')
s = rep(s, '''        video_time_tick(dt); // v8.16: hours of video for Your stats''',
        '''        video_time_tick(dt); // v8.16: hours of video for Your stats
        lyrics_tick(dt);     // v8.20: synced lyrics''')
save('src/concepts/psplay.cpp', s)
print('patch_v820_a_music: ok')
