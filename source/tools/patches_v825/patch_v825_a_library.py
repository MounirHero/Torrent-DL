# v8.25 (a): movie and series library with posters, "For you" rows
# In Video (the file browser in video mode) R2 opens the library: every video file of 40 MB or more
# in /data/ps_play and on USB drives, recognised from its file name (title, year, SxxEyy) and matched
# on the public Stremio Cinemeta catalog (no key) for poster and proper title. Results are cached in
# /data/ps_play/config/library_meta.txt, so each file is looked up once.
# Rows: Continue watching (stopped halfway), Recently added, Movies A-Z, Series.
# Up/Down: row, Left/Right: title, Cross: play, Circle or R2: close.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
impl = r'''    // ================= v8.25: movie & series library =================
    struct MItem { std::string path, title, year, poster, se; bool series = false; long mtime = 0; };
    std::mutex mlib_mx_;
    std::vector<MItem> mlib_all_;
    std::atomic<int> mlib_state_{0}; // 1 scanning, 2 ready
    bool mlib_open_ = false;
    int mlib_row_ = 0;
    std::vector<int> mlib_col_;
    std::vector<std::pair<std::string, std::vector<MItem>>> mlib_rows_;
    static std::string url_enc(const std::string &in)
    {
        std::string o;
        char b[4];
        for (unsigned char c : in)
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.') o += static_cast<char>(c);
            else { std::snprintf(b, sizeof(b), "%%%02X", c); o += b; }
        return o;
    }
    // "The.Movie.2019.1080p.WEB" -> title "The Movie", year "2019"; "Show.S01E05..." -> series
    static MItem parse_name(const std::string &path)
    {
        MItem m;
        m.path = path;
        std::string n = path.substr(path.rfind('/') + 1);
        const std::size_t dot = n.rfind('.');
        if (dot != std::string::npos) n.erase(dot);
        for (char &c : n) if (c == '.' || c == '_') c = ' ';
        std::string low = kbd_lower(n);
        std::size_t cut = n.size();
        for (std::size_t i = 0; i + 5 < low.size(); ++i) // SxxEyy
            if (low[i] == 's' && std::isdigit(static_cast<unsigned char>(low[i + 1])) && std::isdigit(static_cast<unsigned char>(low[i + 2])) &&
                low[i + 3] == 'e' && std::isdigit(static_cast<unsigned char>(low[i + 4])))
            {
                m.series = true;
                m.se = n.substr(i, low.find(' ', i) == std::string::npos ? std::string::npos : low.find(' ', i) - i);
                for (char &c : m.se) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                cut = std::min(cut, i);
                break;
            }
        for (std::size_t i = 0; i + 4 <= low.size(); ++i) // year 19xx/20xx
            if ((low.compare(i, 2, "19") == 0 || low.compare(i, 2, "20") == 0) && std::isdigit(static_cast<unsigned char>(low[i + 2])) &&
                std::isdigit(static_cast<unsigned char>(low[i + 3])) && (i == 0 || !std::isalnum(static_cast<unsigned char>(low[i - 1]))) &&
                (i + 4 == low.size() || !std::isalnum(static_cast<unsigned char>(low[i + 4]))) && i > 0)
            { if (m.year.empty()) m.year = n.substr(i, 4); cut = std::min(cut, i); break; }
        for (const char *tag : {" 2160p", " 1080p", " 720p", " 480p", " 4k", " x264", " x265", " h264", " h265", " hevc",
                                " web", " bluray", " brrip", " bdrip", " webrip", " hdr", " dvdrip", " ita", " eng", " multi", " ["})
        {
            const std::size_t p = low.find(tag);
            if (p != std::string::npos && p > 0) cut = std::min(cut, p);
        }
        m.title = n.substr(0, cut);
        while (!m.title.empty() && (m.title.back() == ' ' || m.title.back() == '-' || m.title.back() == '(')) m.title.pop_back();
        if (m.title.empty()) m.title = n;
        return m;
    }
    void mlib_scan()
    {
        if (mlib_state_.exchange(1) == 1) return;
        std::thread([this] {
            std::vector<std::pair<std::string, std::string>> found;
            static const char *kRoots[] = {"/data/ps_play", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3"};
            for (const char *r : kRoots)
                scan_media_into(r, {"mp4", "mkv", "avi", "m4v", "mov", "ts", "m2ts", "webm"}, found, 4);
            std::map<std::string, std::vector<std::string>> cache; // path -> title, year, poster
            const std::string cf = psplay::dp("/data/ps_play/config/library_meta.txt");
            if (FILE *f = std::fopen(cf.c_str(), "rb"))
            {
                char ln[2048];
                while (std::fgets(ln, sizeof(ln), f))
                {
                    ln[std::strcspn(ln, "\r\n")] = 0;
                    std::vector<std::string> p;
                    std::string cur;
                    for (const char *c = ln; *c; ++c) { if (*c == '\t') { p.push_back(cur); cur.clear(); } else cur += *c; }
                    p.push_back(cur);
                    if (p.size() >= 4) cache[p[0]] = {p[1], p[2], p[3]};
                }
                std::fclose(f);
            }
            std::vector<MItem> items;
            int lookups = 0;
            for (const auto &fv : found)
            {
                const std::string &path = fv.second;
                if (path.find("/cache/") != std::string::npos || path.find("/clips/") != std::string::npos) continue;
                struct stat st {};
                if (::stat(path.c_str(), &st) != 0 || st.st_size < (40LL << 20)) continue;
                MItem m = parse_name(path);
                m.mtime = static_cast<long>(st.st_mtime);
                auto c = cache.find(path);
                if (c != cache.end()) { m.title = c->second[0]; m.year = c->second[1]; m.poster = c->second[2]; }
                else if (lookups < 60)
                {
                    ++lookups;
                    std::string body;
                    const std::string url = std::string("https://v3-cinemeta.strem.io/catalog/") + (m.series ? "series" : "movie") +
                                            "/top/search=" + url_enc(m.title) + ".json";
                    if (psplay::http_get(url, body, 2 << 20) == 200)
                        if (cJSON *root = cJSON_Parse(body.c_str()))
                        {
                            const cJSON *metas = cJSON_GetObjectItem(root, "metas");
                            const cJSON *pick = nullptr;
                            for (int i = 0; cJSON_IsArray(metas) && i < cJSON_GetArraySize(metas) && i < 6; ++i)
                            {
                                const cJSON *e = cJSON_GetArrayItem(metas, i);
                                const cJSON *ri = cJSON_GetObjectItem(e, "releaseInfo");
                                if (!pick) pick = e;
                                if (!m.year.empty() && cJSON_IsString(ri) && std::strncmp(ri->valuestring, m.year.c_str(), 4) == 0) { pick = e; break; }
                            }
                            if (pick)
                            {
                                const cJSON *nm = cJSON_GetObjectItem(pick, "name"), *po = cJSON_GetObjectItem(pick, "poster"),
                                            *ri = cJSON_GetObjectItem(pick, "releaseInfo");
                                if (cJSON_IsString(nm)) m.title = nm->valuestring;
                                if (cJSON_IsString(po)) m.poster = po->valuestring;
                                if (cJSON_IsString(ri) && m.year.empty()) m.year = std::string(ri->valuestring).substr(0, 4);
                            }
                            cJSON_Delete(root);
                        }
                    if (FILE *f = std::fopen(cf.c_str(), "ab")) // remembered even when nothing matched
                    { std::fprintf(f, "%s\t%s\t%s\t%s\n", path.c_str(), m.title.c_str(), m.year.c_str(), m.poster.c_str()); std::fclose(f); }
                }
                items.push_back(m);
            }
            std::lock_guard<std::mutex> lk(mlib_mx_);
            mlib_all_.swap(items);
            mlib_state_.store(2);
        }).detach();
    }
    void mlib_build_rows()
    {
        std::vector<MItem> all;
        { std::lock_guard<std::mutex> lk(mlib_mx_); all = mlib_all_; }
        mlib_rows_.clear();
        std::vector<MItem> cont, recent = all, movies, series;
        for (const MItem &m : all)
        {
            if (const auto *rp = resume_of(m.path))
                if (rp->first > 10 && (rp->second == 0 || rp->first < rp->second - 60)) cont.push_back(m);
            (m.series ? series : movies).push_back(m);
        }
        std::sort(recent.begin(), recent.end(), [](const MItem &a, const MItem &b) { return a.mtime > b.mtime; });
        if (recent.size() > 15) recent.resize(15);
        std::sort(movies.begin(), movies.end(), [](const MItem &a, const MItem &b) { return kbd_lower(a.title) < kbd_lower(b.title); });
        std::sort(series.begin(), series.end(), [](const MItem &a, const MItem &b) {
            return kbd_lower(a.title) != kbd_lower(b.title) ? kbd_lower(a.title) < kbd_lower(b.title) : a.se < b.se; });
        if (!cont.empty()) mlib_rows_.push_back({T("Continue watching", "Continua a guardare"), cont});
        if (!recent.empty()) mlib_rows_.push_back({T("Recently added", "Aggiunti di recente"), recent});
        if (!movies.empty()) mlib_rows_.push_back({T("Movies A-Z", "Film dalla A alla Z"), movies});
        if (!series.empty()) mlib_rows_.push_back({T("Series", "Serie"), series});
        mlib_col_.assign(mlib_rows_.size(), 0);
        mlib_row_ = 0;
    }
    void mlib_update(const InputFrame &input, app::Feedback &feedback)
    {
        page_ate_back_ = true;
        if (input.is_pressed(Action::back) || input.is_pressed(Action::jump_next)) { mlib_open_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (mlib_state_.load() == 2 && mlib_rows_.empty()) mlib_build_rows();
        if (mlib_rows_.empty()) return;
        const int nr = static_cast<int>(mlib_rows_.size());
        if (input.nav == Direction::down && mlib_row_ < nr - 1) { ++mlib_row_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && mlib_row_ > 0) { --mlib_row_; feedback.play(audio::Cue::focus, 0.8f); }
        int &col = mlib_col_[static_cast<std::size_t>(mlib_row_)];
        const int nc = static_cast<int>(mlib_rows_[static_cast<std::size_t>(mlib_row_)].second.size());
        if (input.nav == Direction::right && col < nc - 1) { ++col; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::left && col > 0) { --col; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.is_pressed(Action::confirm) && nc > 0 && context_.mixer)
        {
            const MItem m = mlib_rows_[static_cast<std::size_t>(mlib_row_)].second[static_cast<std::size_t>(col)];
            if (video_.open(m.path))
            {
                if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                media_path_ = m.path;
                media_name_ = m.series ? m.title + " " + m.se : m.title;
                play_time_ = 0.0f;
                playing_ = true;
                resume_checked_ = false;
                record_history("video", media_name_, m.path);
                mlib_open_ = false;
                page_accent_ = accent_or(Color::rgb(0x4b8fe8));
                apply_palette(false);
                page_ = Page::video;
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
                store_note_ = video_.error().empty() ? T("Cannot open this video", "Impossibile aprire il video") : video_.error();
        }
    }
    void draw_mlib(gfx::DrawList &list) const
    {
        if (!mlib_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.97f));
        ui::text(list, fonts.display, T("Movies & series", "Film e serie"), 90, 100, 44, kWhite);
        if (mlib_rows_.empty())
        {
            ui::text(list, fonts.regular, mlib_state_.load() == 1 ? T("Looking for your videos and their posters...", "Cerco i tuoi video e le loro locandine...")
                                                                 : T("No videos of 40 MB or more found.", "Nessun video da 40 MB in su trovato."),
                     90, 170, 24, kWhite.with_alpha(0.6f));
            return;
        }
        const float pw = 200, ph = 300, gap = 28, row_h = 400;
        const int first_row = std::max(0, mlib_row_ - 1);
        auto &cc = psplay::CoverCache::get();
        for (int r = first_row; r < static_cast<int>(mlib_rows_.size()) && r < first_row + 3; ++r)
        {
            const float y = 150 + (r - first_row) * row_h;
            const auto &row = mlib_rows_[static_cast<std::size_t>(r)];
            ui::text(list, fonts.semibold, row.first.c_str(), 90, y + 30, 28, r == mlib_row_ ? kWhite : kWhite.with_alpha(0.6f));
            const int col = mlib_col_[static_cast<std::size_t>(r)];
            const int start = std::max(0, col - 3);
            for (int i = start; i < static_cast<int>(row.second.size()) && i < start + 8; ++i)
            {
                const MItem &m = row.second[static_cast<std::size_t>(i)];
                const float x = 90 + (i - start) * (pw + gap);
                const bool sel = r == mlib_row_ && i == col;
                const Rect pr{x, y + 50, pw, ph};
                std::uint32_t t = 0;
                if (!m.poster.empty()) { t = cc.texture_if_ready(m.poster); if (!t) cc.texture(m.poster); }
                if (t) list.image(t, pr, gfx::kFullUv, kWhite, 12.0f);
                else
                {
                    list.gradient_rect(pr, 12, gfx::mix(Color::rgb(0x18203a), page_accent_, 0.25f), Color::rgb(0x0b0f1a));
                    ui::paragraph(list, fonts.semibold, m.title.c_str(), pr.x + 14, pr.y + 40, 20, pr.w - 28, 26, kWhite.with_alpha(0.8f), 5);
                }
                if (sel) list.bordered_rect({pr.x - 5, pr.y - 5, pr.w + 10, pr.h + 10}, 16, Color::rgb(0x000000, 0.0f), 4, kWhite);
                if (const auto *rp = resume_of(m.path))
                    if (rp->first > 10 && rp->second > 0)
                    {
                        list.rounded_rect({pr.x, pr.y + pr.h - 6, pr.w, 6}, 3, Color::rgb(0x000000, 0.6f));
                        list.rounded_rect({pr.x, pr.y + pr.h - 6, pr.w * std::clamp(rp->first / static_cast<float>(rp->second), 0.0f, 1.0f), 6}, 3, page_accent_);
                    }
                if (sel)
                {
                    const std::string lab = m.title + (m.series ? "  " + m.se : m.year.empty() ? "" : "  (" + m.year + ")");
                    ui::text(list, fonts.semibold, lab.c_str(), 90, y + ph + 86, 24, kWhite);
                }
            }
        }
        draw_hint_line(list, fonts.regular, T("Up/Down: row  \xC2\xB7  Left/Right: title  \xC2\xB7  X: play  \xC2\xB7  O: close",
                                              "Su/Giu: riga  \xC2\xB7  Sx/Dx: titolo  \xC2\xB7  X: guarda  \xC2\xB7  O: chiudi"),
                       960, 1050, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.24: RSS feeds =================', impl + '    // ================= v8.24: RSS feeds =================')
n = s.find('    void update_files(')
body_open = s.find('{', n) + 1
s = s[:body_open] + '''
        if (mlib_open_) { mlib_update(input, feedback); return; } // v8.25: movie library
        if (files_mode_ == FilesMode::video && input.is_pressed(Action::jump_next)) // v8.25
        {
            mlib_open_ = true;
            mlib_rows_.clear();
            if (mlib_state_.load() != 1) { mlib_state_.store(0); mlib_scan(); }
            feedback.play(audio::Cue::modal_open, 0.85f);
            return;
        }''' + s[body_open:]
s = rep(s, '''        draw_rec_badge(frame.overlay); // v8.24''', '''        draw_rec_badge(frame.overlay); // v8.24
        draw_mlib(frame.overlay);      // v8.25''')
save('src/concepts/psplay.cpp', s)
print('patch_v825_a_library: ok')
