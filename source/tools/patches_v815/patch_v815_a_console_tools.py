# v8.15 (a): console tools - Storage, Network test, settings backup, power saving
# New settings at the END of the table (Settings > System):
#   63 Storage            -> panel: free space, size of PS Play's folders, the biggest files in
#                            Downloads/Torrents and the .pkg files of games already installed.
#                            Square deletes the selected file (press twice to confirm).
#   64 Back up settings   -> copies PS Play's settings, accounts, favourites and history to
#                            /mnt/usb0/ps_play_backup (or /data/ps_play/backup without a USB drive)
#   65 Restore settings   -> copies them back (restart PS Play afterwards)
#   66 Network test       -> panel: console IP, DNS time, connection time, download speed
#   67 Power saving       -> after 3 minutes without input (not while a video or game runs) the
#                            interface runs at about 20 fps instead of 60: less heat and fan noise.
# Sizes and the network test are computed in a background thread.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# ---- settings rows (end of table), group, labels ----
s = rep(s, '''            {T("Phone app", "App per il telefono"), &phone_row_, 0, 0, kJbNames},                  // v8.14''',
        '''            {T("Phone app", "App per il telefono"), &phone_row_, 0, 0, kJbNames},                  // v8.14
            {T("Storage", "Spazio"), &tool_row_, 0, 0, kJbNames},                                   // v8.15
            {T("Back up settings", "Backup delle impostazioni"), &tool_row_, 0, 0, kJbNames},       // v8.15
            {T("Restore settings", "Ripristina le impostazioni"), &tool_row_, 0, 0, kJbNames},      // v8.15
            {T("Network test", "Test della rete"), &tool_row_, 0, 0, kJbNames},                     // v8.15
            {T("Power saving", "Risparmio energetico"), &power_save_, 0, 1, kOnOff},                // v8.15''')
s = rep(s, '''            {20, 49, 62, 57, 58, 59, 60, 61, 54, 55, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.14: + 62)''',
        '''            {20, 49, 62, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.15: + 63-67)''')
s = rep(s, '''        static const int k[kSetGroups][20] = { // v8.13: system group has 17 rows''',
        '''        static const int k[kSetGroups][26] = { // v8.15: system group has 23 rows''')
s = rep(s, '''        Row rows[63]; // v8.10..v8.13 + v8.14: phone app''', '''        Row rows[68]; // v8.10..v8.14 + v8.15: console tools''')
s = rep(s, '''        rows[62] = {T("Phone app", "App per il telefono"), ""}; // v8.14''', '''        rows[63] = {T("Storage", "Spazio"), ""}; // v8.15
        std::snprintf(rows[63].value, 32, "%s", T("Open", "Apri"));
        rows[64] = {T("Back up settings", "Backup delle impostazioni"), ""};
        std::snprintf(rows[64].value, 32, "%s", T("Start", "Avvia"));
        rows[65] = {T("Restore settings", "Ripristina le impostazioni"), ""};
        std::snprintf(rows[65].value, 32, "%s", T("Start", "Avvia"));
        rows[66] = {T("Network test", "Test della rete"), ""};
        std::snprintf(rows[66].value, 32, "%s", T("Run", "Esegui"));
        rows[67] = {T("Power saving", "Risparmio energetico"), ""};
        std::snprintf(rows[67].value, 32, "%s", power_save_ ? T("On", "Attivo") : T("Off", "Spento"));
        rows[62] = {T("Phone app", "App per il telefono"), ""}; // v8.14''')
s = rep(s, '''            else if (settings_sel_ == 62) // v8.14: phone app''', '''            else if (settings_sel_ == 63) tool_open(1, feedback);      // v8.15: storage
            else if (settings_sel_ == 66) tool_open(2, feedback);      // v8.15: network test
            else if (settings_sel_ == 64 || settings_sel_ == 65)      // v8.15: backup / restore
                settings_backup(settings_sel_ == 64, feedback);
            else if (settings_sel_ == 62) // v8.14: phone app''')
s = rep(s, '''            if (settings_sel_ == 59 || settings_sel_ == 60) // v8.13: download hours / speed limit''',
        '''            if (settings_sel_ == 67) // v8.15: power saving
                if (FILE *pf = std::fopen(psplay::dp("/data/ps_play/config/power_save.txt"), "wb"))
                { std::fprintf(pf, "%d\\n", power_save_); std::fclose(pf); }
            if (settings_sel_ == 59 || settings_sel_ == 60) // v8.13: download hours / speed limit''')
s = rep(s, '''            standby_after_ = ::access(psplay::dp("/data/ps_play/config/standby_after.txt"), F_OK) == 0 ? 1 : 0;''',
        '''            standby_after_ = ::access(psplay::dp("/data/ps_play/config/standby_after.txt"), F_OK) == 0 ? 1 : 0;
            if (FILE *pf = std::fopen(psplay::dp("/data/ps_play/config/power_save.txt"), "rb")) // v8.15
            { int pv = 1; if (std::fscanf(pf, "%d", &pv) == 1) power_save_ = pv ? 1 : 0; std::fclose(pf); }''')

# ---- panel hooks ----
s = rep(s, '''            if (news_open_) { news_update(input, feedback); break; } // v8.10''',
        '''            if (news_open_) { news_update(input, feedback); break; } // v8.10
            if (tool_open_) { tool_update(input, feedback); break; } // v8.15''')
s = rep(s, '''        draw_news(frame.overlay);      // v8.10''', '''        draw_news(frame.overlay);      // v8.10
        draw_tool(frame.overlay);      // v8.15''')

# ---- implementation ----
impl = r'''    // ================= v8.15: console tools =================
    int tool_row_ = 0, power_save_ = 1;
    bool tool_open_ = false;
    int tool_kind_ = 0, tool_sel_ = 0;
    double tool_del_t_ = -10;
    struct ToolItem { std::string text, path; bool del = false; };
    std::mutex tool_mx_;
    std::vector<ToolItem> tool_items_;
    std::atomic<int> tool_state_{0}; // 0 idle, 1 working, 2 ready
    std::atomic<int> tool_gen_{0};
    double idle_t_ = 0; // power saving
    static unsigned long long dir_size(const std::string &p, int depth = 0)
    {
        unsigned long long t = 0;
        if (depth > 6) return 0;
        if (DIR *d = ::opendir(p.c_str()))
        {
            while (dirent *de = ::readdir(d))
            {
                if (de->d_name[0] == '.') continue;
                const std::string f = p + "/" + de->d_name;
                struct stat st {};
                if (::lstat(f.c_str(), &st) != 0) continue;
                if (S_ISDIR(st.st_mode)) t += dir_size(f, depth + 1);
                else t += static_cast<unsigned long long>(st.st_size);
            }
            ::closedir(d);
        }
        return t;
    }
    static void big_files(const std::string &p, std::vector<std::pair<unsigned long long, std::string>> &out, int depth = 0)
    {
        if (depth > 4) return;
        if (DIR *d = ::opendir(p.c_str()))
        {
            while (dirent *de = ::readdir(d))
            {
                if (de->d_name[0] == '.') continue;
                const std::string f = p + "/" + de->d_name;
                struct stat st {};
                if (::lstat(f.c_str(), &st) != 0) continue;
                if (S_ISDIR(st.st_mode)) big_files(f, out, depth + 1);
                else if (st.st_size > (64LL << 20)) out.push_back({static_cast<unsigned long long>(st.st_size), f});
            }
            ::closedir(d);
        }
    }
    static std::string hum(unsigned long long b)
    {
        char t[32];
        if (b >= (1ULL << 30)) std::snprintf(t, sizeof(t), "%.1f GB", b / 1073741824.0);
        else if (b >= (1ULL << 20)) std::snprintf(t, sizeof(t), "%.0f MB", b / 1048576.0);
        else std::snprintf(t, sizeof(t), "%.0f KB", b / 1024.0);
        return t;
    }
    void tool_open(int kind, app::Feedback &feedback)
    {
        tool_open_ = true;
        tool_kind_ = kind;
        tool_sel_ = 0;
        const int gen = ++tool_gen_;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_.clear();
        }
        tool_state_.store(1);
        feedback.play(audio::Cue::modal_open, 0.85f);
        std::set<std::string> installed;
        for (const auto &g : games_) installed.insert(g.second);
        std::thread([this, kind, gen, installed] {
            std::vector<ToolItem> v;
            if (kind == 1)
            {
                struct statvfs sv {};
                if (::statvfs("/data", &sv) == 0)
                    v.push_back({std::string(T("Free on /data: ", "Libero su /data: ")) +
                                 hum((unsigned long long)sv.f_bavail * sv.f_frsize) + " / " +
                                 hum((unsigned long long)sv.f_blocks * sv.f_frsize), "", false});
                const std::string root = psplay::data_root();
                for (const char *sub : {"cache", "torrents", "logs", "ppdl", "backup"})
                    v.push_back({std::string("ps_play/") + sub + ":  " + hum(dir_size(root + "/" + sub)), "", false});
                v.push_back({std::string(T("Download folder: ", "Cartella dei download: ")) +
                             hum(dir_size(psplay::Downloader::kDir())), "", false});
                std::vector<std::pair<unsigned long long, std::string>> big;
                big_files(psplay::Downloader::kDir(), big);
                big_files(root + "/torrents", big);
                std::sort(big.begin(), big.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
                for (std::size_t i = 0; i < big.size() && i < 12; ++i)
                {
                    const std::string &f = big[i].second;
                    std::string note;
                    const std::string tid = find_tid(f);
                    if (!tid.empty() && installed.count(tid) && has_ext(f.c_str(), {"pkg"}))
                        note = T("  (game already installed: safe to delete)", "  (gioco gia' installato: si puo' eliminare)");
                    v.push_back({hum(big[i].first) + "   " + f.substr(f.rfind('/') + 1) + note, f, true});
                }
            }
            else
            {
                // network test
                const std::string ip = psplay::WebPanel::local_ip();
                v.push_back({std::string(T("Console IP: ", "IP della console: ")) + (ip.empty() ? "?" : ip), "", false});
                auto ms_since = [](std::chrono::steady_clock::time_point t0) {
                    return static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count());
                };
                auto t0 = std::chrono::steady_clock::now();
                addrinfo hints{}, *res = nullptr;
                hints.ai_family = AF_INET;
                const int gai = ::getaddrinfo("speed.cloudflare.com", "443", &hints, &res);
                v.push_back({std::string("DNS: ") + (gai == 0 ? std::to_string(ms_since(t0)) + " ms" : T("failed", "fallito")), "", false});
                if (gai == 0 && res)
                {
                    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
                    t0 = std::chrono::steady_clock::now();
                    const bool ok = fd >= 0 && ::connect(fd, res->ai_addr, res->ai_addrlen) == 0;
                    v.push_back({std::string(T("Connection: ", "Connessione: ")) +
                                 (ok ? std::to_string(ms_since(t0)) + " ms" : T("failed", "fallita")), "", false});
                    if (fd >= 0) ::close(fd);
                    ::freeaddrinfo(res);
                }
                {
                    std::lock_guard<std::mutex> lk(tool_mx_);
                    if (gen == tool_gen_) tool_items_ = v;
                }
                std::string body;
                t0 = std::chrono::steady_clock::now();
                const int st = psplay::http_get("https://speed.cloudflare.com/__down?bytes=20000000", body, 20000000);
                const long ms = std::max(1L, ms_since(t0));
                if (st == 200 && body.size() > 1000000)
                {
                    char t[96];
                    std::snprintf(t, sizeof(t), "%s%.1f Mbit/s (%.0f MB/s)", T("Download: ", "Download: "),
                                  body.size() * 8.0 / 1000.0 / ms, body.size() / 1048.576 / ms);
                    v.push_back({t, "", false});
                }
                else
                    v.push_back({T("Download: test failed", "Download: test fallito"), "", false});
            }
            std::lock_guard<std::mutex> lk(tool_mx_);
            if (gen != tool_gen_) return;
            tool_items_ = v;
            tool_state_.store(2);
        }).detach();
    }
    void tool_update(const InputFrame &input, app::Feedback &feedback)
    {
        page_ate_back_ = true;
        if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
        {
            tool_open_ = false;
            ++tool_gen_;
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        std::lock_guard<std::mutex> lk(tool_mx_);
        const int n = static_cast<int>(tool_items_.size());
        if (input.nav == Direction::down && tool_sel_ < n - 1) { ++tool_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && tool_sel_ > 0) { --tool_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (tool_kind_ == 1 && input.is_pressed(Action::west) && tool_sel_ < n && tool_items_[static_cast<std::size_t>(tool_sel_)].del)
        {
            if (clock_ - tool_del_t_ > 3.0) // first press: ask
            {
                tool_del_t_ = clock_;
                store_note_ = T("Press Square again to delete this file", "Premi di nuovo Quadrato per eliminare il file");
                feedback.play(audio::Cue::toggle, 0.8f);
            }
            else
            {
                tool_del_t_ = -10;
                const std::string f = tool_items_[static_cast<std::size_t>(tool_sel_)].path;
                const bool ok = ::remove(f.c_str()) == 0;
                store_note_ = std::string(ok ? T("Deleted: ", "Eliminato: ") : T("Could not delete: ", "Impossibile eliminare: ")) +
                              f.substr(f.rfind('/') + 1);
                if (ok) { tool_items_.erase(tool_items_.begin() + tool_sel_); tool_sel_ = std::max(0, tool_sel_ - 1); }
                feedback.play(ok ? audio::Cue::open : audio::Cue::error, 0.85f);
            }
        }
    }
    void draw_tool(gfx::DrawList &list) const
    {
        if (!tool_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.85f));
        const Rect card{260, 110, 1400, 860};
        list.rounded_rect(card, 28, Color::rgb(0x111318, 0.98f));
        ui::text(list, fonts.display, tool_kind_ == 1 ? T("Storage", "Spazio") : T("Network test", "Test della rete"),
                 card.x + 60, card.y + 78, 40, kWhite);
        std::vector<ToolItem> items;
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(tool_mx_));
            items = tool_items_;
        }
        float y = card.y + 140;
        for (int i = 0; i < static_cast<int>(items.size()) && y < card.y + card.h - 90; ++i)
        {
            const bool sel = i == tool_sel_;
            if (sel) list.rounded_rect({card.x + 40, y - 6, card.w - 80, 46}, 12, page_accent_.with_alpha(0.25f));
            const std::string t = fonts.regular.font ? fonts.regular.font->fit(items[static_cast<std::size_t>(i)].text, 22, card.w - 140)
                                                     : items[static_cast<std::size_t>(i)].text;
            ui::text(list, sel ? fonts.semibold : fonts.regular, t.c_str(), card.x + 60, y + 26, 22,
                     items[static_cast<std::size_t>(i)].del ? kWhite.with_alpha(0.9f) : page_accent_);
            y += 52;
        }
        if (tool_state_.load() == 1)
        {
            const int dots = static_cast<int>(clock_ * 3.0) % 4;
            ui::text(list, fonts.regular, (std::string(T("Working", "In corso")) + std::string(static_cast<std::size_t>(dots), '.')).c_str(),
                     card.x + 60, y + 26, 22, kWhite.with_alpha(0.5f));
        }
        draw_hint_line(list, fonts.regular,
                       tool_kind_ == 1 ? T("Up/Down: choose  \xC2\xB7  Square: delete file  \xC2\xB7  Circle: close",
                                           "Su/Giu: scegli  \xC2\xB7  Quadrato: elimina file  \xC2\xB7  Cerchio: chiudi")
                                       : T("Circle: close", "Cerchio: chiudi"),
                       card.cx(), card.y + card.h - 34, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
    }
    // backup (to USB, or /data/ps_play/backup without one) and restore of PS Play's settings
    void settings_backup(bool backup, app::Feedback &feedback)
    {
        std::string dst = "/mnt/usb0/ps_play_backup";
        if (::access("/mnt/usb0", W_OK) != 0) dst = psplay::data_root() + "/backup";
        const std::string root = psplay::data_root();
        static const char *const kFiles[] = {"services.cfg", "stremio.cfg", "stremio_auth.txt", "resume.txt",
                                             "history.txt", "wallpaper.txt", "eq.txt", "extras.cfg", "extras2.cfg",
                                             "wallmode.txt", "subtitles.cfg", "svc_accounts.txt"};
        auto copy = [](const std::string &a, const std::string &b) {
            FILE *in = std::fopen(a.c_str(), "rb");
            if (!in) return false;
            FILE *out = std::fopen(b.c_str(), "wb");
            if (!out) { std::fclose(in); return false; }
            char buf[16384]; std::size_t r;
            while ((r = std::fread(buf, 1, sizeof(buf), in)) > 0) std::fwrite(buf, 1, r, out);
            std::fclose(in); std::fclose(out);
            return true;
        };
        int n = 0;
        const std::string from = backup ? root : dst, to = backup ? dst : root;
        ::mkdir(to.c_str(), 0777);
        ::mkdir((to + "/config").c_str(), 0777);
        for (const char *f : kFiles)
            if (copy(from + "/" + f, to + "/" + f)) ++n;
        if (DIR *d = ::opendir((from + "/config").c_str()))
        {
            while (dirent *de = ::readdir(d))
                if (de->d_name[0] != '.' && copy(from + "/config/" + de->d_name, to + "/config/" + de->d_name)) ++n;
            ::closedir(d);
        }
        char msg[220];
        if (backup)
            std::snprintf(msg, sizeof(msg), T("Settings backed up: %d files in %s", "Backup fatto: %d file in %s"), n, dst.c_str());
        else if (n > 0)
            std::snprintf(msg, sizeof(msg), T("Settings restored: %d files. Restart PS Play to apply them.",
                                              "Impostazioni ripristinate: %d file. Riavvia PS Play per applicarle."), n);
        else
            std::snprintf(msg, sizeof(msg), "%s %s", T("No backup found in", "Nessun backup in"), dst.c_str());
        store_note_ = msg;
        PPL_I("backup", "%s", msg);
        feedback.play(n > 0 ? audio::Cue::open : audio::Cue::error, 0.85f);
    }
'''
s = rep(s, '    bool news_open_ = false;', impl + '    bool news_open_ = false;')

# ---- power saving: slow the interface when idle ----
s = rep(s, '''        phone_tick();      // v8.14: remote, keyboard and now playing from the phone''',
        '''        phone_tick();      // v8.14: remote, keyboard and now playing from the phone
        // v8.15: power saving - 3 minutes without input outside video/games -> about 20 fps
        if (input.pressed || input.nav != Direction::none || std::fabs(input.stick_x) > 0.2f ||
            std::fabs(input.stick_y) > 0.2f)
            idle_t_ = 0;
        else
            idle_t_ += dt;
        if (power_save_ && idle_t_ > 180.0 && page_ != Page::video && page_ != Page::emuplay)
            usleep(33000);''')
save('src/concepts/psplay.cpp', s)
print('patch_v815_a_console_tools: ok')
