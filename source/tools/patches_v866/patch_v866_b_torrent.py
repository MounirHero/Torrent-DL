# v8.66 (b): Torrent page in clear sections - Downloading / Paused or failed / Completed / Search results / .torrent
# files - and a QR (top right) to add magnets or .torrent files from the phone's Web Panel. Completed torrents are kept
# in config/torrent_done.txt (name|path, path = the engine's stream_path) and listed for as long as the file exists,
# also after the engine slot is freed; Cross on a completed video or song plays it.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void tr_rebuild()
    {
        tr_dirty_ = false;
        std::vector<ui::ListItem> v;
        {
            ui::ListItem h;
            h.title = T("Active", "Attivi");
            h.header = true;
            v.push_back(std::move(h));
        }
        add_bt_rows(v);''', '''    void tr_rebuild()
    {
        tr_dirty_ = false;
        std::vector<ui::ListItem> v;
        add_bt_sections(v); // v8.66: downloading / paused or failed / completed''')
impl = r'''    // ================= v8.66: torrent sections =================
    std::vector<std::pair<std::string, std::string>> tr_done_; // completed: name, path
    double tr_done_t_ = -10.0;
    std::string tr_done_file() const { return psplay::data_root() + "/config/torrent_done.txt"; }
    void tr_done_load()
    {
        tr_done_.clear();
        if (FILE *f = std::fopen(tr_done_file().c_str(), "rb"))
        {
            char ln[1024];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                const char *bar = std::strchr(ln, '|');
                if (bar) tr_done_.push_back({std::string(ln, static_cast<std::size_t>(bar - ln)), bar + 1});
            }
            std::fclose(f);
        }
    }
    void tr_done_add(const std::string &name, const std::string &path) // checks the list in memory (loaded every 3 s)
    {
        for (const auto &d : tr_done_) if (d.second == path) return;
        ::mkdir((psplay::data_root() + "/config").c_str(), 0777);
        if (FILE *f = std::fopen(tr_done_file().c_str(), "ab")) { std::fprintf(f, "%s|%s\n", name.c_str(), path.c_str()); std::fclose(f); }
        tr_done_.push_back({name, path});
    }
    void add_bt_sections(std::vector<ui::ListItem> &v)
    {
        auto header = [&](const std::string &t) { ui::ListItem h; h.title = t; h.header = true; v.push_back(std::move(h)); };
        auto slot_row = [&](int sl, const pp_bt_dl_status &st) {
            ui::ListItem it;
            it.title = st.name[0] ? st.name : T("Torrent (getting metadata)", "Torrent (metadati in arrivo)");
            char sub[220];
            std::snprintf(sub, sizeof(sub), "%s  \xC2\xB7  %d peers  \xC2\xB7  %.0f KB/s  \xC2\xB7  ready from the start %d%%%s%s", bt_state(st),
                          st.peers_connected, st.down_speed_kbps, st.ready_percent, st.error_msg[0] ? "  \xC2\xB7  " : "", st.error_msg);
            it.subtitle = sub;
            it.value = std::to_string(st.progress) + "%";
            it.badge = st.paused ? "PAUSED" : st.status == 4 ? "DONE" : st.status == 5 ? "ERROR" : st.ready_percent >= 2 ? "WATCH" : "";
            it.tag = 1000 + sl;
            return it;
        };
        if (tr_done_.empty() || clock_ - tr_done_t_ > 3.0) { tr_done_load(); tr_done_t_ = clock_; } // not from disk on every rebuild
        pp_bt_dl_status sts[3];
        bool have[3] = {false, false, false};
        for (int sl = 0; sl < 3; ++sl)
        {
            have[sl] = psplay::bt_slot_status(sl, &sts[sl]) == 0;
            if (have[sl] && sts[sl].status == 4 && sts[sl].stream_path[0]) tr_done_add(sts[sl].name, sts[sl].stream_path); // remember it
        }
        int n = 0;
        header(T("Downloading", "In download"));
        for (int sl = 0; sl < 3; ++sl)
            if (have[sl] && !sts[sl].paused && sts[sl].status != 4 && sts[sl].status != 5) { v.push_back(slot_row(sl, sts[sl])); ++n; }
        if (n == 0) header(T("   Nothing downloading (up to 3 at once)", "   Nessun download (fino a 3 insieme)"));
        n = 0;
        for (int sl = 0; sl < 3; ++sl)
            if (have[sl] && (sts[sl].paused || sts[sl].status == 5))
            {
                if (n++ == 0) header(T("Paused or failed", "In pausa o falliti"));
                v.push_back(slot_row(sl, sts[sl]));
            }
        n = 0;
        for (int sl = 0; sl < 3; ++sl)
            if (have[sl] && sts[sl].status == 4)
            {
                if (n++ == 0) header(T("Completed", "Completati"));
                v.push_back(slot_row(sl, sts[sl]));
            }
        for (std::size_t i = 0; i < tr_done_.size(); ++i)
        {
            struct stat fst {};
            if (::stat(tr_done_[i].second.c_str(), &fst) != 0) continue; // only while the file exists
            bool in_slot = false;
            for (int sl = 0; sl < 3; ++sl) if (have[sl] && tr_done_[i].second == sts[sl].stream_path) in_slot = true;
            if (in_slot) continue;
            if (n++ == 0) header(T("Completed", "Completati"));
            ui::ListItem it;
            it.title = tr_done_[i].first;
            it.subtitle = tr_done_[i].second;
            char sz[32];
            std::snprintf(sz, sizeof(sz), "%.1f GB", static_cast<double>(fst.st_size) / (1024.0 * 1024.0 * 1024.0));
            it.value = sz;
            it.badge = "DONE";
            it.tag = 3000 + static_cast<int>(i);
            v.push_back(std::move(it));
        }
    }
'''
s = rep(s, '    // ================= v8.66: Spotify-like music player =================', impl + '    // ================= v8.66: Spotify-like music player =================')
s = rep(s, '''        else if (tag >= 2000 && tag - 2000 < static_cast<int>(torrent_files_.size()))''', '''        else if (tag >= 3000 && tag - 3000 < static_cast<int>(tr_done_.size())) // v8.66: a completed torrent
        {
            const std::string p = tr_done_[static_cast<std::size_t>(tag - 3000)].second;
            const FType ft = fm_type(p, false);
            if ((ft == FType::video || ft == FType::audio) && context_.mixer && video_.open(p))
            {
                if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                media_path_ = p;
                media_name_ = p.substr(p.find_last_of('/') + 1);
                play_time_ = 0.0f;
                playing_ = true;
                resume_checked_ = false;
                page_accent_ = accent_or(Color::rgb(0x4b8fe8));
                apply_palette(false);
                page_ = Page::video;
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
                tr_note_ = std::string(T("Saved in ", "Salvato in ")) + p;
        }
        else if (tag >= 2000 && tag - 2000 < static_cast<int>(torrent_files_.size()))''')
s = rep(s, '''        page_header(list, "Media", "Torrent");
        ui::text(list, context_.fonts.regular,''', '''        page_header(list, "Media", "Torrent");
        if (!webpanel_.url().empty()) // v8.66: add magnets or .torrent files from the phone
        {
            draw_qr_small(list, webpanel_.url(), 1824 - 132, 96, 132);
            ui::text(list, context_.fonts.regular, T("Add from the phone", "Aggiungi dal telefono"), 1824 - 150, 132, 17,
                     kWhite.with_alpha(0.55f), gfx::Align::right);
            ui::text(list, context_.fonts.regular, T("magnets and .torrent files", "magnet e file .torrent"), 1824 - 150, 158, 15,
                     kWhite.with_alpha(0.4f), gfx::Align::right);
        }
        ui::text(list, context_.fonts.regular,''')
save('src/concepts/psplay.cpp', s)
print('patch_v866_b_torrent: ok')
