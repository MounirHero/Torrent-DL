# v8.81 (a): Homebrew Store (Emulators > Homebrew Shop).
#  - Search: Triangle opens the keyboard; title, developer and genres match.
#  - Genres: L2/R2 go through All, Favourites and the genres of the catalog (from the entries' tags, most common first).
#  - Favourites: Square marks the selected game (config/hh_favs.txt); a FAV badge on its card.
#  - Detail: every screenshot of the game (hhub kept only the first), changing every 3 s with dots; the file size, asked in the
#    background only for the selected game after 0.4 s (a few KB requested, Content-Length read) - the grid stays fast.
#  The catalog counter now counts the whole catalog, so filtering does not rebuild the list on every frame.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/hhub.hpp')
h = rep(h, '''    std::string slug, title, developer, license, platform, typetag, description, date, rom, shot, tags, website;''',
        '''    std::string slug, title, developer, license, platform, typetag, description, date, rom, shot, tags, website;
    std::vector<std::string> shots; // v8.81: every screenshot (shot = the first)''')
h = rep(h, '''        if (cJSON_IsString(s) && has_ext(s->valuestring, {".png", ".jpg", ".jpeg"}))
        {
            e.shot = s->valuestring;
            break;
        }''', '''        if (cJSON_IsString(s) && has_ext(s->valuestring, {".png", ".jpg", ".jpeg"}))
        {
            if (e.shot.empty()) e.shot = s->valuestring;
            if (e.shots.size() < 8) e.shots.push_back(s->valuestring); // v8.81: all of them for the detail pane
        }''')
save('src/psplay/hhub.hpp', h)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const int keep = hh_list_.focus();
        hh_items_ = std::move(items);
        hh_count_ = static_cast<int>(hh_items_.size());''', '''        const int keep = hh_list_.focus();
        hh_count_ = static_cast<int>(items.size()); // v8.81: the whole catalog (the filters below must not change it)
        {
            std::map<std::string, int> freq;
            for (const auto &e : items)
            {
                std::size_t a = 0;
                while (a < e.tags.size())
                {
                    std::size_t b = e.tags.find(", ", a);
                    const std::string t = e.tags.substr(a, b == std::string::npos ? std::string::npos : b - a);
                    if (!t.empty()) ++freq[t];
                    if (b == std::string::npos) break;
                    a = b + 2;
                }
            }
            std::vector<std::pair<int, std::string>> byf;
            for (const auto &f : freq) byf.push_back({-f.second, f.first});
            std::sort(byf.begin(), byf.end());
            hh_genres_.clear();
            for (std::size_t k = 0; k < byf.size() && k < 14; ++k) hh_genres_.push_back(byf[k].second);
            hh_genre_ = std::clamp(hh_genre_, 0, static_cast<int>(hh_genres_.size()) + 1);
        }
        items.erase(std::remove_if(items.begin(), items.end(), [this](const psplay::hhub::Entry &e) { return !hh_match(e); }), items.end());
        hh_items_ = std::move(items);''')
s = rep(s, '''        { // v8.70: grid navigation (3 columns); the list keeps the focus for the detail pane''', '''        if (input.is_pressed(Action::north)) { kbd_open(91, feedback, hh_q_); return; } // v8.81: search
        if (input.is_pressed(Action::jump_next) || input.is_pressed(Action::jump_prev)) // v8.81: genre filter
        {
            const int ng = static_cast<int>(hh_genres_.size()) + 2;
            hh_genre_ = (hh_genre_ + (input.is_pressed(Action::jump_next) ? 1 : ng - 1)) % ng;
            hh_count_ = -1;
            hh_refresh();
            hh_list_.set_focus(0, true);
            feedback.play(audio::Cue::tab, 0.85f);
            return;
        }
        if (input.is_pressed(Action::west)) // v8.81: favourite
        {
            const int f = hh_list_.focus();
            if (f >= 0 && f < static_cast<int>(hh_items_.size()))
            {
                const std::string slug = hh_items_[static_cast<std::size_t>(f)].slug;
                if (!hh_favs_.erase(slug)) hh_favs_.insert(slug);
                hh_favs_save();
                store_note_ = hh_favs_.count(slug) ? T("Added to favourites", "Aggiunto ai preferiti") : T("Removed from favourites", "Tolto dai preferiti");
                if (hh_genre_ == 1) { hh_count_ = -1; hh_refresh(); }
                feedback.play(audio::Cue::toggle, 0.85f);
            }
            return;
        }
        hh_size_probe(); // v8.81: size of the selected game's file
        { // v8.70: grid navigation (3 columns); the list keeps the focus for the detail pane''')
s = rep(s, '''        if (kbd_target_ == 76) // v8.59: Moonlight - add a PC by address''', '''        if (kbd_target_ == 91) // v8.81: Homebrew Shop search
        {
            hh_q_ = q;
            while (!hh_q_.empty() && hh_q_.back() == ' ') hh_q_.pop_back();
            while (!hh_q_.empty() && hh_q_.front() == ' ') hh_q_.erase(0, 1);
            hh_count_ = -1;
            hh_refresh();
            hh_list_.set_focus(0, true);
            return;
        }
        if (kbd_target_ == 76) // v8.59: Moonlight - add a PC by address''')
# drawing: filters line, FAV badge, screenshots carousel, size, hints
s = rep(s, '''        ui::text(list, fonts.display, T("Homebrew Shop", "Shop homebrew"), kMargin, 150, 46, kWhite);''', '''        ui::text(list, fonts.display, T("Homebrew Shop", "Shop homebrew"), kMargin, 150, 46, kWhite);
        { // v8.81: search and genre
            const std::string g = hh_genre_ == 0 ? T("All", "Tutti") : hh_genre_ == 1 ? T("Favourites", "Preferiti")
                                : hh_genres_[static_cast<std::size_t>(std::clamp(hh_genre_ - 2, 0, std::max(0, static_cast<int>(hh_genres_.size()) - 1)))];
            std::string f = std::string(T("Genre: ", "Genere: ")) + g + "  (L2/R2)    " + (hh_q_.empty() ? std::string(T("Search: Triangle", "Cerca: Triangolo")) : std::string(T("Search: ", "Cerca: ")) + "\\"" + hh_q_ + "\\"") +
                            "    " + std::to_string(hh_items_.size()) + T(" games", " giochi");
            ui::text(list, fonts.regular, f.c_str(), kMargin + 420, 150, 20, kWhite.with_alpha(0.65f));
        }''')
s = rep(s, '''                if (::access(hh_rom_path(e).c_str(), F_OK) == 0)
                {''', '''                if (hh_favs_.count(e.slug)) // v8.81: favourite
                {
                    list.rounded_rect({r.x + 12, r.y + 12, 58, 28}, 14, Color::rgb(0xf1c40f));
                    ui::text(list, fonts.semibold, "FAV", r.x + 41, r.y + 32, 14, Color::rgb(0x1a1400), gfx::Align::center);
                }
                if (::access(hh_rom_path(e).c_str(), F_OK) == 0)
                {''')
s = rep(s, '''            if (const std::uint32_t tex = e.shot.empty() ? 0 : psplay::CoverCache::get().texture(psplay::hhub::file_url(e, e.shot)))''', '''            const std::size_t nsh = e.shots.size(); // v8.81: every screenshot, one every 3 s
            const std::string shot_now = nsh ? e.shots[static_cast<std::size_t>(clock_ / 3.0) % nsh] : e.shot;
            for (std::size_t k = 0; nsh > 1 && k < nsh; ++k)
                list.circle(shot.x + shot.w / 2 - (nsh - 1) * 9.0f + k * 18.0f, shot.y + shot.h + 16, 4,
                            k == static_cast<std::size_t>(clock_ / 3.0) % nsh ? kWhite : kWhite.with_alpha(0.3f));
            if (const std::uint32_t tex = shot_now.empty() ? 0 : psplay::CoverCache::get().texture(psplay::hhub::file_url(e, shot_now)))''')
s = rep(s, '''            line(T("GENRE", "GENERE"), e.tags);''', '''            line(T("GENRE", "GENERE"), e.tags);
            { // v8.81: size, asked in the background for the selected game only
                std::lock_guard<std::mutex> lk(hh_size_mx_);
                auto it = hh_size_.find(e.slug);
                line(T("SIZE", "DIMENSIONE"), it == hh_size_.end() ? std::string("...") : it->second > 0 ? psplay::catalog::human_size(static_cast<std::uint64_t>(it->second)) : std::string("-"));
            }''')
s = rep(s, '''                                      : T("Cross: download \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Circle: close",
                                          "Croce: scarica \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Cerchio: chiudi"),''', '''                                      : T("Cross: download \\xC2\\xB7 Triangle: search \\xC2\\xB7 L2/R2: genre \\xC2\\xB7 Square: favourite \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Circle: close",
                                          "Croce: scarica \\xC2\\xB7 Triangolo: cerca \\xC2\\xB7 L2/R2: genere \\xC2\\xB7 Quadrato: preferito \\xC2\\xB7 L1/R1: console \\xC2\\xB7 Cerchio: chiudi"),''')
impl = r'''    // ================= v8.81: Homebrew Store - search, genres, favourites, sizes =================
    std::string hh_q_;
    int hh_genre_ = 0; // 0 all, 1 favourites, 2.. hh_genres_
    std::vector<std::string> hh_genres_;
    std::set<std::string> hh_favs_;
    bool hh_favs_loaded_ = false;
    mutable std::mutex hh_size_mx_;
    std::map<std::string, long long> hh_size_; // slug -> bytes (-1 unknown)
    int hh_size_focus_ = -1;
    double hh_size_t_ = 0.0;
    std::string hh_size_want_;
    void hh_favs_load()
    {
        if (hh_favs_loaded_) return;
        hh_favs_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/hh_favs.txt"), "rb"))
        {
            char ln[256];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (ln[0]) hh_favs_.insert(ln); }
            std::fclose(f);
        }
    }
    void hh_favs_save()
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/hh_favs.txt"), "wb"))
        {
            for (const auto &x : hh_favs_) std::fprintf(f, "%s\n", x.c_str());
            std::fclose(f);
        }
    }
    bool hh_match(const psplay::hhub::Entry &e)
    {
        hh_favs_load();
        auto low = [](std::string x) { for (char &c : x) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return x; };
        if (!hh_q_.empty())
        {
            const std::string q = low(hh_q_);
            if (low(e.title).find(q) == std::string::npos && low(e.developer).find(q) == std::string::npos && low(e.tags).find(q) == std::string::npos) return false;
        }
        if (hh_genre_ == 1) return hh_favs_.count(e.slug) > 0;
        if (hh_genre_ >= 2 && hh_genre_ - 2 < static_cast<int>(hh_genres_.size()))
            return (", " + e.tags + ", ").find(", " + hh_genres_[static_cast<std::size_t>(hh_genre_ - 2)] + ", ") != std::string::npos;
        return true;
    }
    void hh_size_probe() // after 0.4 s on a game, ask its file size once (a few KB, Content-Length)
    {
        const int f = hh_list_.focus();
        if (f != hh_size_focus_) { hh_size_focus_ = f; hh_size_t_ = clock_; return; }
        if (f < 0 || f >= static_cast<int>(hh_items_.size()) || clock_ - hh_size_t_ < 0.4) return;
        const auto &e = hh_items_[static_cast<std::size_t>(f)];
        {
            std::lock_guard<std::mutex> lk(hh_size_mx_);
            if (hh_size_.count(e.slug) || hh_size_want_ == e.slug) return;
            hh_size_want_ = e.slug;
        }
        const std::string slug = e.slug, url = psplay::hhub::file_url(e, e.rom);
        std::thread([this, slug, url] {
            psplay::log::thread_enter("hh_size");
            psplay::HttpProgress prog;
            psplay::g_http_prog = &prog;
            std::string body;
            const int st = psplay::http_get(url, body, 8192);
            psplay::g_http_prog = nullptr;
            long long sz = prog.total.load();
            if (sz <= 0 && st == 200 && body.size() < 8192) sz = static_cast<long long>(body.size());
            std::lock_guard<std::mutex> lk(hh_size_mx_);
            hh_size_[slug] = sz > 0 ? sz : -1;
            hh_size_want_.clear();
        }).detach();
    }
'''
s = rep(s, '    // ================= v8.80: ROM names for libretro-thumbnails =================', impl + '    // ================= v8.80: ROM names for libretro-thumbnails =================')
save('src/concepts/psplay.cpp', s)
print('patch_v881_a_hbstore: ok')
