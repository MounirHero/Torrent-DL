# v8.92 (b): Stremio "next episode" in the home hero.
#  - When an episode of a series starts (sx_play from the episode's sources), PS Play remembers the series, its poster and
#    the season/episode in config/stremio_last.txt.
#  - The Streaming / Stremio hero then offers "Next episode: <series>" first: it opens the series page (Cinemeta directly
#    when the addons are not loaded yet - it answers for IMDb ids) and, when the episode list arrives, selects the season
#    and the episode after the one watched (the first with a higher season/episode, specials of season 0 skipped). Cross
#    then shows its sources as usual.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''kHeroMoon, kHeroVnc, kHeroVoice };''', '''kHeroMoon, kHeroVnc, kHeroVoice, kHeroNextEp }; // v8.92: + next episode''')
s = rep(s, '''                    if (dt_mode_ == 1 && tag >= 0 && tag < static_cast<int>(dt_eps_.size()))
                    {
                        dt_mode_ = 2;''', '''                    if (dt_mode_ == 1 && tag >= 0 && tag < static_cast<int>(dt_eps_.size()))
                    {
                        dt_ep_cur_ = tag; // v8.92: the episode whose sources are shown
                        dt_mode_ = 2;''')
s = rep(s, '''    void sx_play(const SxStream &st, app::Feedback &feedback)
    {
        PP_TRACE("PsPlay::sx_play"); // v8.30: flight recorder''', '''    void sx_play(const SxStream &st, app::Feedback &feedback)
    {
        PP_TRACE("PsPlay::sx_play"); // v8.30: flight recorder
        if (!st.url.empty() && dt_item_.type == "series" && dt_ep_cur_ >= 0 && dt_ep_cur_ < static_cast<int>(dt_eps_.size())) // v8.92
        {
            const SxEpisode &e = dt_eps_[static_cast<std::size_t>(dt_ep_cur_)];
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/stremio_last.txt"), "wb"))
            {
                std::fprintf(f, "%s\\n%s\\n%s\\n%d\\n%d\\n", dt_item_.id.c_str(), dt_item_.name.c_str(), dt_item_.poster.c_str(), e.season, e.episode);
                std::fclose(f);
            }
            PPL_I("stremio", "last episode: %s S%02dE%02d", dt_item_.name.c_str(), e.season, e.episode);
        }''')
s = rep(s, '''                dt_note_ = dt_eps_.empty() ? T("No episodes in the metadata", "Nessun episodio nei metadati") : "";
                if (dt_mode_ == 1)
                    dt_build_list();''', '''                dt_note_ = dt_eps_.empty() ? T("No episodes in the metadata", "Nessun episodio nei metadati") : "";
                int want = -1; // v8.92: opened from the hero - the episode after the one watched
                if (dt_want_s_ >= 0)
                {
                    for (std::size_t k = 0; k < dt_eps_.size() && want < 0; ++k)
                    {
                        const SxEpisode &e = dt_eps_[k];
                        if (e.season > 0 && (e.season > dt_want_s_ || (e.season == dt_want_s_ && e.episode > dt_want_e_))) want = static_cast<int>(k);
                    }
                    if (want >= 0)
                        for (std::size_t i = 0; i < dt_seasons_.size(); ++i)
                            if (dt_seasons_[i] == dt_eps_[static_cast<std::size_t>(want)].season) dt_season_ = static_cast<int>(i);
                    dt_want_s_ = dt_want_e_ = -1;
                }
                if (dt_mode_ == 1)
                    dt_build_list();
                if (want >= 0 && dt_mode_ == 1)
                {
                    const auto &its = dt_list_.items();
                    for (std::size_t i = 0; i < its.size(); ++i)
                        if (its[i].tag == want) { dt_list_.set_focus(static_cast<int>(i), true); break; }
                    dt_note_ = std::string(T("Next episode: ", "Prossimo episodio: ")) + "S" + std::to_string(dt_eps_[static_cast<std::size_t>(want)].season) + "E" +
                               std::to_string(dt_eps_[static_cast<std::size_t>(want)].episode) + T("  \\xC2\\xB7  Cross: sources", "  \\xC2\\xB7  Croce: fonti");
                }''')
s = rep(s, '''    StreamItem dt_item_;''', '''    StreamItem dt_item_;
    int dt_ep_cur_ = -1;               // v8.92: episode whose sources are shown
    int dt_want_s_ = -1, dt_want_e_ = -1; // v8.92: open on the episode after S/E''')
# hero: offer the next episode first on Streaming / Stremio
s = rep(s, '''            if (tile.page == Page::iptv) hero_iptv_now(h); // v8.88: what is on now''', '''            if (tile.page == Page::iptv) hero_iptv_now(h); // v8.88: what is on now
            if (tile.page == Page::stremio || tile.page == Page::streaming) // v8.92: the next episode of the last series
            {
                const SxLast l = sx_last();
                if (!l.id.empty())
                {
                    h.acts.push_back({std::string(T("Next episode: ", "Prossimo episodio: ")) + l.name.substr(0, 26), kHeroNextEp, ""});
                    h.lines.push_back(std::string(T("Last watched: ", "Ultimo visto: ")) + l.name + "  S" + std::to_string(l.season) + "E" + std::to_string(l.episode));
                }
            }''')
s = rep(s, '''        case kHeroResume:
        {''', '''        case kHeroNextEp: // v8.92
        {
            const SxLast l = sx_last();
            if (l.id.empty()) break;
            open_page(Page::stremio, feedback);
            StreamItem it;
            it.id = l.id; it.type = "series"; it.name = l.name; it.poster = l.poster;
            sx_open_detail_item(it, l.season, l.episode, feedback);
            break;
        }
        case kHeroResume:
        {''')
impl = r'''    // ================= v8.92: Stremio next episode =================
    struct SxLast { std::string id, name, poster; int season = 0, episode = 0; };
    mutable SxLast sx_last_cache_;
    mutable double sx_last_t_ = -100.0;
    SxLast sx_last() const
    {
        if (clock_ - sx_last_t_ > 5.0)
        {
            sx_last_t_ = clock_;
            sx_last_cache_ = SxLast{};
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/stremio_last.txt"), "rb"))
            {
                char b[5][1024] = {};
                for (int i = 0; i < 5 && std::fgets(b[i], sizeof(b[i]), f); ++i) b[i][std::strcspn(b[i], "\r\n")] = 0;
                std::fclose(f);
                sx_last_cache_.id = b[0]; sx_last_cache_.name = b[1]; sx_last_cache_.poster = b[2];
                sx_last_cache_.season = std::atoi(b[3]); sx_last_cache_.episode = std::atoi(b[4]);
            }
        }
        return sx_last_cache_;
    }
    // like sx_open_detail, for a given series; when the episodes arrive, the one after season/episode is selected
    void sx_open_detail_item(const StreamItem &it, int season, int episode, app::Feedback &feedback)
    {
        dt_item_ = it;
        stream_detail_ = true;
        ++dt_gen_;
        dt_streams_.clear();
        dt_eps_.clear();
        dt_seasons_.clear();
        dt_season_ = 0;
        dt_ep_cur_ = -1;
        dt_want_s_ = season;
        dt_want_e_ = episode;
        dt_mode_ = 1;
        std::string base;
        if (const SxAddon *a = sx_active_addon(); a && a->has_meta) base = a->base;
        for (const SxAddon &a : sx_addons_) if (base.empty() && a.has_meta) base = a.base;
        if (base.empty()) base = "https://v3-cinemeta.strem.io"; // answers for IMDb ids even before the addons load
        sx_submit(kSxMeta, dt_gen_, 0, base + "/meta/series/" + dt_item_.id + ".json", 6 * 3600);
        dt_note_ = "Loading seasons and episodes...";
        dt_build_list();
        PPL_I("stremio", "next episode: %s after S%02dE%02d", it.name.c_str(), season, episode);
        feedback.play(audio::Cue::modal_open, 0.9f);
    }
'''
s = rep(s, '    void sx_open_detail(app::Feedback &feedback)\n', impl + '    void sx_open_detail(app::Feedback &feedback)\n')
save('src/concepts/psplay.cpp', s)
print('patch_v892_b_nextep: ok')
