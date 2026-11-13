# v8.27 (a): Mix of the day
# PS Play counts how many times each song is played (/data/ps_play/stats/plays.txt). The radio panel
# on the Music page (Options) gets a fourth mode with Square: "Mix of the day" - your most played
# songs plus a selection of the others that changes every day (same mix all day long). Cross on a
# song puts the whole mix in the playlist, in order, and starts from that song.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# count plays
s = rep(s, '''    bool bgm_play(int idx, app::Feedback *feedback)
    {
        if (idx < 0 || idx >= static_cast<int>(music_.size()))
            return false;
        const auto &tr = music_[static_cast<std::size_t>(idx)];''', '''    bool bgm_play(int idx, app::Feedback *feedback)
    {
        if (idx < 0 || idx >= static_cast<int>(music_.size()))
            return false;
        const auto &tr = music_[static_cast<std::size_t>(idx)];
        plays_add(tr.second); // v8.27: for Mix of the day''')
impl = r'''    // ================= v8.27: Mix of the day =================
    std::map<std::string, int> plays_;
    bool plays_loaded_ = false;
    void plays_load()
    {
        plays_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/plays.txt"), "rb"))
        {
            char ln[1200];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                char *tab = std::strrchr(ln, '\t');
                if (tab) { *tab = 0; plays_[ln] = std::atoi(tab + 1); }
            }
            std::fclose(f);
        }
    }
    void plays_add(const std::string &path)
    {
        if (!plays_loaded_) plays_load();
        ++plays_[path];
        ::mkdir(psplay::dp("/data/ps_play/stats"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stats/plays.txt"), "wb"))
        {
            for (const auto &kv : plays_) std::fprintf(f, "%s\t%d\n", kv.first.c_str(), kv.second);
            std::fclose(f);
        }
    }
    // up to 8 most played + the others shuffled with today's date as seed, 30 songs at most
    std::vector<std::pair<std::string, std::string>> daily_mix()
    {
        if (!plays_loaded_) plays_load();
        std::vector<std::pair<std::string, std::string>> top, rest;
        std::vector<std::pair<int, std::size_t>> ranked;
        for (std::size_t i = 0; i < music_.size(); ++i)
        {
            const auto it = plays_.find(music_[i].second);
            if (it != plays_.end() && it->second > 0) ranked.push_back({it->second, i});
        }
        std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        std::set<std::size_t> used;
        for (std::size_t k = 0; k < ranked.size() && k < 8; ++k) { top.push_back(music_[ranked[k].second]); used.insert(ranked[k].second); }
        for (std::size_t i = 0; i < music_.size(); ++i) if (!used.count(i)) rest.push_back(music_[i]);
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        unsigned seed = static_cast<unsigned>((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
        for (std::size_t i = rest.size(); i > 1; --i)
        {
            seed = seed * 1103515245u + 12345u;
            std::swap(rest[i - 1], rest[(seed >> 8) % i]);
        }
        std::vector<std::pair<std::string, std::string>> mix = top;
        // favourites first, then the rest in today's order
        for (std::size_t i = 0; i < rest.size() && mix.size() < 30; ++i) mix.push_back(rest[i]);
        return mix;
    }
'''
s = rep(s, '    // ================= v8.26: home + next episode =================', impl + '    // ================= v8.26: home + next episode =================')
# radio panel: mode 3 = Mix of the day
s = rep(s, '''        const bool pods = radio_italy_ == 2; // v8.24: podcasts''', '''        const bool pods = radio_italy_ == 2; // v8.24: podcasts
        if (radio_italy_ == 3) // v8.27: Mix of the day (local songs, no network)
        {
            std::vector<Station> v;
            for (const auto &tr : daily_mix())
            {
                const auto it = plays_.find(tr.second);
                const int n = it == plays_.end() ? 0 : it->second;
                v.push_back({tr.first, tr.second, n > 0 ? std::to_string(n) + T(" plays", " ascolti") : T("new today", "nuovo oggi")});
            }
            std::lock_guard<std::mutex> lk(radio_mx_);
            radio_.swap(v);
            radio_state_.store(2);
            return;
        }''')
s = rep(s, '''            radio_italy_ = (radio_italy_ + 1) % 3; // v8.24: worldwide -> Italy -> podcasts''',
        '''            radio_italy_ = (radio_italy_ + 1) % 4; // v8.24/v8.27: worldwide -> Italy -> podcasts -> mix of the day''')
s = rep(s, '''        if (input.is_pressed(Action::confirm) && n > 0 && context_.mixer)
        {
            const Station st = radio_[static_cast<std::size_t>(radio_sel_)];''', '''        if (input.is_pressed(Action::confirm) && n > 0 && radio_italy_ == 3) // v8.27: play the mix
        {
            std::vector<std::pair<std::string, std::string>> mix;
            for (const Station &st : radio_) mix.push_back({st.name, st.url});
            music_ = mix;
            mu_mode_ = 0; // in order
            radio_open_ = false;
            if (bgm_play(radio_sel_, &feedback))
                store_note_ = T("Mix of the day", "Mix del giorno");
            return;
        }
        if (input.is_pressed(Action::confirm) && n > 0 && context_.mixer)
        {
            const Station st = radio_[static_cast<std::size_t>(radio_sel_)];''')
s = rep(s, '''        ui::text(list, fonts.display, radio_italy_ == 2 ? T("Podcasts", "Podcast")''',
        '''        ui::text(list, fonts.display, radio_italy_ == 3 ? T("Mix of the day", "Mix del giorno")
                                     : radio_italy_ == 2 ? T("Podcasts", "Podcast")''')
s = rep(s, '''T("X: play  \\xC2\\xB7  Square: worldwide/Italy/podcasts  \\xC2\\xB7  O: close",
                                              "X: ascolta  \\xC2\\xB7  Quadrato: mondo/Italia/podcast  \\xC2\\xB7  O: chiudi"),''',
        '''T("X: play  \\xC2\\xB7  Square: worldwide/Italy/podcasts/mix  \\xC2\\xB7  O: close",
                                              "X: ascolta  \\xC2\\xB7  Quadrato: mondo/Italia/podcast/mix  \\xC2\\xB7  O: chiudi"),''')
save('src/concepts/psplay.cpp', s)
print('patch_v827_a_daily_mix: ok')
