# v8.39 (a): batch - scheduled save backups (idea 10), fastest mirror (idea 88)
#  1. Settings > System > Back up saves (setting 75): Off / Weekly / Daily. About a minute after
#     PS Play starts, if a backup is due, the saves of every installed game are copied in the
#     background (same backup as the game page, marked "_auto"); the 3 newest automatic backups
#     per game are kept, older automatic ones are removed (manual ones are never touched).
#  2. Fastest mirror: when a Shop game has two or more mirrors, the first 512 KB of each (max 4)
#     are timed in the background and the download starts on the fastest one; mirrors that only
#     answer with a small page (file hosts) are tried after the measured ones. The order is kept
#     for the automatic switch on failure (v8.12).
#  3. Two Italian leftovers in the game-page backup result ("Ripristino", "con errori").
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# ---- 1. setting 75 ----
s = rep(s, '''            {T("Save current as theme", "Salva l'aspetto come tema"), &tool_row_, 0, 0, kJbNames},     // v8.35''',
        '''            {T("Save current as theme", "Salva l'aspetto come tema"), &tool_row_, 0, 0, kJbNames},     // v8.35
            {T("Back up saves", "Backup dei salvataggi"), &save_bk_mode_, 0, 2, nullptr},               // v8.39''')
s = rep(s, '''            {20, 49, 62, 68, 70, 71, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 72, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.26: + 72)''',
        '''            {20, 49, 62, 68, 70, 71, 75, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 72, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.39: + 75)''')
s = rep(s, '''        Row rows[75]; // v8.10..v8.26 + v8.35: themes''', '''        Row rows[76]; // v8.10..v8.35 + v8.39: save backups''')
s = rep(s, '''        rows[73] = {T("Theme", "Tema"), ""}; // v8.35''', '''        rows[75] = {T("Back up saves", "Backup dei salvataggi"), ""}; // v8.39
        {
            static const char *const kM[] = {"Off", "Weekly", "Daily"};
            static const char *const kMi[] = {"Spento", "Ogni settimana", "Ogni giorno"};
            std::snprintf(rows[75].value, 32, "%s", T(kM[std::clamp(save_bk_mode_, 0, 2)], kMi[std::clamp(save_bk_mode_, 0, 2)]));
        }
        rows[73] = {T("Theme", "Tema"), ""}; // v8.35''')
s = rep(s, '''            if (settings_sel_ == 71) // v8.23: daily video limit''', '''            if (settings_sel_ == 75) // v8.39: save backups
                save_bk_write();
            if (settings_sel_ == 71) // v8.23: daily video limit''')
impl = r'''    // ================= v8.39: scheduled save backups + fastest mirror =================
    int save_bk_mode_ = 0;           // 0 off, 1 weekly, 2 daily
    long save_bk_last_ = 0;
    bool save_bk_loaded_ = false, save_bk_checked_ = false;
    std::atomic<bool> save_bk_busy_{false};
    void save_bk_load()
    {
        save_bk_loaded_ = true;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/save_backup.txt"), "rb"))
        {
            int m = 0; long l = 0;
            if (std::fscanf(f, "%d %ld", &m, &l) >= 1) { save_bk_mode_ = std::clamp(m, 0, 2); save_bk_last_ = l; }
            std::fclose(f);
        }
    }
    void save_bk_write()
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/save_backup.txt"), "wb"))
        { std::fprintf(f, "%d %ld\n", save_bk_mode_, save_bk_last_); std::fclose(f); }
    }
    static bool rm_tree(const std::string &p)
    {
        struct stat st {};
        if (::lstat(p.c_str(), &st) != 0) return false;
        if (!S_ISDIR(st.st_mode)) return ::remove(p.c_str()) == 0;
        if (DIR *d = ::opendir(p.c_str()))
        {
            while (dirent *e = ::readdir(d))
                if (std::strcmp(e->d_name, ".") && std::strcmp(e->d_name, "..")) rm_tree(p + "/" + e->d_name);
            ::closedir(d);
        }
        return ::rmdir(p.c_str()) == 0;
    }
    void save_bk_tick()
    {
        if (!save_bk_loaded_) save_bk_load();
        if (save_bk_checked_ || clock_ < 60.0) return; // about a minute after start, once
        save_bk_checked_ = true;
        if (save_bk_mode_ == 0 || games_.empty()) return;
        const long now = static_cast<long>(std::time(nullptr));
        const long period = save_bk_mode_ == 2 ? 86400L : 7L * 86400L;
        if (now - save_bk_last_ < period || save_bk_busy_.exchange(true)) return;
        std::vector<std::string> tids;
        for (const auto &g : games_) tids.push_back(g.second);
        const std::string root = gd_backup_root();
        std::thread([this, tids, root, now] {
            psplay::log::thread_enter("save_backup");
            int ok = 0;
            for (const std::string &tid : tids)
            {
                psplay::gt::CopyStats st;
                std::string dir, msg;
                if (!psplay::gt::backup_saves(root, tid, "_auto", dir, st, msg)) continue;
                ++ok;
                int kept = 0; // keep the 3 newest automatic backups, never touch manual ones
                for (const std::string &b : psplay::gt::list_backups(root, tid))
                    if (b.size() > 5 && b.compare(b.size() - 5, 5, "_auto") == 0 && ++kept > 3)
                        rm_tree(root + "/" + tid + "/" + b);
            }
            save_bk_last_ = now;
            save_bk_write();
            PPL_I("savebk", "automatic save backup: %d of %zu games", ok, tids.size());
            pp_webui_push_event((std::string("Saves backed up: ") + std::to_string(ok) + " games").c_str());
            save_bk_busy_.store(false);
        }).detach();
    }
    // fastest mirror: time the first 512 KB of each mirror, then start on the fastest
    struct MirrorProbe { std::string name, dir; std::vector<std::string> urls; };
    std::mutex mprobe_mx_;
    std::vector<MirrorProbe> mprobe_done_;
    void mirror_probe_start(const std::string &name, const std::string &dir, std::vector<std::string> urls)
    {
        store_note_ = std::string(T("Testing the mirrors of ", "Provo i mirror di ")) + name + "...";
        std::thread([this, name, dir, urls] {
            psplay::log::thread_enter("mirror_probe");
            struct R { std::string url; double kbs; };
            std::vector<R> measured, others;
            for (std::size_t i = 0; i < urls.size(); ++i)
            {
                if (i >= 4) { others.push_back({urls[i], 0}); continue; }
                std::string body;
                const auto t0 = std::chrono::steady_clock::now();
                const int st = psplay::http_get(urls[i], body, 512 * 1024);
                const double ms = std::max(1.0, static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                    std::chrono::steady_clock::now() - t0).count()));
                if ((st == 200 || st == 206) && body.size() >= 256 * 1024)
                    measured.push_back({urls[i], body.size() / 1.024 / ms});
                else
                    others.push_back({urls[i], 0});
                PPL_I("mirror", "%s -> HTTP %d, %zu B in %.0f ms", urls[i].c_str(), st, body.size(), ms);
            }
            std::sort(measured.begin(), measured.end(), [](const R &a, const R &b) { return a.kbs > b.kbs; });
            MirrorProbe mp{name, dir, {}};
            for (const R &r : measured) mp.urls.push_back(r.url);
            for (const R &r : others) mp.urls.push_back(r.url);
            std::lock_guard<std::mutex> lk(mprobe_mx_);
            mprobe_done_.push_back(mp);
        }).detach();
    }
    void mirror_probe_tick()
    {
        std::vector<MirrorProbe> done;
        {
            std::lock_guard<std::mutex> lk(mprobe_mx_);
            done.swap(mprobe_done_);
        }
        for (const MirrorProbe &p : done)
        {
            if (p.urls.empty()) continue;
            MirrorPlan plan;
            plan.name = p.name;
            plan.dir = p.dir;
            plan.urls = p.urls;
            mirror_plans_[p.urls.front()] = plan;
            const int sr = start_download(p.name, p.urls.front(), p.dir);
            store_note_ = sr == 1 ? std::string(T("Complete the check in the browser: ", "Completa la verifica nel browser: ")) + p.name
                                  : std::string(T("Downloading from the fastest mirror: ", "Scarico dal mirror piu' veloce: ")) + p.name;
        }
    }
'''
s = rep(s, '    // ================= v8.37: audiobook bookmarks =================', impl + '    // ================= v8.37: audiobook bookmarks =================')
s = rep(s, '''                    if (item.mirrors.size() > 1) // v8.12: fallback to the other mirrors
                    {
                        MirrorPlan mp;
                        mp.name = item.name;
                        mp.dir = psplay::Downloader::kDir();
                        for (std::size_t mi = 0; mi < item.mirrors.size(); ++mi)
                            mp.urls.push_back(item.mirrors[(static_cast<std::size_t>(shop_mirror_) + mi) % item.mirrors.size()].second);
                        mirror_plans_[url] = mp;
                    }''', '''                    if (item.mirrors.size() > 1) // v8.39: time the mirrors, start on the fastest
                    {
                        std::vector<std::string> urls;
                        for (std::size_t mi = 0; mi < item.mirrors.size(); ++mi)
                            urls.push_back(item.mirrors[(static_cast<std::size_t>(shop_mirror_) + mi) % item.mirrors.size()].second);
                        pp_webui_set_clip(url.c_str());
                        mirror_probe_start(item.name, psplay::Downloader::kDir(), urls);
                        pl_session_.push_back(item.name + "  (download)");
                        feedback.play(audio::Cue::open, 0.9f);
                        break;
                    }''')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        save_bk_tick();      // v8.39: scheduled save backups
        mirror_probe_tick(); // v8.39: start downloads on the fastest mirror''')
# ---- 3. Italian leftovers ----
s = rep(s, '''        std::snprintf(b, sizeof(b), "%s %s: %s (%.1f MB)", j->kind == 1 ? "Backup" : "Ripristino",
                      ok ? "completed" : "con errori", msg.c_str(), st.bytes / 1048576.0);''',
        '''        std::snprintf(b, sizeof(b), "%s %s: %s (%.1f MB)", j->kind == 1 ? "Backup" : "Restore",
                      ok ? "completed" : "with errors", msg.c_str(), st.bytes / 1048576.0); // v8.39: English''')
save('src/concepts/psplay.cpp', s)
print('patch_v839_a_batch: ok')
